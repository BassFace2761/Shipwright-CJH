/*
 * File: z_en_rr_rupee.c
 * Overlay: ovl_En_Rr
 * Description: Rupee-Like (EnRr, base DRAIN), and the Life-Like and Magic-Like built on it
 *
 * Shares the EnRr actor: spawn params, colliders, damage table and the steal/shadow helpers in z_en_rr.c.
 * EnRr_Init hands over to EnRrRupee_Init at the end, which swaps in this file's update, draw and destroy.
 *
 * Body:  the Like-Like's generative body on three segments (its annuli, wave, texture scroll, jiggle, reactions and
 *        chew), with the top ring rolling inward like an inner tube into a round opening whose wall fades quickly
 *        to black and stops a third of the way up from the bottom.
 * Stalk: grows from the back of the drawn top ring and arches over to the front, posed by matrices so it
 *        interpolates. Its tip lags behind on a spring and the lure (by type) swings from it on a pendulum.
 * AI:    the Like-Like's approach and reach decision, with a steady slide and a head-bob once per wave cycle. It
 *        sucks for RL_SUCK_FRAMES (3 s), recovers for RL_RECOVER_CYCLES wave cycles, then moves again and can't
 *        suck for RL_SUCK_RETRY_CYCLES more. The grab plane over the opening is live the whole time, except after a
 *        throw (the recovery plus RL_POST_THROW_CYCLES cycles). Caught: snapped to the mouth upright to the neck,
 *        arms tied, facing as the Like-Like decides; chewed and drained with the Like-Like's chew until he breaks
 *        free (its struggle threshold), then dumped out in front with the spike trap's knockback.
 *
 * Built as part of z_en_rr.c, which includes this file at its end with EN_RR_INCLUDE_RUPEE defined, so it needs no
 * CMake re-configure. If CMake ever globs this file on its own, the guard below makes that copy empty.
 *
 * It deals no contact damage: no collider is registered for AT. It only drains while holding the player.
 *
 * Drain subtypes share all of it; only the lure and what's drained differ (Rl_LureKind):
 *   RUPEE: a green, blue or red rupee (params bits 8-9, EN_RR_GET_RUPEE_COLOR); a rupee of that value every
 *          RL_RUPEE_CHEWS chews.
 *   LIFE:  a recovery heart; drains a half heart every RL_LIFE_CHEWS chews (it can kill).
 *   MAGIC: a small magic jar; RL_MAGIC_BITE magic every chew.
 * On death it gives back what it ate (rupees, hearts or magic jars), plus one for the kill.
 */

#ifdef EN_RR_INCLUDE_RUPEE

#include "z_en_rr.h"
#include "objects/gameplay_keep/gameplay_keep.h"
#include <string.h>

// From z_en_rr.c
extern void EnRr_Destroy(Actor* thisx, PlayState* play);
extern void EnRr_HidePlayerShadow(EnRr* this, Player* player);
extern void EnRr_RestorePlayerShadow(EnRr* this, Player* player);

// Same damage effect ids as z_en_rr.c's damage table (it is shared).
#define RL_DMG_NONE 0x0
#define RL_DMG_STUN 0x1
#define RL_DMG_ICE 0x3

typedef enum {
    RL_ST_IDLE,    // player out of range: breathes, lure sways
    RL_ST_MOVE,    // head-bob steps toward the player
    RL_ST_SUCK,    // vacuum
    RL_ST_RECOVER, // eases back to neutral
    RL_ST_HOLD,    // player inside, draining
    RL_ST_THROW,   // the Like-Like's throw: wind-up and snap, with the player
    RL_ST_THROW_FOLLOW, // the Like-Like's follow-through after letting go
    RL_ST_STUN,
    RL_ST_DEATH
} EnRrRupeeState;

// ==========================================
// TUNING
// ==========================================
// All lengths are world units at RL_BASE_SCALE. Drain types have one size: the size params are ignored. rl.size
// stays as a multiplier on every length (always 1 for now) in case a variant ever needs another size.
#define RL_SIZE 1.0f
#define RL_HEALTH 8

// Body profile. Three annuli, the Like-Like's. The top one bulges out like the others, then from its widest point
// rolls up over the top and inward like an inner tube, down into the opening.
#define RL_RING_H 18.0f          // height of each ring (crease to crease)
#define RL_TOP_R 15.7f                 // top ring: radius of the rim's crest, midway between the widest point (25.8)
                                       // and the opening, so the roll over the top is round (the stalk's base)
#define RL_TOP_AX 8.0f                 // (unused)
#define RL_TOP_BY 10.0f                // top ring: the crest's height above the top ring's widest point (top at 55)
#define RL_OPENING_R 5.625f      // radius of the opening (twice 25% tighter than the first 10)
#define RL_Y2 (2.0f * RL_RING_H)                 // crease under the top ring
#define RL_YT (RL_Y2 + RL_RING_H * 0.5f)         // the top ring's widest point, where the roll starts
#define RL_YTOP (RL_YT + RL_TOP_BY)              // top of the rim
#define RL_HOLE_FLOOR (RL_YTOP / 3.0f)           // opening stops a third of the way up from the bottom
#define RL_HOLE_WALL_R (RL_TOP_R * 0.85f) // the cavity's wall under the rolled lip
// The opening never opens past this share of the lips (the crest's radius), in any action, so the ridge stays fat.
#define RL_MOUTH_MAX_SHARE 0.65f
#define RL_MOUTH_WIDEN 10.6875f       // how far the opening widens per unit of rl.mouth over 1 (19 x 0.5625: twice 25% tighter)
#define RL_MOUTH_CAP (1.0f + (RL_MOUTH_MAX_SHARE * RL_TOP_R - RL_OPENING_R) / RL_MOUTH_WIDEN)
#define RL_OUTER_R 28.0f                         // widest radius (the lower annuli)

#define RL_C_HALF_H RL_TOP_BY                    // the rim's inside: a C rolling on past the crest, this tall above/below its middle
#define RL_C_SWEEP 150.0f                        // ...and how far it rolls past the crest (degrees; 180 clipped through the body)
#define RL_ROLL_FULL 1.3f                        // the roll's shape: 1 = an ellipse; higher peaks the top, lower squares the shoulders
#define RL_HOLE_EDGE_SHADE 0.38f                 // the cavity's wall (unlit): this bright where it starts...
#define RL_HOLE_FADE_SHADE 0.07f                 // (unused: the wall now fades over RL_HOLE_FADE_DEPTH)
#define RL_HOLE_R 150                            // its colour at full brightness (a dark ochre, like the skin)
#define RL_HOLE_G 120
#define RL_HOLE_B 60

// Stalk and lure. The stalk is welded to the drawn rim: its points are in the top ring's frame at the top of the rim
// (world units, y up the ring's axis, z toward its front).
#define RL_STALK_SINK 1.5f            // the base sits this far down into the back of the rim
#define RL_STALK_CTRL_UP 31.8f         // the arch's control point, up over the back (30% shorter than before, turned back
#define RL_STALK_CTRL_Z (-28.8f)      // 28 deg about the base so the tip sits over the opening)
#define RL_STALK_TIP_UP 36.3f          // tip, over the middle of the opening
#define RL_STALK_TIP_Z 3.7f
#define RL_STALK_R0 3.0f              // radius at the base...
#define RL_STALK_R1 1.1f              // ...and the tip
#define RL_STALK_POINT 0.25f          // the tip tapers to a point over this share of the stalk
#define RL_STALK_SEGS 10
#define RL_STALK_SIDES 6
#define RL_STALK_VTX_R 100.0f         // static stalk ring radius (scaled by its matrix)
#define RL_STALK_UV_WRAPS 2.0f        // textures along the stalk
#define RL_TIP_K 0.22f                // stalk tip spring (lower = more lag)
#define RL_TIP_DAMP 0.72f
#define RL_LURE_LEN 5.0f              // pendulum length from the tip to the top of the rupee
#define RL_LURE_DAMP 0.85f             // swing kept per frame
#define RL_LURE_GRAVITY 1.75f
#define RL_LURE_SCALE 0.009f          // rupee model scale (EnItem00 uses 0.015)
#define RL_LURE_HALF 6.75f            // rupee half-height at that scale (model half-height 750)
#define RL_LURE_RAISE 5.0f            // items are drawn this much higher along the pendulum (their tops at the tip)
#define RL_LURE_SPIN 0x300
// Heart and magic jar lures (get-item models, centred): at the same share of their drop size as the rupee (0.6, from
// EnItem00's NewDrops scales and drop heights), so their tops hang RL_LURE_LEN below the tip like the rupee's.
#define RL_LURE_HEART_SCALE 0.192f    // 16 x 0.02 x 0.6
#define RL_LURE_HEART_HALF 5.16f      // 430 x 0.02 x 0.6
#define RL_LURE_JAR_SCALE 0.144f      // 8 x 0.03 x 0.6
#define RL_LURE_JAR_HALF 5.76f        // 320 x 0.03 x 0.6

// Spine springs (the head-bob, suction and dump poses, on top of the Like-Like's wave)
#define RL_LEAN_K 0.28f
#define RL_LEAN_DAMP 0.68f
#define RL_SQUASH_K 0.3f
#define RL_SQUASH_DAMP 0.6f

// The Like-Like's wave (EnRr_UpdateBodySegments / EnRr_UpdateStepToTargets) on the three segments, with its sizes
// scaled for this squat body.
#define RL_WOBBLE_K 0.6f              // wobble sizes, x the Like-Like's
#define RL_PULSE_K 0.6f               // pulse sizes, x the Like-Like's

// Movement: a steady slide toward the player while it head-bobs, one bob per wave cycle. The top bobs forward,
// then swings back a little past upright, then settles.
#define RL_APPROACH_SPEED 1.25f
#define RL_APPROACH_ACCEL 0.1f
#define RL_BOB_SOFTEN 0.85f           // the bob, x the original (15% softer)
#define RL_STEP_BOB_END 0.55f         // share of the cycle spent bobbing forward
#define RL_STEP_LEAN (0.42f * RL_BOB_SOFTEN) // radians, forward bob at its peak
#define RL_STEP_NOD (0.22f * RL_BOB_SOFTEN)  // extra nod on the top ring
#define RL_STEP_BACKSWING 0.25f       // share of the bob it swings back past upright
#define RL_STEP_SQUASH (1.0f - 0.1f * RL_BOB_SOFTEN) // height while bobbing
#define RL_STEP_WALK_AT 0.35f         // walk sound here in the cycle...
#define RL_STEP_DUST_AT 0.8f          // ...and a dust puff here

// Suction
#define RL_SUCK_FRAMES 60              // 3 s at 20 fps
#define RL_RECOVER_FRAMES 24           // easing time for the recovery pose (about two wave crossings at the default pace)
#define RL_RECOVER_CYCLES 2           // the recovery lasts this many phase cycles (wave crossings, as the Like-Like counts)
#define RL_RECOVER_ROT_RATE 0x500     // how fast the bend eases upright in the recovery
#define RL_SUCK_RETRY_CYCLES 6        // then it moves again, and can't suck for this many more
#define RL_SUCK_START_RANGE 170.0f    // starts sucking when the player is this close (the Like-Like's reach decision,
                                      // with this in place of its reach length: cone, line of sight, Skull Mask...)
#define RL_SUCK_RANGE 260.0f          // pull range
#define RL_SUCK_ANGLE 0x3800          // pull cone half-angle
#define RL_SUCK_PULL 5.5f             // pull speed close in (units/frame)
#define RL_SUCK_PULL_MIN 1.2f         // at the edge of the range
#define RL_SUCK_RAMP_FRAMES 6
#define RL_SUCK_LIFT_DIST 16.0f       // within the body radius plus this, the player is lifted into the opening
#define RL_SUCK_LIFT_VEL 4.0f
#define RL_SUCK_LEAN 0.0f              // the lurch bends the body instead (Rl_SuckLurch)
#define RL_SUCK_NOD 0.0f
#define RL_LURCH_LENGTH 2100.0f       // the suction's lurch forward: total stretch (local units), graduated up the rings
#define RL_LURCH_ANGLE 0x1770         // ...and each ring's bend forward
#define RL_LURCH_FRAMES 6             // ...taking this long
#define RL_SUCK_MOUTH 1.22f           // opening widens
#define RL_SUCK_SQUASH 0.94f

// Grab and hold
#define RL_GRAB_PAD_R 4               // player cylinder padding for the grab plane test
#define RL_GRAB_PAD_H 8
#define RL_GRAB_PLANE_DOWN 6.0f       // the grab plane sits this far below the top of the rim
#define RL_GRAB_PLANE_HALF 21.0f      // plane half-width: the opening and the rim. Bumping its side doesn't grab;
                                      // the bob tips the plane onto a player standing close.
#define RL_NECK_DOWN (-1.0f)           // the player's neck sits this far below the top of the rim (head out)
#define RL_NECK_ADULT 0.80f           // neck height, x ageProperties->unk_30 (68 adult)
#define RL_NECK_CHILD 0.72f           // (48 child)
#define RL_HOLD_MOUTH 0.8f             // the opening round the player's neck while held
#define RL_GRAB_TSIZE 0.3f            // the held player's half-height as a share of the body (sizes the struggle presses)
#define RL_GRAB_BULGE_POS 0.55f       // where the held player's bulge sits (0 = base, 1 = rim)
#define RL_RIM_SEG_SCALE (RL_TOP_R * RL_LOCAL / 1842.1053f) // top segment scale that makes EnRr_MouthRimRadius the rim

// Chew: the Like-Like's ball-bounce chew, 14 frames (squash 4)
#define RL_CHEW_FRAMES 14
#define RL_CHEW_SQUASH_FRAMES 4
#define RL_CHEW_WAVE_VEL ((s16)(0x10000 / RL_CHEW_FRAMES)) // one wave cycle per chew
#define RL_CHEW_MOUTH_K 0.0f           // (the opening holds RL_HOLD_MOUTH through the chew)

// Drain, at the chews
#define RL_CHEW_SLIME 10              // slime per chew (frames of the player's slime debuff, as RR_GRAB_CHEW_SLIME)
#define RL_RUPEE_CHEWS 2              // Rupee-Like: a rupee of its lure's value every this many chews
#define RL_LIFE_CHEWS 2               // Life-Like: a half heart every this many chews (it can kill)
#define RL_LIFE_BITE 8
#define RL_MAGIC_BITE 2               // Magic-Like: this much magic every chew

// Dump: tips forward and drops the player out in front, with the spike trap's knockback (no damage)
#define RL_CATCH_UNBEND_FRAMES 6     // on a catch, the suction's bend whips back upright this fast
#define RL_THROW_RIM_K 0.25f          // share of the Like-Like's throw mouth scale the rim takes (the opening takes it all)
#define RL_THROW_OPEN_K 0.65f         // the throw opens the opening and lips 35% less than the Like-Like's mouth
#define RL_THROW_MOUTH_MIN 0.7f       // the opening, at its tightest in the throw
#define RL_THROW_OUT 0.6f             // the throw pushes him this much of his neck height out of the opening
#define RL_DUMP_LEAN 0.35f
#define RL_DUMP_NOD 0.25f
#define RL_DUMP_SPEED 6.0f            // EnTrap: func_8002F7A0(play, actor, 6.0f, angle, 6.0f)
#define RL_DUMP_Y 6.0f
#define RL_POST_THROW_CYCLES 6        // after the recovery, phase cycles before the grab plane is live again
#define RL_OC_RESTORE_FRAMES 12

// Damage
#define RL_INVINC_FRAMES 10
#define RL_STUN_FRAMES 80
#define RL_DEATH_FRAMES 18            // (unused: the death is the Like-Like's, RR_DEATH_*)
#define RL_DEATH_MAX_DROPS 12

// Graphics
#define RL_STALK_ROW_VTX (RL_STALK_SIDES + 1)
#define RL_BLOCK_A 0
#define RL_BLOCK_B 32 // stalk rows (7 vertices); the body uses the Like-Like's RR_SLOT_BLOCK_A/B
#define RL_UV_S_OFS 512.0f
#define RL_STALK_UV_AROUND 1024.0f
#define RL_UV_PER_RING 512.0f         // one full texture down each annulus, as the Like-Like's
#define RL_LERP(a, b, t) ((a) + ((b) - (a)) * (t))
// Actor scale, the same on all three axes (the vanilla Like-Like's 0.013). The body above is built in
// world units at this scale, so vertices are world units x 1 / RL_BASE_SCALE and actor.scale = size x RL_BASE_SCALE.
#define RL_BASE_SCALE 0.013f
#define RL_LOCAL (1.0f / RL_BASE_SCALE) // vertex units per world unit

// ==========================================
// BODY: the Like-Like's annuli, with an inner-tube top ring
// ==========================================
// The Like-Like's body draw (EnRr_BuildStaticGeometry, EnRr_PoseRings, EnRr_DrawBody), cut to three segments:
// RR_RINGS_PER_GAP visual rings per segment, each a static 24-sided ring (the Like-Like's lobed profile and UVs)
// posed by its own matrix along a Catmull-Rom spline, with the annuli's pinch at the creases and the per-ring jiggle.
// The first two segments are standard annuli. In the third the rings trace an inner tube instead of tapering to lips:
// out from the crease, up and over the top, then the inner rows roll in and down to the opening's dark wall, which
// stops a third of the way up the body.
#define RL_GAPS 3
#define RL_RPG RR_RINGS_PER_GAP                   // visual rings per segment (8)
#define RL_VIS_RINGS (RL_GAPS * RL_RPG + 1)       // 25, posed along the spline
#define RL_TAPER_RING (2 * RL_RPG)                // the crease under the top ring: the taper and lobes stop growing here
#define RL_TUBE_RING (2 * RL_RPG + RL_RPG / 2)    // the top ring's widest point, where the roll starts
#define RL_INNER_ROWS 8                           // the tube's inner side, rolling in over the rim and under it (lit)
#define RL_HOLE_WALL_ROWS 12                      // the opening's wall, down to the floor: annuli like the Like-Like's stomach
#define RL_HOLE_ROWS (RL_HOLE_WALL_ROWS + 2)      // (unlit) the first repeats the last lit row; the last closes the floor
#define RL_HOLE_RIBS 2.0f                         // annuli down the wall (the stomach's folds, |cos|^1.5)
#define RL_HOLE_RIB_DEPTH 0.2f                    // ...swelling and pinching the wall by this share of its radius
#define RL_HOLE_FADE_DEPTH 0.3f                   // share of the wall's depth over which it fades to black
#define RL_LIT_ROWS (RL_VIS_RINGS + RL_INNER_ROWS)
#define RL_ALL_ROWS (RL_LIT_ROWS + RL_HOLE_ROWS)
#define RL_UV_T_PER_UNIT (2048.0f / 4500.0f)      // the Like-Like's V density (2048 over its 4500-unit body)
#define RL_VALLEY_DEPTH 0.1f                      // the annuli's pinch at a crease (EnRr_PoseRings uses 0.075)
#define RL_BASE_PINCH 0.85f                       // the Like-Like's deep starting crease at the base

typedef struct {
    f32 restY;  // height at rest, local units
    f32 r;      // mean radius, local units
    f32 mouthW; // how much of the opening's widening this row takes (0..1)
    s32 frame;  // the visual ring whose frame it's posed in (itself for the rings)
} RlRowInfo;

static RlRowInfo sRlRow[RL_ALL_ROWS];
static Vtx sRlRowVtx[RL_ALL_ROWS * RR_RING_VTX];
static f32 sRlStalkCos[RL_STALK_SIDES];
static f32 sRlStalkSin[RL_STALK_SIDES];
static Vtx sRlStalkVtx[(RL_STALK_SEGS + 1) * RL_STALK_ROW_VTX]; // unit stalk rings, posed by a matrix each
static Gfx sRlStalkStripAB[RL_STALK_SIDES + 1];
static Gfx sRlStalkStripBA[RL_STALK_SIDES + 1];
static bool sRlBuilt = false;

static void Rl_BuildStrip(Gfx* dl, s32 lo, s32 hi, s32 sides) {
    s32 v;

    for (v = 0; v < sides; v++) {
        gSP2Triangles(dl++, lo + v, hi + v, lo + v + 1, 0, lo + v + 1, hi + v, hi + v + 1, 0);
    }
    gSPEndDisplayList(dl++);
}

// The Like-Like's lobe wave (EnRr_BuildStaticGeometry): six soft lobes around the ring.
// The roll's profile: an ellipse's cos/sin raised to RL_ROLL_FULL (a superellipse), so it's fuller over the top.
static f32 Rl_RollCos(f32 phi) {
    f32 c = cosf(phi);

    return ((c >= 0.0f) ? 1.0f : -1.0f) * powf(fabsf(c), RL_ROLL_FULL);
}

static f32 Rl_RollSin(f32 phi) {
    f32 sn = sinf(phi);

    return ((sn >= 0.0f) ? 1.0f : -1.0f) * powf(fabsf(sn), RL_ROLL_FULL);
}

static f32 Rl_LobeWave(f32 angle) {
    f32 raw = cosf(6.0f * angle);

    return ((raw > 0.0f) ? 1.0f : -1.0f) * powf(fabsf(raw), 1.5f);
}

static void Rl_BuildStatic(void) {
    const f32 baseR = RR_BASE_RADIUS;
    const f32 ringH = RL_RING_H * RL_LOCAL;
    const f32 creaseM = SQ(SQ((f32)RL_TAPER_RING / (RL_VIS_RINGS - 1)));
    // The rim starts at the top ring's widest point (its annulus at full width), rises and comes round over a crest
    // at RL_TOP_R, then keeps rolling inward in a C: down to the opening (its narrowest) and on under itself, back
    // to the crest's radius. The lobes fade out over it, so it's round.
    const f32 outR = baseR * (1.0f - 0.375f * creaseM);
    const f32 inR = RL_OPENING_R * RL_LOCAL;
    const f32 crestR = RL_TOP_R * RL_LOCAL;
    const f32 tubeB = RL_TOP_BY * RL_LOCAL;
    const f32 lobe0 = baseR * 0.125f * creaseM;
    const f32 tubeY = 2.5f * ringH;
    const f32 crestY = tubeY + tubeB;
    const f32 floorY = crestY / 3.0f; // the opening stops a third of the way up
    // The C: half an ellipse from the crest (90 deg) through the opening (180) to under the crest (270).
    const f32 cA = (RL_TOP_R - RL_OPENING_R) * RL_LOCAL;
    const f32 cB = RL_C_HALF_H * RL_LOCAL;
    const f32 cY = crestY - cB;
    f32 rowLobe[RL_ALL_ROWS];
    f32 rowShade[RL_ALL_ROWS];
    f32 rowM[RL_ALL_ROWS];
    f32 t = 0.0f;
    f32 inDensity = 0.0f;
    s32 i;
    s32 v;

    if (sRlBuilt) {
        return;
    }

    // Pass 1: each row's profile point (radius, height), the frame it's posed in, and its lobes and shade.
    for (i = 0; i < RL_ALL_ROWS; i++) {
        RlRowInfo* row = &sRlRow[i];

        row->frame = i;
        row->mouthW = 0.0f;
        rowLobe[i] = 0.0f;
        rowShade[i] = 1.0f;
        rowM[i] = 0.0f;
        if (i <= RL_TUBE_RING) {
            // The Like-Like's ring: tapering and growing lobes toward the top (held from the top ring's crease up,
            // so the top ring keeps the same annulus as the others).
            f32 m = SQ(SQ((f32)MIN(i, RL_TAPER_RING) / (RL_VIS_RINGS - 1)));

            rowM[i] = m;
            row->r = baseR * (1.0f - 0.375f * m);
            row->restY = ((f32)i / RL_RPG) * ringH;
            rowLobe[i] = baseR * 0.125f * m;
        } else if (i < RL_VIS_RINGS) {
            // The rim, outside: from the widest point (0 deg) up and round to the crest (90).
            f32 u = (f32)(i - RL_TUBE_RING) / (RL_VIS_RINGS - 1 - RL_TUBE_RING);
            f32 phi = u * (M_PI / 2.0f);
            f32 fade = 1.0f - u;

            row->r = crestR + (outR - crestR) * Rl_RollCos(phi);
            row->restY = tubeY + tubeB * Rl_RollSin(phi);
            row->mouthW = 0.0f; // the outside and the crest keep their size, so the ridge stays fat
            rowLobe[i] = lobe0 * fade * fade * (3.0f - 2.0f * fade);
        } else if (i < RL_LIT_ROWS) {
            // The rim, inside: the C over the crest, in to the opening and under, in the frame of the ring at its
            // height.
            s32 k = i - RL_VIS_RINGS;
            s32 f;

            f32 phi = (M_PI / 2.0f) + (f32)(k + 1) / RL_INNER_ROWS * (RL_C_SWEEP * (M_PI / 180.0f));

            row->r = crestR + cA * Rl_RollCos(phi);
            row->restY = cY + cB * Rl_RollSin(phi);
            row->mouthW = sinf(phi - (M_PI / 2.0f)); // the widening peaks at the opening, none at the crest or under it
            row->frame = 0;
            for (f = 0; f < RL_VIS_RINGS; f++) {
                if (sRlRow[f].restY <= row->restY + 0.5f) {
                    row->frame = f;
                }
            }
        } else {
            // The opening's wall: repeats the last lit row, then runs down to the floor in annuli like the Like-Like's
            // stomach (EnRr_DrawStomach: |cos|^1.5 folds, eased in from the edge so it starts round), fading to black
            // quickly. The last row closes the floor in a shallow bowl.
            RlRowInfo* top = &sRlRow[RL_LIT_ROWS - 1];
            s32 h = i - RL_LIT_ROWS;
            s32 k;

            if (h == 0) {
                row->r = top->r;
                row->restY = top->restY;
                row->mouthW = 1.0f;
                rowShade[i] = RL_HOLE_EDGE_SHADE;
            } else if (h <= RL_HOLE_WALL_ROWS) {
                f32 p = (f32)h / RL_HOLE_WALL_ROWS;
                f32 raw = cosf(RL_HOLE_RIBS * p * 2.0f * M_PI);
                f32 wave = ((raw > 0.0f) ? 1.0f : -1.0f) * powf(fabsf(raw), 1.5f);
                f32 ease = CLAMP(p / 0.2f, 0.0f, 1.0f);
                f32 fade = CLAMP(1.0f - p / RL_HOLE_FADE_DEPTH, 0.0f, 1.0f);

                ease = ease * ease * (3.0f - 2.0f * ease);
                // Starts at the edge's radius, pinching in (wave = -1) and swelling out (+1) between the folds.
                row->r = RL_HOLE_WALL_R * RL_LOCAL * (1.0f + RL_HOLE_RIB_DEPTH * (wave - 1.0f) * 0.5f * ease);
                row->restY = RL_LERP(top->restY, floorY, p);
                row->mouthW = 1.0f - 0.6f * p;
                rowShade[i] = RL_HOLE_EDGE_SHADE * fade * fade;
            } else {
                row->r = 0.0f;
                row->restY = floorY - 3.0f * RL_LOCAL;
                row->mouthW = 0.0f;
                rowShade[i] = 0.0f;
            }
            // Posed in the frame of the highest ring at or below it, so the wall follows the body's bend.
            row->frame = 0;
            for (k = 0; k < RL_VIS_RINGS; k++) {
                if (sRlRow[k].restY <= row->restY + 0.5f) {
                    row->frame = k;
                }
            }
            if (h == 0) {
                row->frame = top->frame;
            }
        }
    }

    // Pass 2: UVs, normals and vertices.
    for (i = 0; i < RL_ALL_ROWS; i++) {
        RlRowInfo* row = &sRlRow[i];
        bool lit = i < RL_LIT_ROWS;
        bool annulus = i <= RL_TUBE_RING;
        f32 nr = 1.0f;
        f32 ny = 0.0f;

        // V: one full texture per ring, as the Like-Like's (RL_UV_PER_RING over each ring's visual rings), so the third
        // wrap ends at the top of the rim. From there a new wrap runs on over the rim and down into the opening at
        // the same density (the third ring's texture over its length), repeating to the floor.
        if (i < RL_VIS_RINGS) {
            t = ((f32)i / RL_RPG) * RL_UV_PER_RING;
        } else {
            RlRowInfo* prev = &sRlRow[i - 1];

            if (inDensity == 0.0f) {
                f32 arc3 = 0.0f;
                s32 k;

                for (k = RL_TAPER_RING + 1; k < RL_VIS_RINGS; k++) {
                    arc3 += sqrtf(SQ(sRlRow[k].r - sRlRow[k - 1].r) + SQ(sRlRow[k].restY - sRlRow[k - 1].restY));
                }
                inDensity = RL_UV_PER_RING / CLAMP_MIN(arc3, 1.0f);
            }
            t += sqrtf(SQ(row->r - prev->r) + SQ(row->restY - prev->restY)) * inDensity;
        }

        // The rim's normals: across its profile, from the rows either side (outward on the outside, up at the
        // crest, inward and up down the V).
        if (lit && !annulus) {
            RlRowInfo* a = &sRlRow[i - 1];
            RlRowInfo* b = &sRlRow[MIN(i + 1, RL_LIT_ROWS - 1)];
            f32 dr = b->r - a->r;
            f32 dy = b->restY - a->restY;
            f32 nLen = sqrtf(SQ(dr) + SQ(dy));

            if (nLen > 0.001f) {
                nr = dy / nLen;
                ny = -dr / nLen;
            }
        }
        for (v = 0; v < RR_RING_VTX; v++) {
            Vtx* vtx = &sRlRowVtx[i * RR_RING_VTX + v];
            f32 angle = ((f32)v / RR_RING_SIDES) * (2.0f * M_PI);
            f32 radius = row->r + rowLobe[i] * Rl_LobeWave(angle);
            f32 x = cosf(angle) * radius;
            f32 z = sinf(angle) * radius;

            vtx->v.ob[0] = (s16)x;
            vtx->v.ob[1] = 0;
            vtx->v.ob[2] = (s16)z;
            vtx->v.flag = 0;
            vtx->v.tc[0] = (s16)(((f32)v / RR_RING_SIDES) * 6144.0f + 512.0f);
            vtx->v.tc[1] = (s16)(-t);
            if (!lit) {
                // Dark ochre, fading to black down the wall.
                f32 c = CLAMP(rowShade[i], 0.0f, 1.0f);

                vtx->v.cn[0] = (u8)(RL_HOLE_R * c);
                vtx->v.cn[1] = (u8)(RL_HOLE_G * c);
                vtx->v.cn[2] = (u8)(RL_HOLE_B * c);
                vtx->v.cn[3] = 255;
            } else if (annulus) {
                // The Like-Like's ring normal: outward, tipping up toward the top.
                f32 normalY = 15.0f + rowM[i] * 65.0f;
                f32 len = sqrtf(x * x + normalY * normalY + z * z);

                vtx->n.n[0] = (s8)((x / len) * 127.0f);
                vtx->n.n[1] = (s8)((normalY / len) * 127.0f);
                vtx->n.n[2] = (s8)((z / len) * 127.0f);
                vtx->n.a = 255;
            } else {
                vtx->n.n[0] = (s8)(nr * cosf(angle) * 127.0f);
                vtx->n.n[1] = (s8)(ny * 127.0f);
                vtx->n.n[2] = (s8)(nr * sinf(angle) * 127.0f);
                vtx->n.a = 255;
            }
        }
    }

    for (i = 0; i < RL_STALK_SIDES; i++) {
        f32 a = (2.0f * M_PI * i) / RL_STALK_SIDES;

        sRlStalkCos[i] = cosf(a);
        sRlStalkSin[i] = sinf(a);
    }
    for (i = 0; i <= RL_STALK_SEGS; i++) {
        for (v = 0; v < RL_STALK_ROW_VTX; v++) {
            Vtx* vtx = &sRlStalkVtx[i * RL_STALK_ROW_VTX + v];
            f32 c = sRlStalkCos[v % RL_STALK_SIDES];
            f32 sn = sRlStalkSin[v % RL_STALK_SIDES];

            vtx->n.ob[0] = (s16)(c * RL_STALK_VTX_R);
            vtx->n.ob[1] = 0;
            vtx->n.ob[2] = (s16)(sn * RL_STALK_VTX_R);
            vtx->n.flag = 0;
            vtx->n.tc[0] = (s16)(((f32)v / RL_STALK_SIDES) * RL_STALK_UV_AROUND + RL_UV_S_OFS);
            vtx->n.tc[1] = (s16)(-((f32)i / RL_STALK_SEGS) * RL_UV_PER_RING * RL_STALK_UV_WRAPS);
            vtx->n.n[0] = (s8)(c * 127.0f);
            vtx->n.n[1] = 0;
            vtx->n.n[2] = (s8)(sn * 127.0f);
            vtx->n.a = 255;
        }
    }
    Rl_BuildStrip(sRlStalkStripAB, RL_BLOCK_A, RL_BLOCK_B, RL_STALK_SIDES);
    Rl_BuildStrip(sRlStalkStripBA, RL_BLOCK_B, RL_BLOCK_A, RL_STALK_SIDES);
    sRlBuilt = true;
}

// ==========================================
// SPINE
// ==========================================
// The three rings are rigid segments stacked on hinges at their creases, like the reference model: each ring tips by
// a share of the lean (RL_RING_LEAN_W), the top ring also takes the nod, and the creases hide the hinges. Squash
// shortens the rings and fattens them. Anything at or above the top ring's crease (the rim, the stalk, the neck)
// rides the top ring's frame; a row's ring is picked by its height.
#define RL_RINGS 3

static const f32 sRlRingBaseY[RL_RINGS] = { 0.0f, RL_RING_H, RL_Y2 };
static const f32 sRlRingLeanW[RL_RINGS] = { 0.2f, 0.55f, 1.0f };

typedef struct {
    Vec3f base[RL_RINGS]; // each ring's crease centre, body-local (normal-size units)
    f32 a[RL_RINGS];      // pitch: top forward (+z)
    f32 b[RL_RINGS];      // roll: top toward +x
    f32 squash;
    f32 radial;           // ring radius scale from the squash
    f32 mouthAdd;         // extra radius on rows that take the opening's widening
} RlSpine;

// Rotates v by the frame (pitch a, then roll b).
static void Rl_Rotate(f32 a, f32 b, f32 x, f32 y, f32 z, Vec3f* out) {
    f32 y1 = y * cosf(a) - z * sinf(a);
    f32 z1 = y * sinf(a) + z * cosf(a);

    out->x = x * cosf(b) + y1 * sinf(b);
    out->y = -x * sinf(b) + y1 * cosf(b);
    out->z = z1;
}

static void Rl_BuildSpine(EnRr* this, RlSpine* sp) {
    EnRrRupeeLike* rl = &this->rl;
    s32 k;

    sp->squash = CLAMP(rl->squash, 0.5f, 1.5f);
    sp->radial = 1.0f / sqrtf(sp->squash);
    sp->mouthAdd = (MIN(rl->mouth, RL_MOUTH_CAP) - 1.0f) * RL_MOUTH_WIDEN;
    for (k = 0; k < RL_RINGS; k++) {
        sp->a[k] = rl->leanX * sRlRingLeanW[k] + ((k == RL_RINGS - 1) ? rl->nod : 0.0f);
        sp->b[k] = rl->leanZ * sRlRingLeanW[k];
        if (k == 0) {
            sp->base[0].x = sp->base[0].y = sp->base[0].z = 0.0f;
        } else {
            Vec3f d;

            Rl_Rotate(sp->a[k - 1], sp->b[k - 1], 0.0f, (sRlRingBaseY[k] - sRlRingBaseY[k - 1]) * sp->squash, 0.0f,
                      &d);
            sp->base[k].x = sp->base[k - 1].x + d.x;
            sp->base[k].y = sp->base[k - 1].y + d.y;
            sp->base[k].z = sp->base[k - 1].z + d.z;
        }
    }
}

// Frame at height y: the centre of the ring that owns y, at that height, and the ring's angles.
static void Rl_SpineAt(RlSpine* sp, f32 y, Vec3f* c, f32* a, f32* b) {
    s32 k = (y >= sRlRingBaseY[2]) ? 2 : (y >= sRlRingBaseY[1]) ? 1 : 0;
    Vec3f d;

    *a = sp->a[k];
    *b = sp->b[k];
    Rl_Rotate(*a, *b, 0.0f, (y - sRlRingBaseY[k]) * sp->squash, 0.0f, &d);
    c->x = sp->base[k].x + d.x;
    c->y = sp->base[k].y + d.y;
    c->z = sp->base[k].z + d.z;
}

// A point on (or off) the body: height y on the spine plus a radial offset (x, z) in that frame. Body-local.
static void Rl_BodyPoint(RlSpine* sp, f32 y, f32 x, f32 z, Vec3f* out) {
    Vec3f c;
    Vec3f d;
    f32 a;
    f32 b;

    Rl_SpineAt(sp, y, &c, &a, &b);
    Rl_Rotate(a, b, x, 0.0f, z, &d);
    out->x = c.x + d.x;
    out->y = c.y + d.y;
    out->z = c.z + d.z;
}

static void Rl_BodyUp(RlSpine* sp, f32 y, Vec3f* out) {
    Vec3f c;
    f32 a;
    f32 b;

    Rl_SpineAt(sp, y, &c, &a, &b);
    Rl_Rotate(a, b, 0.0f, 1.0f, 0.0f, out);
}

// Body-local (normal-size units) <-> world.
static void Rl_LocalToWorld(EnRr* this, Vec3f* local, Vec3f* world) {
    f32 s = this->rl.size;
    f32 sn = Math_SinS(this->actor.shape.rot.y);
    f32 cs = Math_CosS(this->actor.shape.rot.y);

    world->x = this->actor.world.pos.x + (local->x * cs + local->z * sn) * s;
    world->y = this->actor.world.pos.y + local->y * s;
    world->z = this->actor.world.pos.z + (-local->x * sn + local->z * cs) * s;
}

static void Rl_DirToWorld(EnRr* this, Vec3f* local, Vec3f* world) {
    f32 sn = Math_SinS(this->actor.shape.rot.y);
    f32 cs = Math_CosS(this->actor.shape.rot.y);

    world->x = local->x * cs + local->z * sn;
    world->y = local->y;
    world->z = -local->x * sn + local->z * cs;
}

static void Rl_WorldToLocal(EnRr* this, Vec3f* world, Vec3f* local) {
    f32 s = 1.0f / this->rl.size;
    f32 sn = Math_SinS(this->actor.shape.rot.y);
    f32 cs = Math_CosS(this->actor.shape.rot.y);
    f32 dx = world->x - this->actor.world.pos.x;
    f32 dz = world->z - this->actor.world.pos.z;

    local->x = (dx * cs - dz * sn) * s;
    local->y = (world->y - this->actor.world.pos.y) * s;
    local->z = (dx * sn + dz * cs) * s;
}

// ==========================================
// VECTOR HELPERS
// ==========================================
static void Rl_Bezier(Vec3f* p0, Vec3f* p1, Vec3f* p2, f32 t, Vec3f* out, Vec3f* tan) {
    f32 u = 1.0f - t;

    out->x = u * u * p0->x + 2.0f * u * t * p1->x + t * t * p2->x;
    out->y = u * u * p0->y + 2.0f * u * t * p1->y + t * t * p2->y;
    out->z = u * u * p0->z + 2.0f * u * t * p1->z + t * t * p2->z;
    tan->x = 2.0f * (u * (p1->x - p0->x) + t * (p2->x - p1->x));
    tan->y = 2.0f * (u * (p1->y - p0->y) + t * (p2->y - p1->y));
    tan->z = 2.0f * (u * (p1->z - p0->z) + t * (p2->z - p1->z));
}

static void Rl_Normalize(Vec3f* v) {
    f32 len = sqrtf(SQ(v->x) + SQ(v->y) + SQ(v->z));

    if (len > 0.0001f) {
        v->x /= len;
        v->y /= len;
        v->z /= len;
    }
}

// ==========================================
// HELPERS
// ==========================================
static void Rl_Spring(f32* x, f32* v, f32 target, f32 k, f32 damp) {
    *v = *v * damp + (target - *x) * k;
    *x += *v;
}

static void Rl_SetPose(EnRr* this, f32 lean, f32 nod, f32 squash, f32 mouth) {
    this->rl.leanXTarget = lean;
    this->rl.nodTarget = nod;
    this->rl.squashTarget = squash;
    this->rl.mouthTarget = mouth;
}

static void Rl_SetPlayerPush(EnRr* this, bool push) {
    if (push) {
        this->cylinder.base.ocFlags1 |= OC1_TYPE_PLAYER;
        this->bodySph.base.ocFlags1 |= OC1_TYPE_PLAYER;
    } else {
        this->cylinder.base.ocFlags1 &= ~OC1_TYPE_PLAYER;
        this->bodySph.base.ocFlags1 &= ~OC1_TYPE_PLAYER;
    }
}

// The grab plane is live through idle, moving, sucking and recovering, except after a throw: then not until the
// recovery is over and RL_POST_THROW_CYCLES more phase cycles have passed.
static bool Rl_CanGrab(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;

    return !rl->postThrow && rl->stunTimer == 0 && !rl->holding &&
           (rl->state == RL_ST_IDLE || rl->state == RL_ST_MOVE || rl->state == RL_ST_SUCK ||
            rl->state == RL_ST_RECOVER);
}

// ==========================================
// THE LIKE-LIKE'S WAVE
// ==========================================
// The Like-Like's per-state wave settings (phase velocity, wobble, pulse, y-squish and their rates), with the wobble
// and pulse sizes scaled by RL_WOBBLE_K / RL_PULSE_K.

// EnRr_SetupIdle: a slow pulse that is a little irregular (re-rolled at each crossing, Rl_WaveCross).
static void Rl_WaveIdle(EnRr* this) {
    this->segPhaseVelRate = 30;
    this->wobbleSizeRate = 40.0f * RL_WOBBLE_K;
    this->pulseSizeRate = 0.002f * RL_PULSE_K;
    this->wobbleSizeTarget = 700.0f * RL_WOBBLE_K;
}

// EnRr_Idle waking into EnRr_Approach: eases back to the approach rhythm.
static void Rl_WaveApproach(EnRr* this) {
    this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
    this->segPhaseVelRate = 120;
    this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT * RL_WOBBLE_K;
    this->wobbleSizeRate = this->wobbleSizeTarget / 12.0f;
    this->pulseSizeTarget = PULSE_SIZE_DEFAULT * RL_PULSE_K;
    this->pulseSizeRate = this->pulseSizeTarget / 12.0f;
    this->segWobbleXTarget = WOBBLE_DIFF_X_DEFAULT;
    this->segWobbleZTarget = WOBBLE_DIFF_Z_DEFAULT;
    this->segScaleModYTarget = SCALE_MOD_Y_DEFAULT;
}

// EnRr_SetupUnderwaterVacuum: a fast, tight pulse.
static void Rl_WaveSuck(EnRr* this) {
    f32 rate = 5.0f;

    this->segMoveRate = 0.0f;
    this->segPhaseVelTarget = 5461;
    this->segPhaseVelRate = ABS(this->segPhaseVelTarget - this->segPhaseVel) / rate;
    this->wobbleSizeTarget = 256.0f * RL_WOBBLE_K;
    this->wobbleSizeRate = fabsf(this->wobbleSize - this->wobbleSizeTarget) / rate;
    this->pulseSizeTarget = 0.175f * RL_PULSE_K;
    this->pulseSizeRate = fabsf(this->pulseSizeTarget - this->pulseSize) / rate;
    this->segScaleModYTarget = 0.1f;
}

// EnRr_SetupNeutral / EnRr_SetupReleasePlayer: back to the defaults.
static void Rl_WaveNeutral(EnRr* this, f32 rate) {
    this->segMoveRate = 0.0f;
    EnRr_SetDefaultMotionParams(this, rate);
    this->wobbleSizeTarget *= RL_WOBBLE_K;
    this->wobbleSizeRate *= RL_WOBBLE_K;
    this->pulseSizeTarget *= RL_PULSE_K;
    this->pulseSizeRate *= RL_PULSE_K;
}

// The segments' shape targets back to rest (heights 0, rings full, the rim at its size).
static void Rl_SegsRest(EnRr* this) {
    s32 i;

    for (i = 1; i <= this->bodySegCount; i++) {
        this->bodySegs[i].heightTarget = 0.0f;
        this->bodySegs[i].scaleTarget = (i == this->bodySegCount) ? RL_RIM_SEG_SCALE : 1.0f;
    }
    this->heightRate = 20.0f;
    this->scaleRate1 = this->scaleRate2 = 0.02f;
}

// Each crossing of the wave (EnRr_Update's phaseCrossed): the cycle counters, and the idle's re-roll.
static void Rl_WaveCross(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;

    DECR(rl->suckCycles);
    if (rl->state == RL_ST_RECOVER) {
        DECR(rl->recCycles);
    }
    if (rl->postThrow && rl->state != RL_ST_RECOVER && rl->state != RL_ST_THROW &&
        rl->state != RL_ST_THROW_FOLLOW) {
        if (DECR(rl->grabCycles) == 0) {
            rl->postThrow = false;
        }
    }
    if (rl->state == RL_ST_IDLE) {
        this->segPhaseVelTarget = 1300 + (u16)(Rand_ZeroOne() * 900.0f);
        this->pulseSizeTarget = (0.05f + Rand_ZeroOne() * 0.05f) * RL_PULSE_K;
    }
}

static void Rl_SetupIdle(EnRr* this) {
    this->rl.state = RL_ST_IDLE;
    Rl_WaveIdle(this);
}

static void Rl_SetupMove(EnRr* this) {
    this->rl.state = RL_ST_MOVE;
    Rl_WaveApproach(this);
}

static void Rl_SetupRecover(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;

    rl->state = RL_ST_RECOVER;
    rl->timer = RL_RECOVER_FRAMES;
    rl->recCycles = RL_RECOVER_CYCLES;
    rl->recFrom[0] = rl->leanXTarget;
    rl->recFrom[1] = rl->nodTarget;
    rl->recFrom[2] = rl->mouthTarget;
    rl->suckRamp = 0.0f;
    // Hand any bend (the suction's aim, the throw) back to the wave, easing upright at the Like-Like's rates.
    EnRr_StrikeStop(this);
    EnRr_SegAnimStop(this, true);
    this->rotXRate = RL_RECOVER_ROT_RATE; // quicker than the wave's own, to be upright inside the short recovery
    this->rotZRate = 1024;
    Rl_SegsRest(this);
    Rl_WaveNeutral(this, 12.0f);
}

// The suction's lurch, like the vanilla Like-Like's reach: RL_LURCH_LENGTH spread up the rings graduated (ring i
// gets i x RL_LURCH_LENGTH / (1 + 2 + 3)), and every ring bent forward by RL_LURCH_ANGLE.
static void Rl_SuckLurch(EnRr* this, s16 frames) {
    f32 rots[EN_RR_BODY_SEG_COUNT];
    s16 n = this->bodySegCount;
    f32 step = RL_LURCH_LENGTH / (n * (n + 1) * 0.5f);
    f32 maxDiff = 0.0f;
    s16 i;

    for (i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        seg->heightTarget = step * i;
        maxDiff = MAX(maxDiff, fabsf(seg->heightTarget - seg->height));
        rots[i - 1] = RL_LURCH_ANGLE;
    }
    this->heightRate = MAX(maxDiff / frames, 1.0f);
    EnRr_ApplyRots(this, rots, frames);
}

// ==========================================
// THE MOUTH (from the drawn pose)
// ==========================================
// The top of the rim (world), the opening's normal and its two in-plane axes, from the drawn top ring's frame.
static void Rl_MouthFrame(EnRr* this, Vec3f* top, Vec3f* up, Vec3f* ax, Vec3f* az) {
    MtxF* m = &this->rl.rimMtx;
    Vec3f zero = { 0.0f, 0.0f, 0.0f };
    Vec3f lx = { RL_LOCAL, 0.0f, 0.0f };
    Vec3f ly = { 0.0f, RL_LOCAL, 0.0f };
    Vec3f lz = { 0.0f, 0.0f, RL_LOCAL };
    Vec3f p;

    SkinMatrix_Vec3fMtxFMultXYZ(m, &zero, top);
    SkinMatrix_Vec3fMtxFMultXYZ(m, &ly, &p);
    Math_Vec3f_Diff(&p, top, up);
    Rl_Normalize(up);
    SkinMatrix_Vec3fMtxFMultXYZ(m, &lx, &p);
    Math_Vec3f_Diff(&p, top, ax);
    Rl_Normalize(ax);
    SkinMatrix_Vec3fMtxFMultXYZ(m, &lz, &p);
    Math_Vec3f_Diff(&p, top, az);
    Rl_Normalize(az);
}

// ==========================================
// PLAYER: GRAB, HOLD, RELEASE
// ==========================================
// Where the held player goes, relative to the mouth: his neck just under the top of the rim, his body down the
// opening's axis, facing the way the Like-Like decided at the catch (EnRr_GrabFacingYaw), tilted with the opening.
static void Rl_PlaceHeld(EnRr* this, Player* player, bool inLine, f32 out) {
    Vec3f top;
    Vec3f up;
    Vec3f ax;
    Vec3f az;
    f32 neckH = player->ageProperties->unk_30 * (LINK_IS_ADULT ? RL_NECK_ADULT : RL_NECK_CHILD);
    f32 depth = RL_NECK_DOWN * this->rl.size + neckH * (1.0f - out);
    s16 yaw = EnRr_GrabFacingYaw(this);
    f32 cs = Math_CosS(yaw);
    f32 sn = Math_SinS(yaw);
    f32 fwd;

    Rl_MouthFrame(this, &top, &up, &ax, &az);
    player->actor.world.pos.x = top.x - up.x * depth;
    player->actor.world.pos.y = top.y - up.y * depth;
    player->actor.world.pos.z = top.z - up.z * depth;
    player->actor.velocity.y = 0.0f;
    player->actor.speedXZ = 0.0f;
    player->actor.shape.rot.y = player->actor.world.rot.y = yaw;
    fwd = up.x * sn + up.z * cs;
    if (inLine) {
        // Thrown: lined up with the opening's axis, its sideways tilt too (his YXZ rotation: pitch, then roll).
        f32 side = up.x * cs - up.z * sn;

        player->actor.shape.rot.x = RADF_TO_BINANG(atan2f(fwd, up.y));
        player->actor.shape.rot.z = RADF_TO_BINANG(-asinf(CLAMP(side, -1.0f, 1.0f)));
    } else {
        // Held, as the Like-Like holds him (EnRr_GrabPlayer): yaw locked from the catch, and only the opening's
        // forward/back tilt in that yaw's plane pitches him; its side rocks and twists don't turn or roll him.
        player->actor.shape.rot.x = RADF_TO_BINANG(atan2f(fwd, up.y));
        player->actor.shape.rot.z = 0;
    }
}

static void Rl_SetupHoldWave(EnRr* this) {
    // RR_GRAB_SETTLE: the wave slows while it settles.
    this->segPhaseVelTarget = 1600;
    this->segPhaseVelRate = 80;
}

// Caught (the grab plane, from contact or suction): he snaps to the holding point, facing chosen as the Like-Like
// does (EnRr_SetupGrabPlayer: toward it if he was facing it, else straight away) and kept for the whole hold.
static void Rl_GrabPlayer(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;

    player->actor.parent = &this->actor;
    player->swallowed = true; // other Like-Likes leave him alone, and Player plays the held animation
    player->heldItemId = ITEM_NONE;
    player->heldItemAction = PLAYER_IA_NONE;
    Player_SetEquipmentData(play, player);
    player->cylinder.base.ocFlags1 &= ~OC1_ON;
    player->av2.actionVar2 = 0;
    this->storedPlayerIsFacing = Player_IsFacingActor(&this->actor, 0x4000, play);
    EnRr_HidePlayerShadow(this, player);

    // The same catch whether it was sucking or not: the vacuum's wave, its bend whipped back upright, no lean.
    EnRr_StrikeStop(this);
    EnRr_SegAnimStop(this, true);
    EnRr_ApplyProfile(this, RL_CATCH_UNBEND_FRAMES, 0, 1.0f, 0, 1.0f);
    this->rotXRate = MAX(this->rotXRate, 368);
    this->rotZRate = 1024;
    Rl_WaveSuck(this);
    Rl_SegsRest(this);
    rl->leanZTarget = 0.0f;
    rl->leanXVel = rl->leanZVel = rl->nodVel = 0.0f;

    rl->state = RL_ST_HOLD;
    rl->holding = true;
    rl->suckRamp = 0.0f;
    rl->chewCount = 0;
    rl->chewTimer = 0;
    rl->timer = RR_GRAB_SETTLE_FRAMES;
    Rl_SetPlayerPush(this, false);
    this->actor.flags &= ~ACTOR_FLAG_ATTENTION_ENABLED;
    this->actor.speedXZ = 0.0f;
    this->actor.colChkInfo.mass = MASS_IMMOVABLE;

    // The Like-Like's grab state: settle, then chew (its struggle handler and bulges read these).
    this->grabState = RR_GRAB_SETTLE;
    this->struggleCounter = 0;
    this->struggleIdle = 0;
    this->grabTSize = RL_GRAB_TSIZE;
    this->stomachBulgePos = RL_GRAB_BULGE_POS;
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP;
    this->soundEatCounter = 0;
    this->slimeCounter = 0;

    // Gulp: the opening snaps round him, a squash, and it leans back in the Like-Like's slight arch while it holds.
    Rl_SetPose(this, -BINANG_TO_RAD(RR_CHEW_ARCH_BACK), 0.0f, 1.0f, RL_HOLD_MOUTH);
    rl->squashVel -= 0.08f;
    rl->lurePrev.y -= 3.0f;
    Rl_SetupHoldWave(this);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DRINK, this->pitchScale);
    Player_PlaySfx(&player->actor, NA_SE_PL_BODY_HIT);
    Rl_PlaceHeld(this, player, false, 0.0f);
}

// Lets go of the player. dump: out over the front of the rim with the spike trap's knockback.
static void Rl_ReleasePlayer(EnRr* this, PlayState* play, bool dump) {
    Player* player = GET_PLAYER(play);
    EnRrRupeeLike* rl = &this->rl;

    rl->holding = false;
    this->grabState = 0;
    this->stomachBulgeTarget = 0.0f;
    this->actor.flags |= ACTOR_FLAG_ATTENTION_ENABLED;
    this->actor.colChkInfo.mass = (this->actor.params >> 7) & 1 ? MASS_IMMOVABLE : this->massRef;
    rl->ocTimer = RL_OC_RESTORE_FRAMES;
    if (player == NULL) {
        return;
    }
    if (player->actor.parent == &this->actor) {
        player->actor.parent = NULL;
    }
    player->swallowed = false;
    player->cylinder.base.ocFlags1 |= OC1_ON;
    // The chews' slime goes onto his debuff, stacking with any left over (as the Like-Like's throw).
    if (this->slimeCounter > 0) {
        player->slimeTimer += this->slimeCounter;
        this->slimeCounter = 0;
    }
    player->actor.shape.rot.x = player->actor.world.rot.x = 0;
    player->actor.shape.rot.z = player->actor.world.rot.z = 0;
    player->actor.shape.rot.y = player->actor.world.rot.y = EnRr_GrabFacingYaw(this); // as he was held
    EnRr_RestorePlayerShadow(this, player);

    if (dump) {
        // Out over the front lip, then the spike trap's knockback (EnTrap), away from its front. No damage.
        Vec3f top;
        Vec3f up;
        Vec3f ax;
        Vec3f az;

        Rl_MouthFrame(this, &top, &up, &ax, &az);
        player->actor.world.pos.x = top.x + az.x * RL_TOP_R * rl->size;
        player->actor.world.pos.y = top.y;
        player->actor.world.pos.z = top.z + az.z * RL_TOP_R * rl->size;
        player->actor.colChkInfo.damage = 0;
        func_8002F7A0(play, &this->actor, RL_DUMP_SPEED, this->actor.shape.rot.y, RL_DUMP_Y);
        EnRr_SpawnSpitRelease(this);
    }
}

// Arms tied down: Link keeps the held animation (z_player.c plays re_dead_attack_wait while a Rupee-Like holds
// him), and only his arms are swapped for the standing idle's, hanging at his sides. SoH loads Player animation
// frames immediately (AnimationContext_SetLoadFrame copies) and Player updates before enemies, so this lands on
// top of his own frame, before the draw.
static const u8 sRlArmLimbs[] = {
    PLAYER_LIMB_UPPER, // back straight, as standing
    PLAYER_LIMB_L_SHOULDER, PLAYER_LIMB_L_FOREARM, PLAYER_LIMB_L_HAND,
    PLAYER_LIMB_R_SHOULDER, PLAYER_LIMB_R_FOREARM, PLAYER_LIMB_R_HAND,
};

static void Rl_TieArms(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;
    s32 i;

    AnimationContext_SetLoadFrame(play, (LinkAnimationHeader*)gPlayerAnim_link_normal_wait_free, 0,
                                  player->skelAnime.limbCount, rl->armPose);
    for (i = 0; i < ARRAY_COUNT(sRlArmLimbs); i++) {
        player->skelAnime.jointTable[sRlArmLimbs[i]] = rl->armPose[sRlArmLimbs[i]];
    }
}

// ==========================================
// CHEW (the Like-Like's, at RL_CHEW_FRAMES)
// ==========================================
// EnRr_ChewPoseAt at this chew length: frames 0..squash-1 it hits bottom, squashes and springs back; the rest is
// airtime on a parabola.
static void Rl_ChewPoseAt(s16 k, f32* outHeight, f32* outArc, f32* outMouth) {
    if (k < RL_CHEW_SQUASH_FRAMES) {
        f32 sq = SQ(sinf((f32)M_PI * (k + 1) / (RL_CHEW_SQUASH_FRAMES + 1)));

        *outHeight = RR_CHEW_SQUASH_HEIGHT * sq;
        *outArc = RR_CHEW_ARC_BOUNCE + (RR_CHEW_ARC_COMPRESS - RR_CHEW_ARC_BOUNCE) * sq;
        *outMouth = RR_CHEW_MOUTH_SCALE + (RR_CHEW_MOUTH_COMPRESS - RR_CHEW_MOUTH_SCALE) * sq;
    } else {
        f32 u = (f32)(k - RL_CHEW_SQUASH_FRAMES + 1) / (RL_CHEW_FRAMES - RL_CHEW_SQUASH_FRAMES);
        f32 air = 4.0f * u * (1.0f - u);

        *outHeight = RR_CHEW_PEAK_HEIGHT * air;
        *outArc = RR_CHEW_ARC_BOUNCE * (1.0f - RR_CHEW_ARC_PEAK_SLIM * air);
        *outMouth = RR_CHEW_MOUTH_SCALE + (RR_CHEW_MOUTH_BOUNCE - RR_CHEW_MOUTH_SCALE) * air;
    }
}

// EnRr_ChewShape on three segments: the same heights and swell. The rim keeps its size (it holds his neck), and
// the Like-Like's mouth clamp goes on the opening instead (RL_CHEW_MOUTH_K of it).
static void Rl_ChewShape(EnRr* this, f32 heightRef, f32 arcAmp, f32 mouthScale) {
    EnRrRupeeLike* rl = &this->rl;
    s16 n = this->bodySegCount;
    s16 i;

    this->chewMotion = fabsf(heightRef - this->chewHeightPrev);
    this->chewHeightPrev = heightRef;
    for (i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        seg->heightTarget = heightRef * RR_REF_SEGS / n;
        seg->scaleTarget = (i < n) ? 1.0f + arcAmp * EnRr_ChewProfile((f32)i / (f32)n) : RL_RIM_SEG_SCALE;
    }
    rl->mouth = rl->mouthTarget =
        RL_HOLD_MOUTH * (1.0f + RL_CHEW_MOUTH_K * (mouthScale / RR_CHEW_MOUTH_SCALE - 1.0f));
    rl->mouthVel = 0.0f;
    this->heightRate = 100.0f;
    this->scaleRate1 = this->scaleRate2 = 5.0f;
    this->segMoveRate = 1.0f;
}

// EnRr_GrabChewFrame: the shape at frame k, and the wave locked to the bounce at each impact.
static void Rl_ChewFrame(EnRr* this, s16 k) {
    f32 height;
    f32 arc;
    f32 mouth;

    Rl_ChewPoseAt(k, &height, &arc, &mouth);
    Rl_ChewShape(this, height, arc, mouth);
    if (k == 0 && this->chewRamp >= 1.0f) {
        this->segMovePhase = RR_CHEW_WAVE_SYNC;
        this->prevSegMovePhase = (s16)(RR_CHEW_WAVE_SYNC - RL_CHEW_WAVE_VEL);
    }
    this->chewRamp = 1.0f;
}

// EnRr_GrabToChewFrame: blends the settle pose into the first chew's first frame.
static void Rl_ToChewFrame(EnRr* this) {
    f32 u = 1.0f - (f32)this->rl.timer / RR_GRAB_TO_CHEW_FRAMES;
    f32 e = u * u * (3.0f - 2.0f * u);
    f32 height;
    f32 arc;
    f32 mouth;

    Rl_ChewPoseAt(0, &height, &arc, &mouth);
    Rl_ChewShape(this, this->chewHeightStart + (height - this->chewHeightStart) * e, arc * e,
                 this->chewMouthStart + (mouth - this->chewMouthStart) * e);
}

// The drain, at each chew's impact: the Rupee-Like a rupee of its lure's value every RL_RUPEE_CHEWS chews, the
// Life-Like a half heart every RL_LIFE_CHEWS (it can kill), the Magic-Like RL_MAGIC_BITE magic every chew.
static void Rl_ChewDrain(EnRr* this, PlayState* play) {
    static const s16 sRupeeValue[] = { 1, 5, 20, 1 };
    EnRrRupeeLike* rl = &this->rl;

    switch (EN_RR_GET_DRAIN_SUBTYPE(this)) {
        case RR_DRAIN_LIFE:
            if (rl->chewCount % RL_LIFE_CHEWS == 0) {
                play->damagePlayer(play, -RL_LIFE_BITE);
                rl->rupeesEaten = (u16)MIN(rl->rupeesEaten + RL_LIFE_BITE, 9999);
                Actor_SetColorFilter(&this->actor, 0x4000, 98, 0, RL_CHEW_FRAMES);
            }
            break;
        case RR_DRAIN_MAGIC:
            if (gSaveContext.magicState == MAGIC_STATE_IDLE && gSaveContext.magic > 0 &&
                !Flags_GetRandomizerInf(RAND_INF_HAS_INFINITE_MAGIC_METER)) {
                s16 take = MIN(RL_MAGIC_BITE, gSaveContext.magic);

                gSaveContext.magic -= take;
                gSaveContext.magicTarget = gSaveContext.magic;
                rl->rupeesEaten = (u16)MIN(rl->rupeesEaten + take, 9999);
                Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_SY_GLASSMODE_ON, this->pitchScale);
                Actor_SetColorFilter(&this->actor, 0x0000, 98, 0, RL_CHEW_FRAMES);
            }
            break;
        default:
            if (rl->chewCount % RL_RUPEE_CHEWS == 0 && gSaveContext.rupees > 0) {
                s16 take = MIN(sRupeeValue[EN_RR_GET_RUPEE_COLOR(this)], gSaveContext.rupees);

                Rupees_ChangeBy(-take);
                rl->rupeesEaten = (u16)MIN(rl->rupeesEaten + take, 9999);
            }
            break;
    }
}

// EnRr_GrabChewCompress: the impact at the start of each chew.
static void Rl_ChewCompress(EnRr* this, PlayState* play) {
    // Rock: lean to alternating sides with a little randomness, plus a slight twist, peaking at the top of the
    // bounce (attack = half a chew) and back by the next impact.
    s16 side = (this->chewRockSign >= 0) ? 0x4000 : -0x4000;
    s16 dir = side + (s16)Rand_CenteredFloat(RR_CHEW_ROCK_JITTER);
    f32 rock = RR_CHEW_ROCK_AMP * (0.75f + Rand_ZeroOne() * 0.5f);
    f32 twist = RR_CHEW_TWIST_AMP * (0.5f + Rand_ZeroOne() * 0.5f) * ((Rand_ZeroOne() < 0.5f) ? -1.0f : 1.0f);

    this->chewRockSign = (this->chewRockSign >= 0) ? -1 : 1;
    EnRr_ReactStart(this, RR_REACT_JOLT, RL_CHEW_FRAMES, RL_CHEW_FRAMES / 2, rock, dir, 0);
    EnRr_ReactStart(this, RR_REACT_JOLT, RL_CHEW_FRAMES, RL_CHEW_FRAMES / 2, twist, 0, RR_REACT_F_TWIST);

    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_UNARI, this->pitchScale); // the steal chew
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP * 1.45f;

    // Slime squeezes out of the opening on each impact: a short spray and a drip down the rim.
    EnRr_SpawnSpitUp(this, 3, 2.6f, 1.0f, RR_FX_SPIT_SIZE * 0.8f);
    EnRr_SpawnDribble(this, 1, RR_FX_DRIBBLE_SIZE, 8);

    this->slimeCounter += RL_CHEW_SLIME; // onto his slime debuff when he's let go (Rl_ReleasePlayer)
    this->soundEatCounter++;
    this->rl.chewCount++;
    Rl_ChewDrain(this, play);
}

// EnRr_GrabChewBounce: lift-off for the airtime.
static void Rl_ChewBounce(EnRr* this) {
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP;
}

// After one of the Like-Like's throw poses: its mouth scale goes on the opening (no tighter than RL_THROW_MOUTH_MIN),
// and the rim takes RL_THROW_RIM_K of it.
static void Rl_ThrowMouth(EnRr* this, s16 frames) {
    EnRrStruct* top = &this->bodySegs[this->bodySegCount];
    f32 m = top->scaleTarget;

    this->rl.mouthTarget = MAX(1.0f + (m - 1.0f) * RL_THROW_OPEN_K, RL_THROW_MOUTH_MIN);
    top->scaleTarget = RL_RIM_SEG_SCALE * (1.0f + (m - 1.0f) * RL_THROW_RIM_K * RL_THROW_OPEN_K);
    this->scaleRate2 = MAX(fabsf(top->scaleTarget - top->scale) / MAX(frames, 1), 0.001f);
}

// The Like-Like's throw (EnRr_SetupThrowPlayer / EnRr_ThrowStart): reel back into a squat, then snap forward.
static void Rl_SetupThrow(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;

    rl->state = RL_ST_THROW;
    this->grabState = 0; // no more struggle inputs
    this->stomachBulgeTarget = 0.0f;
    this->throwStrength = 0;
    this->damageRelease = 0;
    Rl_SetPose(this, 0.0f, 0.0f, 1.0f, rl->mouthTarget);
    EnRr_ThrowStart(this);
    Rl_ThrowMouth(this, RR_TF(RR_THROW_REEL_FRAMES));
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_UNARI, this->pitchScale);
}

// The Like-Like's throw, frame by frame (EnRr_ThrowPlayer): he's pushed up out of the opening as it snaps, lined up
// with it, and let go when the snap arrives: dumped out in front with the spike trap's knockback.
static void Rl_UpdateThrow(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;
    s16 reachWas = this->reachState;

    rl->throwOut = EnRr_ThrowStep(this);
    if (reachWas == 1 && this->reachState == 2) {
        Rl_ThrowMouth(this, RR_THROW_CAST_MAX);
    }
    if (rl->holding) {
        player->av2.actionVar2 = 0;
        Rl_TieArms(this, play, player);
    }
    if (EnRr_ThrowDone(this)) {
        this->reachState = 0;
        Rl_ReleasePlayer(this, play, true);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_THROW, this->pitchScale);
        rl->postThrow = true;
        rl->grabCycles = RL_POST_THROW_CYCLES;
        rl->throwOut = 0.0f;

        // The Like-Like's follow-through (EnRr_SetupThrowFollow): dip, recoil, settle.
        rl->state = RL_ST_THROW_FOLLOW;
        this->actor.speedXZ = 0.0f;
        this->throwPhase = 0;
        EnRr_ThrowFollowPose(this, RR_TF(RR_THROW_DIP_FRAMES), RR_THROW_DIP_BEND, RR_THROW_DIP_HEIGHT,
                             RR_PREP_OVER_MOUTH, RR_TWEEN_EASE_OUT);
        Rl_ThrowMouth(this, RR_TF(RR_THROW_DIP_FRAMES));
    }
}

// EnRr_ThrowFollow, then the Rupee-Like's recovery.
static void Rl_UpdateThrowFollow(EnRr* this) {
    this->actor.speedXZ = 0.0f;
    if (this->actionTimer > 0) {
        this->actionTimer--;
    }
    if (this->actionTimer > 0) {
        return;
    }
    this->throwPhase++;
    if (this->throwPhase == 1) {
        EnRr_ThrowFollowPose(this, RR_TF(RR_THROW_RECOIL_FRAMES), RR_THROW_RECOIL_BEND, 0.0f, RR_THROW_RECOIL_MOUTH,
                             RR_TWEEN_SMOOTH);
        Rl_ThrowMouth(this, RR_TF(RR_THROW_RECOIL_FRAMES));
    } else if (this->throwPhase == 2) {
        EnRr_ThrowFollowPose(this, RR_TF(RR_THROW_SETTLE_FRAMES), 0.0f, 0.0f, 0.85f, RR_TWEEN_SMOOTH);
        Rl_ThrowMouth(this, RR_TF(RR_THROW_SETTLE_FRAMES));
    } else {
        Rl_SetupRecover(this);
    }
}

// Held: settle, then the Like-Like's chew, until he breaks free with the Like-Like's struggle (RR_STRUGGLE_INPUTS).
static void Rl_UpdateHold(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;

    // Something else let him go (void out, cutscene, death, another grab): stop holding.
    if (player->actor.parent != &this->actor || !(player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY)) {
        Rl_ReleasePlayer(this, play, false);
        rl->postThrow = true;
        rl->grabCycles = RL_POST_THROW_CYCLES;
        Rl_SetupRecover(this);
        return;
    }

    func_800AA000(this->actor.xyzDistToPlayerSq, 120, 2, 120);
    EnRr_HidePlayerShadow(this, player);
    Rl_TieArms(this, play, player);

    EnRr_GrabStruggleHandler(this, play);
    if (this->struggleCounter >= RR_STRUGGLE_INPUTS) {
        Rl_SetupThrow(this);
        return;
    }

    switch (this->grabState) {
        case RR_GRAB_SETTLE:
            DECR(rl->timer);
            if (rl->timer == RR_GRAB_SETTLE_FRAMES - 10) {
                EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 26, 12, 0.08f, 0, 0);
            }
            if (rl->timer == 0) {
                this->grabState = RR_GRAB_TO_CHEW;
                rl->timer = RR_GRAB_TO_CHEW_FRAMES;
                this->chewHeightPrev = 0.0f;
                this->chewMotion = 0.0f;
                // Continuous wave, one cycle per chew; locked to the bounce at each impact (Rl_ChewFrame).
                this->pulseSizeTarget = RR_CHEW_PULSE * RL_PULSE_K;
                this->pulseSizeRate = 0.01f;
                this->segPhaseVelTarget = RL_CHEW_WAVE_VEL;
                this->segPhaseVelRate = 80;
                this->chewRamp = 0.0f;
                this->chewMouthStart = RR_CHEW_MOUTH_SCALE;
                this->chewHeightStart = this->bodySegs[1].height * this->bodySegCount / RR_REF_SEGS;
                EnRr_SetPhaseMode(this, RR_PHASE_CONSTANT, 0, RR_PHASE_CONSTANT, 0.0f, 0.0f);
                Rl_ToChewFrame(this);
            }
            break;

        case RR_GRAB_TO_CHEW:
            DECR(rl->timer);
            Rl_ToChewFrame(this);
            if (rl->timer == 0) {
                this->grabState = RR_GRAB_CHEW;
                rl->chewTimer = 1; // the first chew starts next frame
            }
            break;

        case RR_GRAB_CHEW:
            DECR(rl->chewTimer);
            if (rl->chewTimer == 0) {
                rl->chewTimer = RL_CHEW_FRAMES;
                Rl_ChewCompress(this, play);
            } else if (rl->chewTimer == RL_CHEW_FRAMES - RL_CHEW_SQUASH_FRAMES) {
                Rl_ChewBounce(this);
            }
            Rl_ChewFrame(this, RL_CHEW_FRAMES - rl->chewTimer);
            break;
    }
}

// ==========================================
// SUCTION
// ==========================================
static void Rl_UpdateSuction(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;
    Vec3f toMouth;
    f32 dist;
    f32 distXZ;
    s16 yawDiff;

    rl->suckRamp = MIN(rl->suckRamp + 1.0f / RL_SUCK_RAMP_FRAMES, 1.0f);
    func_8002F974(&this->actor, NA_SE_EV_WIND_TRAP - SFX_FLAG);

    // Dust drawn into the opening.
    if ((this->frameCount & 1) == 0) {
        static Color_RGBA8 prim = { 210, 200, 170, 140 };
        static Color_RGBA8 env = { 150, 140, 110, 0 };
        Vec3f pos;
        Vec3f vel;
        Vec3f accel = { 0.0f, 0.0f, 0.0f };
        s16 yaw = this->actor.shape.rot.y + (s16)Rand_CenteredFloat(0x5000);
        f32 r = (60.0f + Rand_ZeroOne() * 60.0f) * rl->size;

        pos.x = this->actor.world.pos.x + Math_SinS(yaw) * r;
        pos.y = this->actor.world.pos.y + 4.0f;
        pos.z = this->actor.world.pos.z + Math_CosS(yaw) * r;
        Math_Vec3f_Diff(&rl->mouthPos, &pos, &vel);
        Math_Vec3f_Scale(&vel, 1.0f / 10.0f);
        EffectSsDust_Spawn(play, 0, &pos, &vel, &accel, &prim, &env, 40, 8, 10, 0);
    }

    // No pull on a player on a horse, already held, or crawling (moving him breaks the crawlspace sequence).
    if (player->stateFlags1 & PLAYER_STATE1_ON_HORSE || player->swallowed ||
        (player->stateFlags2 & (PLAYER_STATE2_GRABBED_BY_ENEMY | PLAYER_STATE2_CRAWLING))) {
        return;
    }
    yawDiff = this->actor.yawTowardsPlayer - this->actor.shape.rot.y;
    if (ABS(yawDiff) > RL_SUCK_ANGLE) {
        return;
    }

    Math_Vec3f_Diff(&rl->mouthPos, &player->actor.world.pos, &toMouth);
    dist = sqrtf(SQ(toMouth.x) + SQ(toMouth.y) + SQ(toMouth.z));
    distXZ = sqrtf(SQ(toMouth.x) + SQ(toMouth.z));
    if (dist > RL_SUCK_RANGE * rl->size || distXZ < 0.01f) {
        return;
    }

    {
        f32 near = 1.0f - dist / (RL_SUCK_RANGE * rl->size);
        f32 pull = RL_LERP(RL_SUCK_PULL_MIN, RL_SUCK_PULL, near) * rl->suckRamp;
        f32 step;

        if (player->currentBoots == PLAYER_BOOTS_IRON) {
            pull *= 0.4f;
        }
        step = MIN(pull, distXZ);
        player->actor.world.pos.x += toMouth.x / distXZ * step;
        player->actor.world.pos.z += toMouth.z / distXZ * step;

        // Close in, it lifts him off his feet and into the opening.
        if (distXZ < (RL_OUTER_R + RL_SUCK_LIFT_DIST) * rl->size && toMouth.y > 0.0f) {
            player->actor.velocity.y = MAX(player->actor.velocity.y, RL_SUCK_LIFT_VEL * rl->suckRamp);
        }
    }
}

// Grab test: the player's cylinder (padded) against the plane over the opening.
static bool Rl_PlayerTouchingPlane(EnRr* this, Player* player) {
    Cylinder16 cyl = player->cylinder.dim;
    Vec3f hit;
    s32 i;

    cyl.radius += RL_GRAB_PAD_R;
    cyl.height += RL_GRAB_PAD_H;
    for (i = 0; i < 2; i++) {
        if (Math3D_CylTriVsIntersect(&cyl, &this->mouthTris.elements[i].dim, &hit)) {
            return true;
        }
    }
    return false;
}

// ==========================================
// COLLIDERS
// ==========================================
// Body spheres along the gameplay spine; the opening, its grab plane and the Like-Like's mouth anchors
// (bodySphPos[2..3], which its slime effects use) from the drawn top ring.
static void Rl_UpdateColliders(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;
    RlSpine sp;
    Vec3f local;
    Vec3f world;
    Vec3f top;
    Vec3f up;
    Vec3f u;
    Vec3f v;
    Vec3f corners[4];
    static const f32 sSphY[3] = { 10.0f, 28.0f, RL_YT };
    static const f32 sSphR[3] = { 27.0f, 27.0f, 25.0f };
    f32 half;
    s32 i;

    Rl_BuildSpine(this, &sp);
    for (i = 0; i < 3; i++) {
        ColliderJntSphElement* el = &this->bodySph.elements[i];

        Rl_BodyPoint(&sp, sSphY[i], 0.0f, 0.0f, &local);
        Rl_LocalToWorld(this, &local, &world);
        el->dim.worldSphere.center.x = world.x;
        el->dim.worldSphere.center.y = world.y;
        el->dim.worldSphere.center.z = world.z;
        el->dim.worldSphere.radius = sSphR[i] * rl->size * rl->deathScale;
        this->bodySphPos[i] = world;
    }

    Rl_MouthFrame(this, &top, &up, &u, &v);
    rl->mouthUp = up;
    rl->mouthPos.x = top.x - up.x * RL_GRAB_PLANE_DOWN * rl->size;
    rl->mouthPos.y = top.y - up.y * RL_GRAB_PLANE_DOWN * rl->size;
    rl->mouthPos.z = top.z - up.z * RL_GRAB_PLANE_DOWN * rl->size;
    this->bodySphPos[3] = top;
    this->bodySphPos[2].x = top.x - up.x * RL_RING_H * rl->size;
    this->bodySphPos[2].y = top.y - up.y * RL_RING_H * rl->size;
    this->bodySphPos[2].z = top.z - up.z * RL_RING_H * rl->size;
    this->mouthPartPos = top;

    // Grab plane: a square over the opening, in the top ring's frame.
    half = (RL_GRAB_PLANE_HALF + sp.mouthAdd) * rl->size;
    for (i = 0; i < 4; i++) {
        f32 su = (i == 0 || i == 3) ? -half : half;
        f32 sv = (i < 2) ? -half : half;

        corners[i].x = rl->mouthPos.x + u.x * su + v.x * sv;
        corners[i].y = rl->mouthPos.y + u.y * su + v.y * sv;
        corners[i].z = rl->mouthPos.z + u.z * su + v.z * sv;
    }
    Collider_SetTrisVertices(&this->mouthTris, 0, &corners[0], &corners[1], &corners[2]);
    Collider_SetTrisVertices(&this->mouthTris, 1, &corners[0], &corners[2], &corners[3]);

    Collider_UpdateCylinder(&this->actor, &this->cylinder);
}

// ==========================================
// STALK AND LURE
// ==========================================
// The stalk's base, control point and resting tip (world), welded to the drawn top ring: the base sunk into the
// back of the rim, the arch over it, the tip out over the front.
static void Rl_StalkRest(EnRr* this, Vec3f* base, Vec3f* ctrl, Vec3f* tip) {
    EnRrRupeeLike* rl = &this->rl;
    Vec3f b = { 0.0f, -RL_STALK_SINK * RL_LOCAL, -RL_TOP_R * RL_LOCAL * rl->rimScale };
    Vec3f c = { 0.0f, RL_STALK_CTRL_UP * RL_LOCAL, RL_STALK_CTRL_Z * RL_LOCAL };
    Vec3f t = { 0.0f, RL_STALK_TIP_UP * RL_LOCAL, RL_STALK_TIP_Z * RL_LOCAL };

    SkinMatrix_Vec3fMtxFMultXYZ(&rl->rimMtx, &b, base);
    SkinMatrix_Vec3fMtxFMultXYZ(&rl->rimMtx, &c, ctrl);
    SkinMatrix_Vec3fMtxFMultXYZ(&rl->rimMtx, &t, tip);
}

static void Rl_UpdateStalk(EnRr* this) {
    EnRrRupeeLike* rl = &this->rl;
    Vec3f base;
    Vec3f ctrl;
    Vec3f tipRest;
    Vec3f d;
    f32 len;
    f32 lureLen = RL_LURE_LEN * rl->size;
    Vec3f next;

    Rl_StalkRest(this, &base, &ctrl, &tipRest);

    if (!rl->physInit) {
        rl->stalkTip = tipRest;
        rl->stalkTipVel.x = rl->stalkTipVel.y = rl->stalkTipVel.z = 0.0f;
        rl->lurePos = rl->lurePrev = tipRest;
        rl->lurePos.y -= lureLen;
        rl->lurePrev.y -= lureLen;
        rl->physInit = true;
    }

    // Tip: a damped spring toward where the stalk wants it, so it trails the body's motion.
    Rl_Spring(&rl->stalkTip.x, &rl->stalkTipVel.x, tipRest.x, RL_TIP_K, RL_TIP_DAMP);
    Rl_Spring(&rl->stalkTip.y, &rl->stalkTipVel.y, tipRest.y, RL_TIP_K, RL_TIP_DAMP);
    Rl_Spring(&rl->stalkTip.z, &rl->stalkTipVel.z, tipRest.z, RL_TIP_K, RL_TIP_DAMP);

    // Lure: Verlet pendulum hanging off the tip.
    next.x = rl->lurePos.x + (rl->lurePos.x - rl->lurePrev.x) * RL_LURE_DAMP;
    next.y = rl->lurePos.y + (rl->lurePos.y - rl->lurePrev.y) * RL_LURE_DAMP - RL_LURE_GRAVITY;
    next.z = rl->lurePos.z + (rl->lurePos.z - rl->lurePrev.z) * RL_LURE_DAMP;
    rl->lurePrev = rl->lurePos;
    Math_Vec3f_Diff(&next, &rl->stalkTip, &d);
    len = sqrtf(SQ(d.x) + SQ(d.y) + SQ(d.z));
    if (len < 0.001f) {
        d.x = d.z = 0.0f;
        d.y = -1.0f;
        len = 1.0f;
    }
    rl->lurePos.x = rl->stalkTip.x + d.x / len * lureLen;
    rl->lurePos.y = rl->stalkTip.y + d.y / len * lureLen;
    rl->lurePos.z = rl->stalkTip.z + d.z / len * lureLen;
    rl->lureSpin += RL_LURE_SPIN;
}

// ==========================================
// DAMAGE
// ==========================================
// The Like-Like's death (EnRr_SetupDeath / EnRr_Death): the top whips a full circle, starting away from the killing
// blow and slowing as it comes round, then the body drops and pools out, shrinks away and poofs.
static Vec3f sRlPoofSfxPos; // the poof's sound position (the actor is gone a few frames later)
static void Rl_DropRupees(EnRr* this, PlayState* play);

static void Rl_SetupDeath(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    s16 hitRel = (s16)(this->lastHitYaw - this->actor.shape.rot.y);
    s16 i;

    if (rl->holding) {
        Rl_ReleasePlayer(this, play, true);
    }
    rl->state = RL_ST_DEATH;
    rl->timer = 0; // counts up
    rl->stunTimer = 0;
    this->stunTimer = 0;
    this->actor.speedXZ = 0.0f;
    this->actor.flags &= ~ACTOR_FLAG_ATTENTION_ENABLED;
    Rl_SetPose(this, 0.0f, 0.0f, 1.0f, 1.0f);
    rl->leanZTarget = 0.0f;

    EnRr_StrikeStop(this);
    EnRr_SegAnimStop(this, true);
    EnRr_ReactClear(this, RR_REACT_NONE);
    this->actionFunc = EnRr_Death; // only so EnRr_UpdateBodySegments stops the wave's pulse and wobble, as it does there
    this->whipYaw = hitRel + 0x8000;
    this->whipSign = (Math_SinS(hitRel) >= 0.0f) ? 1 : -1;
    this->pulseSizeTarget = 0.0f;
    this->pulseSizeRate = 0.01f;
    this->segPhaseVelTarget = 0;
    this->segPhaseVelRate = 200;
    this->segScaleModY = 0.0f;
    this->segScaleModYTarget = 0.0f;
    this->heightRate = 100.0f;
    this->scaleRate1 = this->scaleRate2 = 0.175f;
    this->rotXRate = 0x1800;
    this->rotZRate = 0x1800;
    this->segMoveRate = 0.0f;
    for (i = 0; i <= this->bodySegCount; i++) {
        this->bodySegs[i].heightTarget = 0.0f;
        this->bodySegs[i].rotTargetX = 0;
        this->bodySegs[i].rotTargetZ = 0;
    }
    Actor_SetColorFilter(&this->actor, 0x4000, 255, 0, 40);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DEAD, this->pitchScale);
}

static void Rl_UpdateDeath(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    s16 f = rl->timer++;
    s16 i;

    if (f < RR_DEATH_WHIP_END) {
        f32 u = (f32)f / RR_DEATH_WHIP_END;
        f32 inv = 1.0f - u;
        f32 ease = 1.0f - inv * inv * inv; // fast start, long slow finish
        f32 amp = (u < 0.12f) ? (u / 0.12f) : (1.0f - 0.2f * (u - 0.12f) / 0.88f);
        s16 dir = this->whipYaw + (s16)(s32)(this->whipSign * ease * 65535.0f);

        for (i = 1; i <= this->bodySegCount; i++) {
            f32 weight = 0.5f + (f32)i / this->bodySegCount; // more bend toward the top: a whip, not a lean
            f32 bend = (0x4000 / this->bodySegCount) * amp * weight;
            EnRrStruct* seg = &this->bodySegs[i];

            seg->rotTargetX = (s16)(bend * Math_CosS(dir));
            seg->rotTargetZ = (s16)(bend * Math_SinS(dir));
            seg->heightTarget = 150.0f * RR_REF_SEGS / this->bodySegCount;
        }
        this->bodySegs[this->bodySegCount].scaleTarget = 1.15f * RL_RIM_SEG_SCALE;
        return;
    }
    if (f == RR_DEATH_WHIP_END) {
        // Drop: everything gives out at once, the body spreading wide at the bottom.
        this->segMoveRate = 1.0f;
        this->heightRate = 260.0f;
        this->rotXRate = this->rotZRate = 0x1400;
        this->scaleRate1 = 0.09f;
        this->scaleRate2 = 0.09f * RL_RIM_SEG_SCALE;
        this->bodySegs[0].scaleTarget = 1.55f;
        for (i = 1; i <= this->bodySegCount; i++) {
            EnRrStruct* seg = &this->bodySegs[i];

            seg->rotTargetX = seg->rotTargetZ = 0;
            seg->heightTarget = -0.85f * EnRr_SegRestHeight(this, i); // squash to 15% of rest
            seg->scaleTarget = 1.75f - ((f32)i * RR_REF_SEGS / this->bodySegCount) * 0.12f;
        }
        this->bodySegs[this->bodySegCount].scaleTarget *= RL_RIM_SEG_SCALE;
        EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 10, 2, 0.15f, 0, 0); // splat overshoot
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_EAT, this->pitchScale);
    }
    if (f >= RR_DEATH_KILL) {
        Rl_DropRupees(this, play);
        Actor_Kill(&this->actor);
        return;
    }
    if (f == RR_DEATH_POOF) {
        Vec3f pos = this->actor.world.pos;
        Vec3f vel = { 0.0f, 0.0f, 0.0f };
        Vec3f accel = { 0.0f, 0.0f, 0.0f };

        pos.y += 20.0f;
        EffectSsDeadDb_Spawn(play, &pos, &vel, &accel, 100, 0, 255, 255, 255, 255, 255, 0, 0, 1, 9, true);
        sRlPoofSfxPos = this->actor.projectedPos;
        Audio_PlaySoundTransposed(&sRlPoofSfxPos, NA_SE_EN_EXTINCT, this->pitchScale);
    } else if (f >= RR_DEATH_SHRINK) {
        this->actor.scale.x *= 0.82f;
        this->actor.scale.z = this->actor.scale.x;
        this->actor.scale.y *= 0.82f;
    }
    // The stalk, lure and body spheres shrink with it.
    rl->deathScale = this->actor.scale.x / (RL_BASE_SCALE * rl->size);
}

static void Rl_CollisionCheck(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    Actor* attacker;
    s16 rel;

    if (!(this->bodySph.base.acFlags & AC_HIT) && !(this->cylinder.base.acFlags & AC_HIT)) {
        return;
    }
    attacker = (this->bodySph.base.acFlags & AC_HIT) ? this->bodySph.base.ac : this->cylinder.base.ac;
    this->bodySph.base.acFlags &= ~AC_HIT;
    this->cylinder.base.acFlags &= ~AC_HIT;
    if (rl->invincTimer > 0 || rl->state == RL_ST_DEATH) {
        return;
    }
    if (this->actor.colChkInfo.damageEffect == RL_DMG_NONE && this->actor.colChkInfo.damage == 0) {
        return;
    }

    // Recoil away from the hit.
    this->lastHitYaw =
        (attacker != NULL) ? Actor_WorldYawTowardActor(&this->actor, attacker) : this->actor.yawTowardsPlayer;
    rel = this->lastHitYaw - this->actor.shape.rot.y;
    rl->leanXVel -= Math_CosS(rel) * 0.12f;
    rl->leanZVel -= Math_SinS(rel) * 0.12f;
    rl->squashVel -= 0.05f;
    rl->invincTimer = RL_INVINC_FRAMES;
    Actor_SetDropFlagJntSph(&this->actor, &this->bodySph, 1);

    if (!Actor_ApplyDamage(&this->actor)) {
        Enemy_StartFinishingBlow(play, &this->actor);
        Actor_SetColorFilter(&this->actor, 0x4000, 255, 0, 8);
        Rl_SetupDeath(this, play);
        return;
    }

    if (this->actor.colChkInfo.damageEffect == RL_DMG_STUN || this->actor.colChkInfo.damageEffect == RL_DMG_ICE) {
        Actor_SetColorFilter(&this->actor, 0, 255, 0, RL_STUN_FRAMES);
        Audio_PlayActorSound2(&this->actor, NA_SE_EN_GOMA_JR_FREEZE);
        rl->stunTimer = RL_STUN_FRAMES;
        if (!rl->holding) {
            rl->state = RL_ST_STUN;
            this->actor.speedXZ = 0.0f;
        }
    } else {
        Actor_SetColorFilter(&this->actor, 0x4000, 255, 0, 8);
        Audio_PlayActorSound2(&this->actor, NA_SE_EN_LIKE_DAMAGE);
    }
}

static void Rl_DropRupees(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    s32 left = rl->rupeesEaten;
    s32 drops = 0;

    // Life-Like: a heart back for every heart it ate (rounded up), plus one for the kill.
    // Magic-Like: a large jar per 48 units it ate, small ones (12) for the rest, plus a small one for the kill.
    if (EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_LIFE || EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_MAGIC) {
        bool life = EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_LIFE;

        Item_DropCollectible(play, &this->actor.world.pos, life ? ITEM00_HEART : ITEM00_MAGIC_SMALL);
        while (left > 0 && drops < RL_DEATH_MAX_DROPS) {
            if (life) {
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_HEART);
                left -= 16;
            } else if (left >= 48) {
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_MAGIC_LARGE);
                left -= 48;
            } else {
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_MAGIC_SMALL);
                left -= 12;
            }
            drops++;
        }
        rl->rupeesEaten = 0;
        return;
    }

    // Gives back what it ate, in the fewest rupees, plus a blue one for the kill.
    Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
    while (left > 0 && drops < RL_DEATH_MAX_DROPS) {
        if (left >= 20) {
            Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_RED);
            left -= 20;
        } else if (left >= 5) {
            Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
            left -= 5;
        } else {
            Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_GREEN);
            left -= 1;
        }
        drops++;
    }
    rl->rupeesEaten = 0;
}

// ==========================================
// STATES
// ==========================================
// The Like-Like's reach decision (EnRr_ReachDetect), with the suction in place of the reach: the cycle cooldown
// (phase cycles since the last suck, as its phaseCycleCount), not while he's swallowed or wearing the Skull Mask, a player
// falling onto it, or one in range, not far below, in line of sight of the opening and inside its detection cone
// (120 degrees close in, narrowing to 60 at the edge of the range).
static bool Rl_SuckDetect(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;
    f32 range = RL_SUCK_START_RANGE * rl->size;
    f32 playerHeight = player->ageProperties->unk_30;
    Vec3f chest;
    Vec3f mouth;
    Vec3f hitPos;
    CollisionPoly* poly;
    s32 bgId;
    f32 distRatio;
    s16 cone;

    if (rl->suckCycles > 0 || player->swallowed || Player_GetMask(play) == PLAYER_MASK_SKULL ||
        (player->stateFlags2 & PLAYER_STATE2_CRAWLING)) {
        return false;
    }
    if (EnRr_PlayerFallingAbove(this, play)) {
        return true;
    }
    if (this->actor.xyzDistToPlayerSq > SQ(range) ||
        this->actor.yDistToPlayer < -(this->actor.scale.y * 3500.0f + playerHeight)) {
        return false;
    }
    chest = player->actor.world.pos;
    chest.y += playerHeight;
    mouth = rl->mouthPos;
    mouth.y += 15.0f;
    if (BgCheck_EntityLineTest1(&play->colCtx, &chest, &mouth, &hitPos, &poly, true, true, true, true, &bgId)) {
        return false;
    }
    distRatio = CLAMP(sqrtf(this->actor.xyzDistToPlayerSq) / range, 0.0f, 1.0f);
    cone = 0x6000 - (s16)(distRatio * (0x6000 - 0x2AAB));
    return Actor_IsFacingPlayer(&this->actor, cone);
}

// Approaching: the Like-Like's approach (EnRr_Approach) with a head-bob. It turns toward the player when close,
// slides steadily at RL_APPROACH_SPEED, bobs once per wave cycle, sucks when its reach decision would reach, and
// goes idle once the player is out of range.
static void Rl_UpdateMove(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;
    bool stationary = (this->actor.params >> 7) & 1;
    f32 p = (f32)(u16)this->segMovePhase / 65536.0f;
    f32 prev = (f32)(u16)this->prevSegMovePhase / 65536.0f;

    if (this->actor.xyzDistToPlayerSq < SQ(650.0f)) {
        Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 5, 0x400, 0x40);
    }
    this->actor.world.rot.y = this->actor.shape.rot.y;
    if (Rl_SuckDetect(this, play, player)) {
        rl->state = RL_ST_SUCK;
        rl->timer = RL_SUCK_FRAMES;
        rl->suckRamp = 0.0f;
        Rl_SetPose(this, RL_SUCK_LEAN, RL_SUCK_NOD, RL_SUCK_SQUASH, RL_SUCK_MOUTH);
        Rl_WaveSuck(this);
        Rl_SuckLurch(this, RL_LURCH_FRAMES);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_UNARI, this->pitchScale);
        return;
    }
    if (!EnRr_PlayerInApproachRange(this, play)) {
        Rl_SetupIdle(this);
        return;
    }

    // Bob forward, then swing back a little past upright as the base follows, then settle.
    if (p < RL_STEP_BOB_END) {
        f32 s = Math_SinF(M_PI * p / RL_STEP_BOB_END);

        Rl_SetPose(this, RL_STEP_LEAN * s, RL_STEP_NOD * s, RL_LERP(1.0f, RL_STEP_SQUASH, s),
                   1.0f + 0.06f * RL_BOB_SOFTEN * s);
    } else {
        f32 s = Math_SinF(M_PI * (p - RL_STEP_BOB_END) / (1.0f - RL_STEP_BOB_END));

        Rl_SetPose(this, -RL_STEP_LEAN * RL_STEP_BACKSWING * s, -RL_STEP_NOD * RL_STEP_BACKSWING * s,
                   1.0f + 0.04f * RL_BOB_SOFTEN * s, 1.0f);
    }
    if (prev < RL_STEP_WALK_AT && p >= RL_STEP_WALK_AT) {
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_WALK, this->pitchScale);
    }
    if (prev < RL_STEP_DUST_AT && p >= RL_STEP_DUST_AT && !stationary) {
        Actor_SpawnFloorDustRing(play, &this->actor, &this->actor.world.pos, RL_OUTER_R * rl->size * 0.9f, 6, 4.0f,
                                 200, 8, 1);
    }

    // A steady, slow slide (no friction steps).
    Math_StepToF(&this->actor.speedXZ, stationary ? 0.0f : RL_APPROACH_SPEED * rl->size, RL_APPROACH_ACCEL);
}

static void Rl_UpdateState(EnRr* this, PlayState* play, Player* player) {
    EnRrRupeeLike* rl = &this->rl;

    if (rl->state != RL_ST_MOVE) {
        Math_StepToF(&this->actor.speedXZ, 0.0f, 0.3f);
    }

    switch (rl->state) {
        case RL_ST_IDLE:
            // The Like-Like's idle: its slow, irregular wave carries it (Rl_WaveIdle, Rl_WaveCross).
            Rl_SetPose(this, 0.0f, 0.0f, 1.0f, 1.0f);
            if (EnRr_PlayerInApproachRange(this, play)) {
                Rl_SetupMove(this);
            }
            break;

        case RL_ST_MOVE:
            Rl_UpdateMove(this, play, player);
            break;

        case RL_ST_SUCK:
            // Keeps its opening on the player, shivering as it pulls.
            Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 4, 0x300, 0x20);
            this->actor.world.rot.y = this->actor.shape.rot.y;
            rl->leanZTarget = Rand_CenteredFloat(0.05f);
            rl->squashVel += Rand_CenteredFloat(0.01f);
            Rl_UpdateSuction(this, play, player);
            if (DECR(rl->timer) == 0) {
                Rl_SetupRecover(this);
            }
            break;

        case RL_ST_RECOVER: {
            f32 t = 1.0f - (f32)rl->timer / RL_RECOVER_FRAMES;

            t = t * t * (3.0f - 2.0f * t);
            Rl_SetPose(this, RL_LERP(rl->recFrom[0], 0.0f, t), RL_LERP(rl->recFrom[1], 0.0f, t), 1.0f,
                       RL_LERP(rl->recFrom[2], 1.0f, t));
            rl->leanZTarget = 0.0f;
            DECR(rl->timer);
            if (rl->recCycles == 0) {
                rl->suckCycles = RL_SUCK_RETRY_CYCLES;
                this->rotXRate = 368;
                Rl_SetupMove(this);
            }
            break;
        }

        case RL_ST_HOLD:
            Rl_UpdateHold(this, play, player);
            break;

        case RL_ST_THROW:
            Rl_UpdateThrow(this, play, player);
            break;

        case RL_ST_THROW_FOLLOW:
            Rl_UpdateThrowFollow(this);
            break;

        case RL_ST_STUN:
            if (rl->stunTimer == 0) {
                // Hand back any bend it was frozen in (the suction's aim).
                EnRr_StrikeStop(this);
                EnRr_SegAnimStop(this, true);
                this->rotXRate = 368;
                this->rotZRate = 1024;
                Rl_SetupMove(this);
            }
            break;

        case RL_ST_DEATH:
            Rl_UpdateDeath(this, play);
            break;
    }
}


// ==========================================
// ACTOR FUNCS
// ==========================================
void EnRrRupee_Update(Actor* thisx, PlayState* play);
void EnRrRupee_Draw(Actor* thisx, PlayState* play);
void EnRrRupee_Destroy(Actor* thisx, PlayState* play);
static void Rl_PoseRings(EnRr* this, PlayState* play, Mtx* mtx);

// Poses the body as it will be drawn (without building matrices), so the mouth, the grab plane, the held player and
// the stalk all ride the drawn top ring.
static void Rl_PoseNow(EnRr* this, PlayState* play) {
    Matrix_Push();
    Matrix_SetTranslateRotateYXZ(this->actor.world.pos.x, this->actor.world.pos.y, this->actor.world.pos.z,
                                 &this->actor.shape.rot);
    Matrix_Scale(this->actor.scale.x, this->actor.scale.y, this->actor.scale.z, MTXMODE_APPLY);
    Rl_PoseRings(this, play, NULL);
    Matrix_Pop();
}

void EnRrRupee_Init(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    s32 i;

    Rl_BuildStatic();
    memset(rl, 0, sizeof(EnRrRupeeLike));

    // One size, floor only: the size and ceiling params are dropped.
    this->actor.params &= ~((0x3 << 4) | (1 << 6));
    this->actor.shape.rot.z = this->actor.world.rot.z = 0;
    this->actor.gravity = -1.0f;

    rl->size = RL_SIZE;
    this->actor.colChkInfo.health = RL_HEALTH;
    this->maximumHealth = this->actor.colChkInfo.health;
    Actor_SetScale(&this->actor, rl->size * RL_BASE_SCALE); // 0.013 on x, y and z

    this->cylinder.dim.radius = (s16)(RL_OUTER_R * rl->size);
    this->cylinder.dim.height = (s16)(RL_YTOP * rl->size);
    this->cylinder.dim.yShift = 0;
    this->bodyRadiusRef = this->cylinder.dim.radius;
    this->heightRef = this->cylinder.dim.height;
    ActorShape_Init(&this->actor.shape, 0.0f, ActorShadow_DrawCircle, RL_OUTER_R * rl->size * 1.1f);
    Actor_SetFocus(&this->actor, RL_YT * rl->size);
    this->actor.targetArrowOffset = RL_YTOP * rl->size / this->actor.scale.y;

    rl->squash = rl->squashTarget = 1.0f;
    rl->mouth = rl->mouthTarget = 1.0f;
    rl->deathScale = 1.0f;
    rl->rimScale = 1.0f;

    // The Like-Like's segments, three of them: rest shape, the rim at its size, the wave starting at an idle pace.
    this->bodySegCount = RL_GAPS;
    this->animOwnsRot = false;
    this->strikeActive = false;
    for (i = 0; i <= RL_GAPS; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        seg->scale = seg->scaleTarget = (i == RL_GAPS) ? RL_RIM_SEG_SCALE : 1.0f;
        seg->height = seg->heightTarget = 0.0f;
    }
    Rl_SegsRest(this);
    this->segPhaseVel = this->segPhaseVelTarget = 1600;
    this->pulseSizeTarget = 0.075f * RL_PULSE_K;
    this->prevSegMovePhase = (s16)(this->segMovePhase - this->segPhaseVel);
    rl->suckCycles = 0; // ready on first contact
    Rl_SetupIdle(this);

    this->actor.update = EnRrRupee_Update;
    this->actor.draw = EnRrRupee_Draw;
    this->actor.destroy = EnRrRupee_Destroy;

    Rl_PoseNow(this, play);
    Rl_UpdateColliders(this);
    Rl_UpdateStalk(this); // the stalk and lure start at rest (a draw before the first update would stretch it)
}

void EnRrRupee_Destroy(Actor* thisx, PlayState* play) {
    EnRr* this = (EnRr*)thisx;
    Player* player = GET_PLAYER(play);

    if (this->rl.holding && player != NULL) {
        Rl_ReleasePlayer(this, play, false);
    }
    EnRr_Destroy(thisx, play);
}

void EnRrRupee_Update(Actor* thisx, PlayState* play) {
    EnRr* this = (EnRr*)thisx;
    EnRrRupeeLike* rl = &this->rl;
    Player* player = GET_PLAYER(play);

    this->frameCount++;
    DECR(rl->invincTimer);
    DECR(rl->stunTimer);
    this->stunTimer = (u8)rl->stunTimer; // the Like-Like's wave and scroll hold still while stunned

    // The Like-Like's texture scroll (EnRr_Update): with the chew while chewing, otherwise with the wave's speed.
    this->prevScrollControl = this->scrollControl;
    if (rl->state == RL_ST_HOLD && this->grabState == RR_GRAB_CHEW) {
        this->scrollControl += RR_CHEW_SCROLL_BASE + this->chewMotion * RR_CHEW_SCROLL_GAIN;
    } else if (this->stunTimer == 0) {
        f32 scrollIncrement = Math_SinF(this->segMovePhase);
        f32 yIncrement = (f32)this->segPhaseVel / 896.0f;

        this->scrollControl += (1.0f + yIncrement + (scrollIncrement * yIncrement) / 4.5f) / 4.0f;
    }

    // The Like-Like's wave: pulse, y-squish and wobble per segment, then the phase advances.
    EnRr_UpdateBodySegments(this, play);
    if (this->stunTimer == 0 && (((s16)this->prevSegMovePhase ^ (s16)this->segMovePhase) < 0)) {
        Rl_WaveCross(this);
    }

    Rl_CollisionCheck(this, play);

    if (rl->stunTimer == 0 || rl->holding || rl->state == RL_ST_DEATH) {
        Rl_UpdateState(this, play, player);
    }

    // Grab: the plane over the opening (Rl_CanGrab says when it's live).
    if (rl->state != RL_ST_DEATH && Rl_CanGrab(this) && !player->swallowed &&
        !(player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY) && player->invincibilityTimer == 0 &&
        Rl_PlayerTouchingPlane(this, player)) {
        if (play->grabPlayer(play, player)) {
            Rl_GrabPlayer(this, play, player);
        }
    }

    // The Like-Like's easing toward its targets, its reactions (rock, twist, pulses) and the swallowed bulge.
    if (this->stunTimer == 0) {
        EnRr_UpdateStepToTargets(this, play);
    }
    EnRr_ReactionsUpdate(this);
    Math_StepToF(&this->stomachBulgeAmp, this->stomachBulgeTarget, 0.05f);

    // The Rupee-Like's own pose springs (bob, suction lean, mouth).
    if (rl->stunTimer == 0 || rl->state == RL_ST_DEATH) {
        Rl_Spring(&rl->leanX, &rl->leanXVel, rl->leanXTarget, RL_LEAN_K, RL_LEAN_DAMP);
        Rl_Spring(&rl->leanZ, &rl->leanZVel, rl->leanZTarget, RL_LEAN_K, RL_LEAN_DAMP);
        Rl_Spring(&rl->nod, &rl->nodVel, rl->nodTarget, RL_LEAN_K, RL_LEAN_DAMP);
        Rl_Spring(&rl->squash, &rl->squashVel, rl->squashTarget, RL_SQUASH_K, RL_SQUASH_DAMP);
        Rl_Spring(&rl->mouth, &rl->mouthVel, rl->mouthTarget, RL_SQUASH_K, RL_SQUASH_DAMP);
    }

    // The body pushes the player away, except while sucking (so he can slide in), holding, and just after.
    if (rl->state == RL_ST_SUCK || rl->holding) {
        Rl_SetPlayerPush(this, false);
    } else if (rl->ocTimer > 0) {
        rl->ocTimer--;
        Rl_SetPlayerPush(this, rl->ocTimer == 0);
    } else {
        Rl_SetPlayerPush(this, true);
    }

    Actor_MoveXZGravity(&this->actor);
    Actor_UpdateBgCheckInfo(play, &this->actor, 20.0f, this->cylinder.dim.radius, this->cylinder.dim.height,
                            0x1 | 0x4 | 0x8 | 0x10);

    // Pose after the move, then everything that rides the drawn top ring.
    Rl_PoseNow(this, play);
    Rl_UpdateColliders(this);
    Rl_UpdateStalk(this);
    if (rl->holding && (rl->state == RL_ST_HOLD || rl->state == RL_ST_THROW)) {
        Rl_PlaceHeld(this, player, rl->state == RL_ST_THROW, rl->throwOut * RL_THROW_OUT);
    }
    // Z-target focus follows the body (the top ring's middle).
    Actor_SetFocus(&this->actor, RL_YT * rl->size);
    this->actor.focus.pos = this->bodySphPos[2];
    EnRr_UpdateFx(this, play);

    if (rl->state != RL_ST_DEATH) {
        CollisionCheck_SetAC(play, &play->colChkCtx, &this->bodySph.base);
        CollisionCheck_SetOC(play, &play->colChkCtx, &this->cylinder.base);
    }
}

// ==========================================
// DRAW
// ==========================================
// Skin: the Like-Like's own skin material (two scrolling body patterns, lit), untinted. Culling off: the rim curls
// over into the opening, so both sides of the tube can show.
static void Rl_SetupSkin(EnRr* this, PlayState* play) {
    EnRr_SetupSkinMaterial(this, play, (u32)(this->scrollControl * 4.0f));

    OPEN_DISPS(play->state.gfxCtx);
    gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BACK | G_CULL_FRONT);
    CLOSE_DISPS(play->state.gfxCtx);
}

// Opening's wall: the Like-Like's gullet material (EnRr_DrawStomach): Pattern2 x vertex colour, unlit, slow scroll.
static void Rl_SetupHole(EnRr* this, PlayState* play) {
    u32 scrollFactor = (u32)(this->scrollControl * 4.0f);

    OPEN_DISPS(play->state.gfxCtx);

    gSPClearGeometryMode(POLY_OPA_DISP++,
                         G_LIGHTING | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_CULL_BACK | G_CULL_FRONT);
    gSPSetGeometryMode(POLY_OPA_DISP++, G_SHADING_SMOOTH);
    gSPTexture(POLY_OPA_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
    // Both skin patterns, mixed as the skin mixes them (so the fade blends into the rim), times the vertex colour;
    // the second scrolls the other way from the gullet's, slowly.
    gDPSetCycleType(POLY_OPA_DISP++, G_CYC_2CYCLE);
    gDPSetRenderMode(POLY_OPA_DISP++, G_RM_FOG_SHADE_A, G_RM_AA_ZB_OPA_SURF2);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 255, 255, 255, 255);
    gDPSetEnvColor(POLY_OPA_DISP++, 0, 0, 0, 160);
    gDPSetCombineLERP(POLY_OPA_DISP++, TEXEL0, TEXEL1, ENV_ALPHA, TEXEL1, 0, 0, 0, 1, COMBINED, 0, SHADE, 0, 0, 0, 0,
                      COMBINED);
    gDPLoadTextureBlock(POLY_OPA_DISP++, gLikeLikeBodyPattern1Tex, G_IM_FMT_RGBA, G_IM_SIZ_16b, 16, 16, 0,
                        G_TX_MIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, 4, 4, G_TX_NOLOD, G_TX_NOLOD);
    gDPLoadMultiBlock(POLY_OPA_DISP++, gLikeLikeBodyPattern2Tex, 0x0100, 1, G_IM_FMT_RGBA, G_IM_SIZ_16b, 16, 16, 0,
                      G_TX_MIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, 4, 4, 0, 0);
    gSPDisplayList(POLY_OPA_DISP++,
                   Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 0, 0, 16, 16, 1, 0, (-(s32)(scrollFactor / 3)) & 0x7F, 16,
                                      16, 0, 0, 0, -EnRr_ScrollStep(this, 3)));

    CLOSE_DISPS(play->state.gfxCtx);
}

// EnRr_PoseRings on three segments. The control points are the Like-Like's (each segment's wave rotation and
// reaction offsets summed up the body, its height with the chew, reactions and y-squish, its scale with the pulse),
// with the Rupee-Like's pose on top: the bob's lean shared up the segments, the nod on the top one, the squash on
// the heights and the opening's widening. Then the same Catmull-Rom spline, annuli pinch (up to the top ring's
// widest point, where the roll starts), swallowed-player bulge and per-ring jiggle. The third segment's rings take
// their heights along its own rest profile (the annulus, then the roll). Inner and wall rows are posed in the frame
// of the ring at their height, at the rim's scale.
// Called from Update with mtx NULL (keeps the top ring's frame for gameplay), and from Draw to build the matrices.
static void Rl_PoseRings(EnRr* this, PlayState* play, Mtx* mtx) {
    EnRrRupeeLike* rl = &this->rl;
    const f32 toBin = 32768.0f / M_PI;
    const f32 ringH = RL_RING_H * RL_LOCAL;
    const f32 restTop = sRlRow[RL_VIS_RINGS - 1].restY - 2.0f * ringH; // the top segment, crease to rim top
    f32 sq = CLAMP(rl->squash, 0.5f, 1.5f);
    f32 radial = 1.0f / sqrtf(sq);
    f32 mouthAdd = (MIN(rl->mouth, RL_MOUTH_CAP) - 1.0f) * RL_MOUTH_WIDEN * RL_LOCAL;
    f32 absX[RL_GAPS + 1];
    f32 absY[RL_GAPS + 1];
    f32 absZ[RL_GAPS + 1];
    f32 absH[RL_GAPS + 1];
    f32 scl[RL_GAPS + 1];
    f32 cumX = 0.0f;
    f32 cumY = 0.0f;
    f32 cumZ = 0.0f;
    MtxF frame[RL_VIS_RINGS];
    f32 ringS[RL_VIS_RINGS];
    f32 prevX = 0.0f;
    f32 prevY = 0.0f;
    f32 prevZ = 0.0f;
    f32 prevH = 0.0f;
    u32 frames = play->gameplayFrames;
    bool jiggleStep = (frames != this->ringJiggleFrame);
    bool jiggleReset = jiggleStep && (frames != this->ringJiggleFrame + 1);
    s32 i;

    absX[0] = absY[0] = absZ[0] = absH[0] = 0.0f;
    scl[0] = this->bodySegs[0].scale + this->bodySegs[0].scaleOfs;
    for (i = 1; i <= RL_GAPS; i++) {
        EnRrStruct* seg = &this->bodySegs[i];
        f32 w = sRlRingLeanW[i - 1];
        f32 restH = (i < RL_GAPS) ? ringH : restTop;
        // The Like-Like's heights are authored on its own segment lengths: carried over in proportion.
        f32 k = restH / CLAMP_MIN(EnRr_SegRestHeight(this, i), 1.0f);

        cumX += seg->rot.x + seg->rotOfs.x;
        cumY += seg->rot.y + seg->rotOfs.y;
        cumZ += seg->rot.z + seg->rotOfs.z;
        absX[i] = cumX + (rl->leanX * w + ((i == RL_GAPS) ? rl->nod : 0.0f)) * toBin;
        absY[i] = cumY;
        absZ[i] = cumZ - rl->leanZ * w * toBin;
        absH[i] = absH[i - 1] + ((seg->height + seg->heightOfs) * k + restH * (1.0f + seg->ySquishMod)) * sq;
        scl[i] = (seg->scale + seg->scaleOfs) * (1.0f + seg->scaleMod);
        if (i == RL_GAPS) {
            scl[i] /= RL_RIM_SEG_SCALE; // its scale is sized for the Like-Like's mouth FX (EnRr_MouthRimRadius)
        }
    }
    this->ringJiggleFrame = frames;

    Matrix_Push();
    Matrix_Get(&frame[0]);
    ringS[0] = scl[0] * RL_BASE_PINCH * radial; // the Like-Like's deep starting crease

    for (i = 1; i < RL_VIS_RINGS; i++) {
        f32 u = (f32)i / RL_RPG;
        s32 seg = MIN((s32)u, RL_GAPS - 1);
        f32 lt = u - seg;
        s32 i0 = MAX(seg - 1, 0);
        s32 i2 = MIN(seg + 1, RL_GAPS);
        s32 i3 = MIN(seg + 2, RL_GAPS);
        f32 ht = (seg == RL_GAPS - 1) ? (sRlRow[i].restY - 2.0f * ringH) / restTop : lt;
        EnRrRingJiggle* jig = &this->ringJiggle[i];
        f32 jigK = RR_JIGGLE_K_BASE + (RR_JIGGLE_K_TOP - RR_JIGGLE_K_BASE) * ((f32)i / (RL_VIS_RINGS - 1));
        f32 tx = EnRr_CatmullRom1D(absX[i0], absX[seg], absX[i2], absX[i3], lt);
        f32 ty = EnRr_CatmullRom1D(absY[i0], absY[seg], absY[i2], absY[i3], lt);
        f32 tz = EnRr_CatmullRom1D(absZ[i0], absZ[seg], absZ[i2], absZ[i3], lt);
        f32 th = EnRr_CatmullRom1D(absH[i0], absH[seg], absH[i2], absH[i3], ht);
        f32 s = EnRr_CatmullRom1D(scl[i0], scl[seg], scl[i2], scl[i3], lt) * radial;

        if (i <= RL_TUBE_RING) {
            // The annuli: pinched at the creases, full in between.
            s *= (1.0f - RL_VALLEY_DEPTH) + RL_VALLEY_DEPTH * powf(fabsf(sinf(lt * M_PI)), 0.75f);
        }
        s *= EnRr_BulgeFactor(this, (f32)i / (RL_VIS_RINGS - 1));
        tx = EnRr_JiggleAxis(jig, RR_JIG_ROT_X, tx, jigK, RR_JIGGLE_ROT_AMT, jiggleReset, jiggleStep);
        tz = EnRr_JiggleAxis(jig, RR_JIG_ROT_Z, tz, jigK, RR_JIGGLE_ROT_AMT, jiggleReset, jiggleStep);
        th = EnRr_JiggleAxis(jig, RR_JIG_HEIGHT, th, jigK, RR_JIGGLE_HEIGHT_AMT, jiggleReset, jiggleStep);
        s = EnRr_JiggleAxis(jig, RR_JIG_SCALE, s, jigK, RR_JIGGLE_SCALE_AMT, jiggleReset, jiggleStep);

        Matrix_Translate(0.0f, th - prevH, 0.0f, MTXMODE_APPLY);
        Matrix_RotateZYX((s16)(tx - prevX), (s16)(ty - prevY), (s16)(tz - prevZ), MTXMODE_APPLY);
        Matrix_Get(&frame[i]);
        ringS[i] = s;
        prevX = tx;
        prevY = ty;
        prevZ = tz;
        prevH = th;
    }

    if (mtx == NULL) {
        rl->rimMtx = frame[RL_VIS_RINGS - 1];
        rl->rimScale = ringS[RL_VIS_RINGS - 1];
        rl->posed = true;
    } else {
        for (i = 0; i < RL_ALL_ROWS; i++) {
            RlRowInfo* row = &sRlRow[i];
            s32 f = row->frame;
            f32 s = (i < RL_VIS_RINGS) ? ringS[i] : ringS[RL_VIS_RINGS - 1];
            f32 dy = (row->restY - sRlRow[f].restY) * sq;

            if (row->r > 1.0f) {
                s *= (row->r + mouthAdd * row->mouthW) / row->r;
            }
            Matrix_Put(&frame[f]);
            Matrix_Translate(0.0f, dy, 0.0f, MTXMODE_APPLY);
            if (i == 0) {
                Matrix_Scale(s, 1.0f, s, MTXMODE_APPLY); // the base, as the Like-Like's (the bottom cap uses it too)
            } else {
                Matrix_Scale(s, s, s, MTXMODE_APPLY);
            }
            MATRIX_TOMTX(&mtx[i]);
        }
    }
    Matrix_Pop();
}

// Rolling buffer, as EnRr_DrawBody: each row is transformed once by its own matrix, alternating blocks A and B.
static void Rl_DrawPosedRows(PlayState* play, Mtx* mtx, s32 first, s32 last) {
    s32 i;

    OPEN_DISPS(play->state.gfxCtx);

    for (i = first; i <= last; i++) {
        s32 block = ((i - first) & 1) ? RR_SLOT_BLOCK_B : RR_SLOT_BLOCK_A;

        gSPMatrix(POLY_OPA_DISP++, &mtx[i], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(POLY_OPA_DISP++, &sRlRowVtx[i * RR_RING_VTX], RR_RING_VTX, block);
        if (i > first) {
            gSPDisplayList(POLY_OPA_DISP++, RR_STRIP_FOR(block));
        }
    }

    CLOSE_DISPS(play->state.gfxCtx);
}

// The stalk, under the body's skin material. Welded to the drawn top ring (base, arch and resting tip ride its
// frame, Rl_StalkRest) and bent toward the lagging tip. Each ring is a static unit ring posed by its own matrix
// (translate, turn along the curve, scale to its radius), so the frame interpolation carries it at the monitor's rate.
static void Rl_DrawStalk(EnRr* this, PlayState* play) {
    EnRrRupeeLike* rl = &this->rl;
    f32 cs = Math_CosS(this->actor.shape.rot.y);
    f32 sn = Math_SinS(this->actor.shape.rot.y);
    Vec3f base;
    Vec3f ctrl;
    Vec3f tipRest;
    Vec3f tip = rl->stalkTip;
    s32 i;

    // The control point shifts by half the tip's lag, so the whole arch bends with it.
    Rl_StalkRest(this, &base, &ctrl, &tipRest);
    ctrl.x += (tip.x - tipRest.x) * 0.5f;
    ctrl.y += (tip.y - tipRest.y) * 0.5f;
    ctrl.z += (tip.z - tipRest.z) * 0.5f;

    OPEN_DISPS(play->state.gfxCtx);

    for (i = 0; i <= RL_STALK_SEGS; i++) {
        f32 t = (f32)i / RL_STALK_SEGS;
        // Tapers to a point over the last RL_STALK_POINT of its length.
        f32 point = CLAMP((1.0f - t) / RL_STALK_POINT, 0.0f, 1.0f);
        f32 s = MAX(RL_LERP(RL_STALK_R0, RL_STALK_R1, t) * point, 0.01f) * rl->size * rl->deathScale / RL_STALK_VTX_R;
        s32 block = (i & 1) ? RL_BLOCK_B : RL_BLOCK_A;
        Vec3f c;
        Vec3f tan;
        f32 lx;
        f32 lz;

        Rl_Bezier(&base, &ctrl, &tip, t, &c, &tan);
        Rl_Normalize(&tan);
        // The tangent in the actor's yaw frame, as pitch then roll of the ring's up axis.
        lx = tan.x * cs - tan.z * sn;
        lz = tan.x * sn + tan.z * cs;
        Matrix_Translate(c.x, c.y, c.z, MTXMODE_NEW);
        Matrix_RotateY(BINANG_TO_RAD(this->actor.shape.rot.y), MTXMODE_APPLY);
        Matrix_RotateX(atan2f(lz, tan.y), MTXMODE_APPLY);
        Matrix_RotateZ(-asinf(CLAMP(lx, -1.0f, 1.0f)), MTXMODE_APPLY);
        Matrix_Scale(s, s, s, MTXMODE_APPLY);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(POLY_OPA_DISP++, &sRlStalkVtx[i * RL_STALK_ROW_VTX], RL_STALK_ROW_VTX, block);
        if (i > 0) {
            gSPDisplayList(POLY_OPA_DISP++, (block == RL_BLOCK_B) ? sRlStalkStripAB : sRlStalkStripBA);
        }
    }

    CLOSE_DISPS(play->state.gfxCtx);
}

// The lure: a rupee (green, blue or red), a recovery heart or a small magic jar, by drain subtype, hanging off the
// stalk tip, tilted along the pendulum and spinning slowly.
static void Rl_DrawLure(EnRr* this, PlayState* play) {
    static const char* sRupeeTex[] = { gRupeeGreenTex, gRupeeBlueTex, gRupeeRedTex, gRupeeGreenTex };
    EnRrRupeeLike* rl = &this->rl;
    s32 subtype = EN_RR_GET_DRAIN_SUBTYPE(this);
    bool gi = subtype == RR_DRAIN_LIFE || subtype == RR_DRAIN_MAGIC;
    f32 half = !gi ? RL_LURE_HALF : (subtype == RR_DRAIN_LIFE) ? RL_LURE_HEART_HALF : RL_LURE_JAR_HALF;
    f32 scale = !gi ? RL_LURE_SCALE : (subtype == RR_DRAIN_LIFE) ? RL_LURE_HEART_SCALE : RL_LURE_JAR_SCALE;
    Vec3f d;
    f32 h;

    Math_Vec3f_Diff(&rl->lurePos, &rl->stalkTip, &d);
    h = sqrtf(SQ(d.x) + SQ(d.z));

    OPEN_DISPS(play->state.gfxCtx);

    Matrix_Translate(rl->lurePos.x, rl->lurePos.y, rl->lurePos.z, MTXMODE_NEW);
    if (h > 0.001f) {
        Matrix_RotateY(atan2f(-d.x, -d.z), MTXMODE_APPLY);
        Matrix_RotateX(atan2f(h, -d.y), MTXMODE_APPLY);
    }
    Matrix_Translate(0.0f, (RL_LURE_RAISE - half) * rl->size * rl->deathScale, 0.0f, MTXMODE_APPLY);
    Matrix_RotateY(BINANG_TO_RAD(rl->lureSpin), MTXMODE_APPLY);
    Matrix_Scale(scale * rl->size * rl->deathScale, scale * rl->size * rl->deathScale, scale * rl->size * rl->deathScale,
                 MTXMODE_APPLY);

    if (gi) {
        // Get-item models: GetItem_Draw sets up its own render mode and loads the current matrix.
        GetItem_Draw(play, subtype == RR_DRAIN_LIFE ? GID_HEART : GID_MAGIC_SMALL);
    } else {
        Gfx_SetupDL_25Opa(play->state.gfxCtx);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPSegment(POLY_OPA_DISP++, 0x08, SEGMENTED_TO_VIRTUAL(sRupeeTex[EN_RR_GET_RUPEE_COLOR(this)]));
        gSPDisplayList(POLY_OPA_DISP++, gRupeeDL);
    }

    CLOSE_DISPS(play->state.gfxCtx);
}

// The Like-Like's generative draw, cut to the Rupee-Like: its bottom cap and annuli, the inner-tube top ring and the
// opening (gullet material), then the stalk, the Like-Like's slime effects and the lure.
void EnRrRupee_Draw(Actor* thisx, PlayState* play) {
    EnRr* this = (EnRr*)thisx;
    Mtx* rowMtx;

    Rl_BuildStatic();
    if (sRrStaticNumRings == 0) {
        EnRr_BuildStaticGeometry(RR_MAX_VISUAL_RINGS); // the Like-Like's bottom cap and strips, if none has drawn yet
    }

    // Actor_Draw has already set up translate / rotate / scale (actor.scale = size x RL_BASE_SCALE).
    rowMtx = Graph_Alloc(play->state.gfxCtx, RL_ALL_ROWS * sizeof(Mtx));
    Rl_PoseRings(this, play, rowMtx);

    // Outside, over the rim and in, lit; the stalk under the same material.
    Rl_SetupSkin(this, play);
    EnRr_DrawBottomCap(this, play, rowMtx);
    Rl_DrawPosedRows(play, rowMtx, 0, RL_LIT_ROWS - 1);
    if (this->rl.physInit) {
        Rl_DrawStalk(this, play);
    }

    // The opening's wall and floor. Its first row repeats the last lit row, so the two meet without a gap.
    Rl_SetupHole(this, play);
    Rl_DrawPosedRows(play, rowMtx, RL_LIT_ROWS, RL_ALL_ROWS - 1);

    OPEN_DISPS(play->state.gfxCtx);
    gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    CLOSE_DISPS(play->state.gfxCtx);

    EnRr_DrawFx(this, play);
    if (this->rl.physInit) {
        Rl_DrawLure(this, play);
    }
}

#endif // EN_RR_INCLUDE_RUPEE
