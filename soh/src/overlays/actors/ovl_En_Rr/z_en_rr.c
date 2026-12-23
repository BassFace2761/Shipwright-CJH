/*
 * File: z_en_rr.c
 * Overlay: ovl_En_Rr
 * Description: Like Like
 */

#include "z_en_rr.h"
#include "libultraship/bridge.h"
#include "objects/object_rr/object_rr.h"
#include "vt.h"
#include "soh/Enhancements/game-interactor/GameInteractor_Hooks.h"
#include <assert.h>
#include "soh/Enhancements/custom-message/CustomMessageTypes.h"
#include "overlays/actors/ovl_En_Ru1/z_en_ru1.h"
#include "objects/gameplay_keep/gameplay_keep.h"
#include "soh/frame_interpolation.h"

// Custom text: the messages are created in z_message_OTR.cpp and filled in by CustomMessage_RetrieveIfExists
// (OTRGlobals.cpp), the same path SoH uses for its other custom messages. IDs are in CustomMessageTypes.h.
#define TEXT_KNIFE_BROKE TEXT_LIKE_LIKE_KNIFE_BROKE
extern void EnRr_SetKnifeBrokeMessage(void);
// Steal banner through SoH's notification system (OTRGlobals.cpp). Non-blocking, like the remake's
// "Your Hylian Shield was swiped." The TEXT_LIKE_LIKE_ATE_ITEM textbox is still defined if you want it back.
extern void EnRr_NotifySteal(const char* itemName, u8 itemId, const char* suffix);

#define FLAGS                                                                                 \
    (ACTOR_FLAG_ATTENTION_ENABLED | ACTOR_FLAG_HOSTILE | ACTOR_FLAG_UPDATE_CULLING_DISABLED | \
     ACTOR_FLAG_DRAW_CULLING_DISABLED | ACTOR_FLAG_HOOKSHOT_PULLS_PLAYER)

#define THIS ((EnRr*)thisx)

// ==========================================
// BITWISE EXTRACTION MACROS
// ==========================================
// Bit 0: Base Type
#define EN_RR_GET_BASE_TYPE(this) ((this)->actor.params & 0x1)

// Bits 1-2: Drain Subtype (Shift 1)
#define EN_RR_GET_DRAIN_SUBTYPE(this) (((this)->actor.params >> 1) & 0x3)

// Bits 8-9: Rupee-Like lure (Shift 8): 0 green, 1 blue, 2 red rupee. Drain subtype RUPEE only.
#define EN_RR_GET_RUPEE_COLOR(this) (((this)->actor.params >> 8) & 0x3)

// Bits 4-5: Size (Shift 4)
#define EN_RR_GET_SIZE(this) (((this)->actor.params >> 4) & 0x3)

// Bit 6: Orientation (Shift 6)
#define EN_RR_GET_ORIENTATION(this) (((this)->actor.params >> 6) & 0x1)

// Bit 7: Movement (Shift 7)
#define EN_RR_GET_MOVEMENT(this) (((this)->actor.params >> 7) & 0x1)

// Scales all other factors relative to OoT Like Like's base y scale.
#define SCALE_XZ_MULT 1.0f // x/z scale 1:1 with y

// Reference base y scale for small and giant Like-Likes. 
#define BASE_SCALE_Y 0.019f

#define SEG_PHASE_VEL_DEFAULT 2621
#define WOBBLE_SIZE_DEFAULT 2560.0f
#define PULSE_SIZE_DEFAULT 0.15f
#define WOBBLE_DIFF_X_DEFAULT 3.0f
#define WOBBLE_DIFF_Z_DEFAULT 1.0f
#define SCALE_MOD_Y_DEFAULT 0.0675f

#define RR_APPROACH_SPEED 2.0f

// ---- Small size ----
// About 15% quicker in everything (RR_SMALL_TEMPO: the wave, its steps and walk, and every timed pose, through
// RR_TF), a little bouncier. Holding someone it moves like the normal size (same tempo and chew), but chews 32 times
// for half the damage and looks stuffed (bigger bulge, smaller pulse). Adult Link doesn't fit: he stays
// head-first in the mouth with his legs out for the whole grab (so his boots are safe).
#define RR_SMALL_SCALE_Y 0.011f
#define RR_SMALL_HEALTH 3           // half the normal size's
#define RR_SMALL_TEMPO 1.15f        // time runs this much faster: frame counts / this, wave speed and walk x this
#define RR_SMALL_BOUNCE 1.3f        // idle pulse and per-ring jiggle, x this
#define RR_SMALL_CHEWS 32           // every grab, steal or not
#define RR_SMALL_CHEW_DAMAGE 2      // half the normal size's
#define RR_SMALL_CHEW_SLIME 25
#define RR_SMALL_BULGE 1.35f        // the held player's bulges, x this: it looks stuffed
#define RR_SMALL_STUFFED_PULSE 0.7f // pulse wave size while holding someone: too stuffed to stretch much
#define RR_SMALL_ADULT_MOUTH 0.72f  // holding adult Link: the opening's average radius, x his collider radius
#define RR_SMALL_ADULT_LEGS_OUT 0.3f // ...and this share of his height sticks out of the mouth

// ---- Giant size ----
// Hefty and sluggish: everything runs at RR_GIANT_TEMPO (every timed pose through RR_TF, the wave and its steps, the
// walk), the grab included. Each chew is one second (16 frames at this tempo) and lands three quarter-heart hits through
// the compress, at most 8 chews a grab. A bigger pulse wave while chewing, and it sounds deeper.
#define RR_GIANT_SCALE_Y 0.0275f
#define RR_GIANT_TEMPO 0.8f         // time runs this much slower: frame counts / this, wave speed and walk x this
#define RR_GIANT_PULSE 0.175f       // pulse wave size while chewing (normal 0.15)
#define RR_GIANT_CHEWS 8            // most chews a grab, steal or not
#define RR_GIANT_CHEW_DAMAGE 4      // 1/4 heart, three times a chew (the impact, then RR_GIANT_CHEW_HITS more)
#define RR_GIANT_PITCH -3           // sound pitch, semitones (normal -1)

#define EN_RR_IS_SMALL(this) (EN_RR_GET_SIZE(this) == RR_SIZE_SMALL)
#define EN_RR_IS_GIANT(this) (EN_RR_GET_SIZE(this) == RR_SIZE_GIANT)
#define EN_RR_SMALL_ADULT(this) (EN_RR_IS_SMALL(this) && LINK_IS_ADULT)
// Holding someone (grab reel, swallow, settle, chew) runs at the normal size's tempo. The grab and throw setups
// set actionFunc before any RR_TF so their timers are made at the tempo of the action that uses them.
#define EN_RR_HOLDING(this) ((this)->actionFunc == EnRr_GrabPlayer || (this)->actionFunc == (ActorFunc)EnRr_GrabRuto)
#define RR_TEMPO(this)                                                                                     \
    (EN_RR_IS_GIANT(this) ? RR_GIANT_TEMPO : (EN_RR_IS_SMALL(this) && !EN_RR_HOLDING(this)) ? RR_SMALL_TEMPO : 1.0f)
#define RR_TF(n) EnRr_TempoFrames(this, (n))  // a frame count at this size's tempo
#define RR_TFF(n) ((n) / RR_TEMPO(this))       // the same for fractional frames

void EnRr_GrabPlayer(EnRr* this, PlayState* play); // for EN_RR_HOLDING
void EnRr_GrabRuto(EnRr* this, PlayState* play);

static s16 EnRr_TempoFrames(EnRr* this, s32 frames) {
    if (frames <= 0) {
        return frames;
    }
    return (s16)MAX(1, (s32)((f32)frames / RR_TEMPO(this) + 0.5f));
}

// Reach (Phase 4b)
typedef enum {
    RR_REACH_NONE,
    RR_REACH_REEL,    // initial reel back (mouth deflects hits)
    RR_REACH_CAST,    // throws its head up and forward into a ready pose
    RR_REACH_WAIT,    // holds with the mouth open, tracking the player (mouth deflects hits)
    RR_REACH_PREP,    // pulls back again while a reverse wave runs up the body
    RR_REACH_LUNGE,   // fixed-length strike; the only state that can grab
    RR_REACH_RETRACT, // pulls back in
    RR_REACH_RECOVER, // stands itself back up before it can move again
    RR_REACH_CATCH    // player falling from above: straight up, mouth wide, waiting to lunge
} EnRrReachState;

#define RR_REACH_REEL_FRAMES 2
#define RR_REACH_CAST_FRAMES 4
#define RR_REACH_WAIT_FRAMES 10      // hold before the prep reel (was 15)
#define RR_REACH_PREP_FRAMES 11     // pull up (RR_REACH_PULL_FRAMES), then rise up and over with the mouth opening
#define RR_REACH_PULL_FRAMES 3
#define RR_REACH_LUNGE_FRAMES 2     // each segment's travel time in the strike (the mouth arrives after the stagger)
// Strike timing: the base starts first and each segment follows RR_STRIKE_STAGGER frames later (spread over the
// segment count), so the bend travels up the body like a whip and the mouth arrives last. Each segment eases in
// (slow start, fast finish); the mouth overshoots its bend a little on arrival and settles back.
#define RR_STRIKE_STAGGER 2.0f      // frames from the base starting to the mouth starting
#define RR_STRIKE_EASE_POW 2.0f     // 1 = constant speed, 2 = ease in
#define RR_STRIKE_OVERSHOOT 0.2f    // mouth segment's extra bend on arrival, as a share of its bend
#define RR_STRIKE_SETTLE 3          // frames for that to settle
#define RR_TWEEN_EASE_IN 0
#define RR_TWEEN_SMOOTH 1
#define RR_TWEEN_EASE_OUT 2 // fast start, soft landing (the throw's follow-through)
// Catch: from wherever the strike caught the player, the body eases back in (smoothstep) instead of stepping to
// the reel pose, and the mouth's recoil jolt is softer.
#define RR_GRAB_RECOIL_FRAMES 14
#define RR_LUNGE_END_WAVE_VEL 3000    // wave speed once the lunge is fully stretched (6000 through the prep/strike)
#define RR_LUNGE_END_WAVE_RATE 400    // per frame
#define RR_CATCH_MOUTH 0.34f          // lips clamp this far on the catch (was 0.4)
#define RR_CATCH_CLOSE_FRAMES 6       // ...in this many frames (it used to take the whole recoil, 10-14)
#define RR_CATCH_BULGE_FROM 0.75f     // the swallow bulge: a swollen neck just under the lips (0 = base, 1 = mouth)...
#define RR_CATCH_BULGE_TO 0.65f       // ...pushed a little way down the neck (was 0.89 -> 0.78)
#define RR_CATCH_BULGE_WIDTH 0.12f    // (was 0.93 -> 0.78, 0.16 wide: its edge swelled the lips themselves)
#define RR_CATCH_BULGE_AMP 0.26f
#define RR_BULGE_RIM_FADE 0.1f        // the throat/catch bulges fade out over this top share of the body: tight lips
#define RR_CATCH_BULGE_FRAMES RR_TF(RR_GRAB_RECOIL_FRAMES) // shrinks away as the mouth draws back in
#define RR_CATCH_BULGE_ATTACK 4       // rises just after the lips close, then shrinks the rest of the way
#define RR_CATCH_DRIBBLE 10           // dribble squeezed out over the lips as they close on whoever was caught
#define RR_CATCH_DRIBBLE_HANG 14      // ...clinging up to this many frames before it falls
#define RR_REACH_LUNGE_HOLD 6        // frames held at the bottom of the slam (remake: a beat, then it springs up)
#define RR_REACH_RETRACT_FRAMES 12  // the whip back is slower than the strike
#define RR_REACH_RECOVER_FRAMES 8
#define RR_REACH_CATCH_GIVEUP 60
// Before it may reach again (after a reach, a throw or a release): this many wave crossings, i.e. one full step
// (each crossing is a half step: the dust ring and bubble). Counted in phaseCycleCount, so it always ends on a step.
// Not after swallowing an item (RR_SWALLOW_REACH_CYCLES) or the underwater vacuum.
#define RR_REACH_RETRY_STEPS 2      // (was 9 frames after a reach, 40 frames after a throw)
#define RR_THROW_REACH_CYCLES 4     // after spitting out the player or Ruto without stealing (EnRr_SetupNeutral)
#define RR_LUNGE_BITE_FRAMES 2      // the mouth snaps shut over these frames
#define RR_LUNGE_GRAB_EXTRA 2       // extra grabbing frames held at full stretch after the extension (the bite runs
                                    // over them), before the rubberband
#define RR_LUNGE_BITE_MOUTH 0.4f    // mouth scale when it snaps shut
#define RR_EARLY_LUNGE_MOUTH 0.45f  // early lunge range: this much of the mouth radius... (was 0.4, then 0.5)
#define RR_EARLY_LUNGE_PLAYER 0.5625f // ...plus this much of the player's radius, from the chest to the mouth
#define RR_MOUTH_RADIUS 30.0f       // grab range at the mouth (old mouth sphere radius, before size scaling)
#define RR_LUNGE_LENGTH_ROAM 3800.0f // extra spine length at full lunge, local units (old max was 3500)
#define RR_LUNGE_LENGTH_STAT 4800.0f // (old max was 4500)
// Remake lunge: it rises up and over the target with the mouth wide, then slams down onto it, mouth facing down.
#define RR_LUNGE_AIM_HEIGHT 0.5f    // aim point up the target's body (0 = feet, 1 = head): ceiling types
#define RR_LUNGE_AIM_HEIGHT_FLOOR 0.8f // floor types: aimed at 0.5, the mouth landed down by his feet (coming down onto
                                       // him, it comes in low), so aimed higher to land a little above his middle
// ---- Lunge, ? version ----
// Cast: the mouth whips forward into a ? : the stem leans back a little and the top curls over, with most of the
// curl in the top segments so the mouth itself points at the player.
#define RR_CAST_LEAN (-0x0400)      // stem's lean back, total (base-weighted); negative leans it forward (was 0x0C00
                                    // back, which needed a tight hook that folded the mouth into the body)
#define RR_CAST_LEAN_POW 1.0f       // how much the lean favours the base ((1 - t)^pow)
#define RR_CAST_HOOK_POW 1.3f       // how tightly the curl gathers at the mouth (t^pow); spread over the upper half
                                    // (was 1.8: most of it in the mouth segment, which clipped into the neck)
// Reel and cast height, stacked (seg i gets i x this): none, the body keeps its standing lengths. The squat
// (RR_REACH_BOTTOM_HEIGHT) starts with the prep.
#define RR_CAST_HEIGHT 0.0f
#define RR_CAST_HOOK_MIN 0x2000     // limits on where the mouth points (0x4000 = level, more = down)
#define RR_CAST_HOOK_MAX 0x6400      // (was 0x7000: it pointed further down, tucking the mouth under)
#define RR_CAST_WHIP 1.15f          // the cast overshoots its curl by this much, then settles in the wait
#define RR_CAST_SETTLE_FRAMES 4
// Prep: the curled top of the ? is drawn up and back.
#define RR_PREP_LEAN 0x2000         // stem's lean back at the end of the prep, total
#define RR_PREP_HOOK_KEEP 0.8f      // share of the cast's curl kept while drawn back
#define RR_PREP_PULL_SHARE 0.6f     // how far the quick first part of the prep gets
// Strike shape: every segment bends by the same angle, and the extra length is graduated up the body (segment i
// gets i shares), both solved so the mouth lands on the target (EnRr_SolveLunge). Typically about 0x1700 per
// segment (4 segments) for a level target.
#define RR_LUNGE_SEG_ANGLE_MAX 0x2000 // per segment, for 4 segments
#define RR_LUNGE_OVERREACH 1.2f     // mouth lands this far along the line to the target (past it, through the player)
// Out of reach (length maxed): the bend keeps going until the mouth points at the target, up to this share of the
// way, so it still whips down toward the player instead of stopping short and level.
#define RR_LUNGE_FAR_AIM 1.0f
#define RR_LUNGE_RUBBER 0.8f        // length kept after the rubberband
#define RR_LUNGE_RUBBER_FRAMES 3
// During the prep the bottom half of the body squats to this share of its rest
// height; the retract stands it back up.
#define RR_REACH_BOTTOM_HEIGHT 0.5f
// Whip back: the base stands up first while the top stays curled, then the top flicks up in the recover.
#define RR_RETRACT_LEAN (-0x0800)
#define RR_RETRACT_HOOK 0x0C00
#define RR_PREP_OVER_HEIGHT 600.0f  // extra length over the whole body (rest is 4500): it rises tall
#define RR_PREP_OVER_MOUTH 1.9f     // mouth opens to its widest
#define RR_SLAM_SPRAY_COUNT 10      // slime that splashes out when it hits

// Segment-count scaling. Pose values (heights, bends, taper) are authored for the original 4-segment body and
// scaled to the real segment count, so the overall shape stays the same when EN_RR_BODY_SEG_COUNT changes.
#define RR_REF_SEGS 4
#define RR_REF_SEG_SUM 10 // 1 + 2 + 3 + 4, for stacked heights
#define RR_REF_SEG_LEN { 1.0f, 1.0f, 1.0f, 1.5f } // reference segment lengths, x BASE_SEG_HEIGHT
#define RR_SEG_SCALE ((f32)RR_REF_SEGS / (EN_RR_BODY_SEG_COUNT - 1))  // for static anim tables
#define RR_NEUTRAL_TAPER (0.15f / (EN_RR_BODY_SEG_COUNT - 1))         // per-segment taper, mouth ends at 0.85

// Grab (Phase 4c)
typedef enum {
    RR_GRAB_NONE,
    RR_GRAB_FOLLOW,  // caught mid-lunge: the strike carries on to full stretch with the player in the mouth
    RR_GRAB_REEL,    // caught: mouth clamps, body retracts with the player at the mouth
    RR_GRAB_SWALLOW, // full retraction, player slides down and becomes a bulge
    RR_GRAB_SETTLE,  // quick pulse, then a slow settling pulse
    RR_GRAB_TO_CHEW, // short blend from the settle pose into the first chew
    RR_GRAB_CHEW     // compress / bounce cycles; each chew deals damage
} EnRrGrabState;

#define RR_GRAB_REEL_MAX_FRAMES 14  // failsafe if the mouth never retracts halfway
#define RR_GRAB_SWALLOW_FRAMES 10
#define RR_GRAB_SETTLE_FRAMES 18
#define RR_GRAB_TO_CHEW_FRAMES 6    // RR_GRAB_TO_CHEW: blend from the settle pose into the first chew's pose
#define RR_GRAB_CHEW_FRAMES 16      // one chew: compress for half, bounce for half
#define RR_GRAB_CHEWS 8             // normal grab
#define RR_GRAB_CHEWS_STEAL 16      // grab that ends in a steal
#define RR_GRAB_CHEW_DAMAGE 4       // 1/4 heart (16 health units per heart)
// Slime per chew, in frames of the player's slime debuff (20 per second). The only source of slime: a full grab
// is 16 x 75 = 1200 (60 s) for a steal, 8 x 75 = 600 (30 s) otherwise. Struggling free early means fewer chews.
#define RR_GRAB_CHEW_SLIME 75
#define RR_GRAB_BULGE_AMP 0.15f     // how far the bulge swells out
#define RR_GRAB_BULGE_WIDTH 0.9f    // how far it stretches along the body (0..1)
// The grab bulges were tuned at y scale 0.017 with x/z 0.017 * 15/13. They're scaled from there so the bulge keeps
// the same size in world units (whoever is inside is the same size whatever the Like-Like's size).
#define RR_BULGE_REF_SCALE_Y 0.017f
#define RR_BULGE_REF_SCALE_XZ (0.017f * 0.015f / 0.013f)
#define RR_GRAB_THROAT_BULGE 0.2f   // bulge in the throat while the catch retracts; eases into RR_GRAB_BULGE_AMP
#define RR_GRAB_THROAT_POS 0.7f    // where the throat bulge sits (0 = base, 1 = mouth) (was 0.8)
#define RR_CHEW_ARCH_BACK 0x500     // with someone inside it arches back slightly (total, binangs), mostly near the top
#define RR_CHEW_ARCH_HOOK 0.5f      // share of the arch weighted toward the top
#define RR_CHEW_ARCH_POW 1.5f
#define RR_RUTO_HEIGHT 40.0f
#define RR_CHEW_MOUTH_SCALE 0.45f   // mouth clamps tight while chewing
#define RR_CHEW_MOUTH_COMPRESS (RR_CHEW_MOUTH_SCALE * 0.9f)          // closes 10% more at the bottom
#define RR_CHEW_MOUTH_BOUNCE ((RR_CHEW_MOUTH_SCALE + 0.08f) * 1.25f)  // opens 25% more at the top
#define RR_CHEW_PULSE 0.15f         // body wave pulse while chewing (subtle)
// Chew wave: the vanilla-style continuous wave (constant phase), one full cycle per chew so it stays in step
// with the bounce. Its phase velocity also drives the texture scroll, so the skin keeps scrolling while chewing.
#define RR_CHEW_FRAMES(this) RR_TF(RR_GRAB_CHEW_FRAMES)     // one chew at this size's tempo (giant: 20, 1 s)
#define RR_SQUASH_FRAMES(this) RR_TF(RR_CHEW_SQUASH_FRAMES) // its compress (giant: 6)
#define RR_CHEW_WAVE_VEL ((s16)((0x10000 / RR_CHEW_FRAMES(this)) / RR_TEMPO(this))) // one wave cycle per chew (EnRr_AdvancePhase puts the tempo back)
// Follow-through: once the body has pulled Link in and stands back up, it overshoots and wobbles before settling.
#define RR_FOLLOW_AMP_SCALE 0.2f    // swing size as a share of the lunge's total bend
#define RR_FOLLOW_AMP_MIN 0x300
#define RR_FOLLOW_AMP_MAX 0x1800
#define RR_FOLLOW_PERIOD 12         // frames per wobble
#define RR_FOLLOW_FRAMES 30         // until it has died out
// Chew rocking: each chew leans a little to alternating sides (with some randomness) and twists slightly,
// peaking at the top of the bounce and returning by the next impact.
#define RR_CHEW_ROCK_AMP 0x500      // total sideways lean (binangs)
#define RR_CHEW_ROCK_JITTER 0x1800  // random spread of the lean direction around straight sideways
#define RR_CHEW_TWIST_AMP 0x600     // total twist around the body's axis
#define RR_CHEW_SCROLL_BASE 0.4f    // texture scroll per frame while chewing, before motion (idle is about 1.0)
#define RR_CHEW_SCROLL_GAIN 0.035f  // extra scroll per unit of chew height change this frame (fast at the squash,
                                    // slowing to almost nothing as it hangs at the peak)
#define RR_CHEW_WAVE_SYNC 0x4000    // phase at each impact: 0x4000 = pulse crest at the mouth (and base), rolling down the body
#define RR_STRUGGLE_INPUTS 12       // wiggles needed to force a throw
#define RR_STRUGGLE_RECOVERY 4      // frames after a wiggle before the next one counts (was 5)
// Struggle presses: soft and broad, like pushing on a foot-thick wall of flesh. Each wiggle presses the wall in
// two wide patches, one around the player's upper body and one around the lower, so the area pushed scales with
// the player's size inside it (a child's presses sit closer together and are narrower than an adult's).
#define RR_STRUGGLE_AMP 0.065f      // swell per press (was 0.13)
#define RR_STRUGGLE_SPREAD 0.55f    // presses sit this far above and below the player's middle, x half-height
#define RR_STRUGGLE_WIDTH 0.9f      // width of each press, x half-height (along the body)
#define RR_STRUGGLE_FRAMES 9        // rise and fall (was 12)
#define RR_STRUGGLE_ATTACK 2        // was 3: the push lands quicker
#define RR_STRUGGLE_PULSE 0.025f    // the whole body swells with each push (was 0.05)
#define RR_STRUGGLE_JOLT 0x8C0      // the body gives, leaning away from the push (total; was 0x700)
#define RR_STRUGGLE_SPIT 4          // drops squeezed out of the mouth (was 2)
#define RR_CHEW_ARC_COMPRESS 0.1f   // pot-shaped body swell (neck to the segment above the base) at the squash
#define RR_CHEW_ARC_BOUNCE 0.05f    // ...resting swell, eased in (slimmer) at the top of the bounce
#define RR_CHEW_ARC_PEAK_SLIM 0.2f  // how much the swell eases in at the top of the bounce (fraction)
#define RR_CHEW_SQUASH_FRAMES 5     // frames on the "ground": squash down and spring back
#define RR_CHEW_SQUASH_HEIGHT -90.0f // per segment (4-segment reference) at the bottom of the squash
#define RR_CHEW_PEAK_HEIGHT 75.0f   // per segment (4-segment reference) at the top of the bounce

// Slime particles (Phase 6): see EnRr_UpdateFx. Sizes are billboard scales (gEffBubbleDL) at normal size and grow
// with the Like-Like.
typedef enum {
    RR_FX_NONE,
    RR_FX_SPIT,    // flung out of the mouth, arcs down and fades
    RR_FX_DRIBBLE  // clings to the lip, swells and stretches, then falls
} EnRrFxType;

#define RR_FX_SPIT_SIZE 0.22f
#define RR_FX_DRIBBLE_SIZE 0.24f
#define RR_FX_GRAVITY 0.55f        // units per frame per frame
#define RR_FX_CATCH_COUNT 8        // spray when it clamps onto someone
#define RR_FX_RELEASE_COUNT 14     // spray when it spits someone out
#define RR_FX_DROOL_CHANCE 0.012f  // chance per frame of a drip of drool while approaching
#define RR_FX_COUNT_MULT 3         // every spray and dribble spawns this many times the count asked for
#define RR_FX_CEIL_DRIP_CHANCE 0.05f // ceiling types, idle or moving: chance per frame of one drop off the lip (~1 a second)
#define RR_FX_ALPHA 210
#define RR_FX_PRIM_R 250           // creamy, almost clear slime (remake reference)
#define RR_FX_PRIM_G 244
#define RR_FX_PRIM_B 226
#define RR_FX_ENV_R 176
#define RR_FX_ENV_G 150
#define RR_FX_ENV_B 120

// Throw / spit (Phase 4d)
// From the remake (20 fps): a short squat that bulges out, then a whip: the top half snaps forward and down at
// the player's landing spot with the mouth flung wide, lets go as the mouth arrives, keeps dipping for a few
// frames, then slowly rises back with the mouth still open and facing forward, and settles upright.
#define RR_STEAL_GRAB_DELAY 2         // frames between making another enemy let go of Link and grabbing him
#define RR_RUTO_SPIT_DAMAGE 3         // damage taken while holding Ruto before it spits her out
#define RR_THROW_REEL_FRAMES 6        // wind-up squat (was 8)
#define RR_THROW_WINDUP_SCALE 1.12f   // body bulges out in the squat (was 1.05)
#define RR_THROW_CAST_MIN 3           // the snap (was 4..14)
#define RR_THROW_CAST_MAX 6
#define RR_THROW_HOOK 0.6f            // share of the bend carried by the top of the body
#define RR_THROW_HOOK_POW 1.5f
#define RR_THROW_STAGGER 1.5f         // frames from the base starting to the mouth starting
#define RR_THROW_DIP_FRAMES 4         // follow-through after letting go
#define RR_THROW_DIP_BEND 1.2f        // x the throw bend
#define RR_THROW_DIP_HEIGHT -150.0f   // per segment
#define RR_THROW_RECOIL_FRAMES 12     // slow rise, mouth still open and facing forward
#define RR_THROW_RECOIL_BEND 0.45f
#define RR_THROW_RECOIL_MOUTH 1.6f
#define RR_THROW_SETTLE_FRAMES 8      // upright, mouth closes
#define RR_THROW_POP 0.5f             // upward pop on release, x (scale * 375 + 1); 0 = flat as before
#define RR_SPIT_DISTANCE_MULT 0.5f

// Steal priority, first match wins.
typedef enum {
    RR_STEAL_SHIELD,
    RR_STEAL_HELD,   // item in hand when grabbed
    RR_STEAL_TUNIC,
    RR_STEAL_BOOTS,
    RR_STEAL_BOTTLE  // random bottle
} EnRrStealKind;

static const u8 sRrStealPriority[] = { RR_STEAL_SHIELD, RR_STEAL_HELD, RR_STEAL_TUNIC, RR_STEAL_BOOTS,
                                       RR_STEAL_BOTTLE };

#define BASE_SEG_HEIGHT 1000.0f

typedef enum {
    /* 0x0 */ RR_DMG_NONE,
    /* 0x1 */ RR_DMG_STUN,
    /* 0x2 */ RR_DMG_FIRE,
    /* 0x3 */ RR_DMG_ICE,
    /* 0x4 */ RR_DMG_LIGHT_MAGIC,
    /* 0x5 */ RR_DMG_HAMMER,
    /* 0xB */ RR_DMG_LIGHT_ARROW = 11,
    /* 0xC */ RR_DMG_SHDW_ARROW,
    /* 0xD */ RR_DMG_WIND_ARROW,
    /* 0xE */ RR_DMG_SPRT_ARROW,
    /* 0xF */ RR_DMG_NORMAL
} EnRrDamageEffect;

void EnRr_Init(Actor* thisx, PlayState* play);
void EnRr_Destroy(Actor* thisx, PlayState* play);
void EnRr_RestorePlayerShadow(EnRr* this, Player* player);
void EnRr_Update(Actor* thisx, PlayState* play);
void EnRr_Draw(Actor* thisx, PlayState* play2);

void EnRr_Approach(EnRr* this, PlayState* play);
void EnRr_Reach(EnRr* this, PlayState* play);
void EnRr_UnderwaterVacuum(EnRr* this, PlayState* play);
void EnRr_GrabPlayer(EnRr* this, PlayState* play);
void EnRr_ThrowPlayer(EnRr* this, PlayState* play);
void EnRr_GrabRuto(EnRr* this, PlayState* play);
void EnRr_ThrowRuto(EnRr* this, PlayState* play);
void EnRr_ThrowFollow(EnRr* this, PlayState* play);
void EnRr_Death(EnRr* this, PlayState* play);
void EnRr_SwallowItem(EnRr* this, PlayState* play);
void EnRr_Stunned(EnRr* this, PlayState* play);
void EnRr_Idle(EnRr* this, PlayState* play);
void EnRr_SetupIdle(EnRr* this);
void EnRr_SetupSwallowItem(EnRr* this);
void EnRr_SetupDamage(EnRr* this, bool forceStagger);
static void EnRr_SpawnSpit(EnRr* this, Vec3f* dir, s32 count, f32 speed, f32 spread, f32 size);
static void EnRr_SpawnDribble(EnRr* this, s32 count, f32 size, s16 hangMax);
static void EnRr_SpawnSpitUp(EnRr* this, s32 count, f32 speed, f32 spread, f32 size);
static void EnRr_RestoreRuto(EnRr* this, EnRu1* ruto);
static bool EnRr_CylTouchingMouthPlane(EnRr* this, Cylinder16* body);
static void EnRr_SpawnSpitRelease(EnRr* this);
static void EnRr_UpdateFx(EnRr* this, PlayState* play);
static void EnRr_DrawFx(EnRr* this, PlayState* play);

// Animation layer API (defined further down, used by the action setups)
void EnRr_SetPhaseMode(EnRr* this, u8 mode, s16 frames, u8 after, f32 swingAmp, f32 swingRate);
void EnRr_SegAnimPlay(EnRr* this, const EnRrAnimKey* keys, u8 count);
void EnRr_SegAnimApply(EnRr* this, const EnRrAnimKey* key);
static bool EnRr_PlayerFallingAbove(EnRr* this, PlayState* play);
static bool EnRr_HasSomethingToSteal(EnRr* this);
void EnRr_SegAnimStop(EnRr* this, bool releaseRot);
s32 EnRr_ReactStart(EnRr* this, u8 type, s16 duration, s16 attack, f32 amp, s16 dirYaw, u8 flags);
s32 EnRr_ReactBulge(EnRr* this, f32 from, f32 to, f32 width, f32 amp, s16 duration);
void EnRr_ReactRelease(EnRr* this, u8 type);
void EnRr_ReactClear(EnRr* this, u8 type);

void EnRr_InitBodySegments(EnRr* this, PlayState* play);
void EnRr_Damage(EnRr* this, PlayState* play);

const ActorInit En_Rr_InitVars = {
    ACTOR_EN_RR,
    ACTORCAT_ENEMY,
    FLAGS,
    OBJECT_RR,
    sizeof(EnRr),
    (ActorFunc)EnRr_Init,
    (ActorFunc)EnRr_Destroy,
    (ActorFunc)EnRr_Update,
    (ActorFunc)EnRr_Draw,
    NULL,
};

static ColliderCylinderInitType1 sCylinderInit1 = {
    {
        COLTYPE_HIT0,
        AT_NONE,
        AC_ON | AC_TYPE_PLAYER,
        OC1_ON | OC1_TYPE_ALL,
        COLSHAPE_CYLINDER,
    },
    {
        ELEMTYPE_UNK1,
        { 0xFFCFFFFF, 0x00, 0x08 },
        { 0xFFCFFFFF, 0x00, 0x00 },
        TOUCH_ON | TOUCH_SFX_NONE,
        BUMP_ON | BUMP_HOOKABLE,
        OCELEM_ON,
    },
    { 30, 55, 0, { 0, 0, 0 } },
};

// Changed collider from cylinder to sphere; this results in much more visually consistent grabs.
static ColliderJntSphElementInit sbodySphElementsInit[3] = {
    {
        {
            ELEMTYPE_UNK1,
            { 0xFFCFFFFF, 0x00, 0x08 },
            { 0xFFCFFFFF, 0x00, 0x00 },
            TOUCH_ON | TOUCH_SFX_NONE,
            BUMP_ON | BUMP_HOOKABLE,
            OCELEM_ON,
        },
        { 0, { { 0, 0, 0 }, 30 }, 0 },
    },
    {
        {
            ELEMTYPE_UNK1,
            { 0xFFCFFFFF, 0x00, 0x08 },
            { 0xFFCFFFFF, 0x00, 0x00 },
            TOUCH_ON | TOUCH_SFX_NONE,
            BUMP_ON | BUMP_HOOKABLE,
            OCELEM_ON,
        },
        { 0, { { 0, 0, 0 }, 30 }, 0 },
    },
    {
        {
            ELEMTYPE_UNK1,
            { 0xFFCFFFFF, 0x00, 0x08 },
            { 0xFFCFFFFF, 0x00, 0x00 },
            TOUCH_ON | TOUCH_SFX_NONE,
            BUMP_ON | BUMP_HOOKABLE,
            OCELEM_ON,
        },
        { 0, { { 0, 0, 0 }, 30 }, 0 },
    },
};

// Mouth plane: two triangles forming a square over the mouth, placed every frame in EnRr_UpdateMouthPlane.
// COLTYPE_HIT3 = white hitmark, no blood. AC_HARD makes attacks bounce off (and take no damage); hits on it are
// also cleared in EnRr_CollisionCheck before any damage. Explosives (0x8) and magic (0xE0000) are left out of the
// mask, so bombs, Bombchus and Din's Fire pass the mouth and hit the body instead of being cancelled by it.
static ColliderTrisElementInit sMouthTrisElementsInit[2] = {
    {
        { ELEMTYPE_UNK1, { 0x00000000, 0x00, 0x00 }, { 0xFFC1FFF7, 0x00, 0x00 }, TOUCH_NONE,
          BUMP_ON | BUMP_HOOKABLE, OCELEM_NONE },
        { { { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 1.0f } } },
    },
    {
        { ELEMTYPE_UNK1, { 0x00000000, 0x00, 0x00 }, { 0xFFC1FFF7, 0x00, 0x00 }, TOUCH_NONE,
          BUMP_ON | BUMP_HOOKABLE, OCELEM_NONE },
        { { { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f } } },
    },
};

static ColliderTrisInit sMouthTrisInit = {
    { COLTYPE_HIT3, AT_NONE, AC_ON | AC_HARD | AC_TYPE_PLAYER, OC1_NONE, OC2_NONE, COLSHAPE_TRIS },
    2,
    sMouthTrisElementsInit,
};

#define RR_MOUTH_PLANE_SIZE 0.75f // half-width of the plane, as a multiple of the mouth radius (was 1.0)
#define RR_MOUTH_PLANE_RECESS 0.15f // pushed back into the mouth by this share of the plane's half-width

static ColliderJntSphInit sEnRrJntSphInit = {
    {
        COLTYPE_HIT0,
        AT_NONE,
        AC_ON | AC_TYPE_PLAYER,
        OC1_ON | OC1_NO_PUSH | OC1_TYPE_ALL,
        OC2_TYPE_1,
        COLSHAPE_JNTSPH,
    },
    3,
    sbodySphElementsInit,
};

static DamageTable sDamageTable = {
    /* Deku nut      */ DMG_ENTRY(0, RR_DMG_NONE),
    /* Deku stick    */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Slingshot     */ DMG_ENTRY(1, RR_DMG_NORMAL),
    /* Explosive     */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Boomerang     */ DMG_ENTRY(0, RR_DMG_STUN),
    /* Normal arrow  */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Hammer swing  */ DMG_ENTRY(1, RR_DMG_HAMMER),
    /* Hookshot      */ DMG_ENTRY(0, RR_DMG_NONE),
    /* Kokiri sword  */ DMG_ENTRY(1, RR_DMG_NORMAL),
    /* Master sword  */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Giant's Knife */ DMG_ENTRY(4, RR_DMG_NORMAL),
    /* Fire arrow    */ DMG_ENTRY(4, RR_DMG_FIRE),
    /* Ice arrow     */ DMG_ENTRY(4, RR_DMG_ICE),
    /* Light arrow   */ DMG_ENTRY(15, RR_DMG_LIGHT_ARROW),
    /* Unk arrow 1   */ DMG_ENTRY(4, RR_DMG_WIND_ARROW),
    /* Unk arrow 2   */ DMG_ENTRY(15, RR_DMG_SHDW_ARROW),
    /* Unk arrow 3   */ DMG_ENTRY(15, RR_DMG_SPRT_ARROW),
    /* Fire magic    */ DMG_ENTRY(4, RR_DMG_FIRE),
    /* Ice magic     */ DMG_ENTRY(3, RR_DMG_ICE),
    /* Light magic   */ DMG_ENTRY(10, RR_DMG_LIGHT_MAGIC),
    /* Shield        */ DMG_ENTRY(0, RR_DMG_NONE),
    /* Mirror Ray    */ DMG_ENTRY(0, RR_DMG_NONE),
    /* Kokiri spin   */ DMG_ENTRY(1, RR_DMG_NORMAL),
    /* Giant spin    */ DMG_ENTRY(4, RR_DMG_NORMAL),
    /* Master spin   */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Kokiri jump   */ DMG_ENTRY(2, RR_DMG_NORMAL),
    /* Giant jump    */ DMG_ENTRY(8, RR_DMG_NORMAL),
    /* Master jump   */ DMG_ENTRY(4, RR_DMG_NORMAL),
    /* Unknown 1     */ DMG_ENTRY(10, RR_DMG_SPRT_ARROW),
    /* Unblockable   */ DMG_ENTRY(0, RR_DMG_NONE),
    /* Hammer jump   */ DMG_ENTRY(2, RR_DMG_HAMMER),
    /* Unknown 2     */ DMG_ENTRY(0, RR_DMG_NONE),
};

static CollisionCheckInfoInit sColChkInfoInit = { 6, 30, 55, 90 };

static InitChainEntry sInitChain[] = {
    ICHAIN_S8(naviEnemyId, 0x37, ICHAIN_CONTINUE),
    ICHAIN_U8(targetMode, 2, ICHAIN_CONTINUE),
    ICHAIN_F32(targetArrowOffset, 30, ICHAIN_STOP),
};

void EnRr_Init(Actor* thisx, PlayState* play) {
    EnRr* this = THIS;

    Actor_ProcessInitChain(&this->actor, sInitChain);
    Collider_InitCylinder(play, &this->cylinder);
    Collider_SetCylinderType1(play, &this->cylinder, &this->actor, &sCylinderInit1);
    Collider_InitJntSph(play, &this->bodySph);
    Collider_SetJntSph(play, &this->bodySph, &this->actor, &sEnRrJntSphInit, this->bodySphItems);
    this->bodySph.elements[0].dim.worldSphere.radius = sEnRrJntSphInit.elements[0].dim.modelSphere.radius;
    this->bodySph.elements[1].dim.worldSphere.radius = sEnRrJntSphInit.elements[1].dim.modelSphere.radius;
    this->bodySph.elements[2].dim.worldSphere.radius = sEnRrJntSphInit.elements[2].dim.modelSphere.radius;
    Collider_InitTris(play, &this->mouthTris);
    Collider_SetTris(play, &this->mouthTris, &this->actor, &sMouthTrisInit, this->mouthTrisItems);

    CollisionCheck_SetInfo(&this->actor.colChkInfo, &sDamageTable, &sColChkInfoInit);

    this->actor.scale.y = BASE_SCALE_Y;
    this->actor.colChkInfo.health = 6;
    if (EN_RR_GET_SIZE(this) == RR_SIZE_SMALL) {
        this->actor.scale.y = RR_SMALL_SCALE_Y;
        this->actor.colChkInfo.health = RR_SMALL_HEALTH;
    } else if (EN_RR_GET_SIZE(this) == RR_SIZE_GIANT) {
        this->actor.scale.y = RR_GIANT_SCALE_Y;
        this->actor.colChkInfo.health = 8;
    }

    this->maximumHealth = this->actor.colChkInfo.health;

    f32 scaleRatio = this->actor.scale.y / 0.013f;
    this->actor.scale.x = this->actor.scale.z = this->actor.scale.y * SCALE_XZ_MULT;
    this->cylinder.dim.radius *= scaleRatio;
    this->cylinder.dim.height *= scaleRatio;
    this->cylinder.dim.yShift *= scaleRatio;
    this->bodySph.elements[0].dim.worldSphere.radius *= scaleRatio;
    this->bodySph.elements[1].dim.worldSphere.radius *= scaleRatio;
    this->bodySph.elements[2].dim.worldSphere.radius *= scaleRatio;

    // Roaming: heavier with size. Stationary: immovable (this was `mass *= MASS_IMMOVABLE`, which overflowed the u8
    // to an ordinary, pushable mass).
    if (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) {
        this->actor.colChkInfo.mass = (u8)CLAMP_MAX(this->actor.colChkInfo.mass * scaleRatio, MASS_HEAVY - 1);
    } else {
        this->actor.colChkInfo.mass = MASS_IMMOVABLE;
    }
    this->actor.gravity = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR) ? -0.4f : 0.2f;
    this->massRef = this->actor.colChkInfo.mass;
    this->bodyRadiusRef = this->cylinder.dim.radius;
    this->heightRef = this->cylinder.dim.height;
    this->mouthRadiusRef = RR_MOUTH_RADIUS * scaleRatio;
    this->mouthRadius = this->mouthRadiusRef;

    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) {
        this->actor.shape.rot.z = this->actor.world.rot.z = 0x8000;
        this->cylinder.dim.yShift = -this->cylinder.dim.height;
        ActorShape_Init(&this->actor.shape, 0.0f, ActorShadow_DrawCircle, this->cylinder.dim.radius);
    }

    if (EN_RR_GET_SIZE(this) == RR_SIZE_SMALL) {
        this->pitchScale = 0;
    } else if (EN_RR_GET_SIZE(this) == RR_SIZE_GIANT) {
        this->pitchScale = RR_GIANT_PITCH;
    } else {
        this->pitchScale = -1;
    }

    Actor_SetFocus(&this->actor, this->actor.scale.y * 2000.0f);

    this->bodySegCount = ARRAY_COUNT(this->bodySegs) - 1;
    this->phaseCycleCount = 0;
    this->msgEaten = -1;
    this->actionFunc = EnRr_Approach;

    EnRr_InitBodySegments(this, play);

    // Drain types (Rupee-, Life- and Magic-Like): the Rupee-Like's own body, behaviour and draw (z_en_rr_rupee.c),
    // with their own lure and drain target. It replaces update, draw and destroy.
    if (EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN) {
        EnRrRupee_Init(this, play);
    }
}

void EnRr_Destroy(Actor* thisx, PlayState* play) {
    EnRr* this = THIS;
    Player* player = GET_PLAYER(play);

    Collider_DestroyCylinder(play, &this->cylinder);
    Collider_DestroyJntSph(play, &this->bodySph);
    Collider_DestroyTris(play, &this->mouthTris);
    if (this->rutoDraw != NULL && this->actor.child != NULL && this->actor.child->id == ACTOR_EN_RU1) {
        EnRr_RestoreRuto(this, (EnRu1*)this->actor.child);
    }
    // Never leave the player without a shadow. On a scene unload or reset the player is destroyed first, so
    // GET_PLAYER is NULL here (that crashed).
    if (player != NULL) {
        EnRr_RestorePlayerShadow(this, player);
    }
}

void EnRr_SetDefaultMotionParams(EnRr* this, f32 rate) {
    this->reachUp = false;
    this->transitionRate = rate;
    this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
    this->segPhaseVelRate = this->segPhaseVelTarget / this->transitionRate;
    this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT;
    this->wobbleSizeRate = this->wobbleSizeTarget / this->transitionRate;
    this->pulseSizeTarget = PULSE_SIZE_DEFAULT * (EN_RR_IS_SMALL(this) ? RR_SMALL_BOUNCE : 1.0f);
    this->pulseSizeRate = this->pulseSizeTarget / this->transitionRate;
    this->segWobbleXTarget = WOBBLE_DIFF_X_DEFAULT;
    this->segWobbleXRate = this->segWobbleXTarget / this->transitionRate;
    this->segWobbleZTarget = WOBBLE_DIFF_Z_DEFAULT;
    this->segWobbleZRate = this->segWobbleZTarget / this->transitionRate;
    this->segScaleModYTarget = SCALE_MOD_Y_DEFAULT;
}

// Subdivision: the body keeps a 4-segment reference rest profile (RR_REF_SEG_LEN x BASE_SEG_HEIGHT: 1000, 1000,
// 1000, 1500, i.e. 0, 1000, 2000, 3000, 4500). Raising EN_RR_BODY_SEG_COUNT splits that profile into more,
// shorter segments for finer control instead of making the body taller.
static f32 EnRr_RefProfile(f32 u) {
    static const f32 sSegLen[RR_REF_SEGS] = RR_REF_SEG_LEN;
    f32 sum = 0.0f;
    s32 k;

    u = CLAMP(u, 0.0f, (f32)RR_REF_SEGS);
    for (k = 0; k < RR_REF_SEGS; k++) {
        if (u <= k + 1) {
            return BASE_SEG_HEIGHT * (sum + sSegLen[k] * (u - k));
        }
        sum += sSegLen[k];
    }
    return BASE_SEG_HEIGHT * sum;
}

// Rest height of body segment i (1..bodySegCount).
static f32 EnRr_SegRestHeight(EnRr* this, s32 i) {
    f32 step = (f32)RR_REF_SEGS / this->bodySegCount;

    return EnRr_RefProfile(i * step) - EnRr_RefProfile((i - 1) * step);
}

// Nearest body segment to reference segment k (0..4) of the original 4-segment body.
static s32 EnRr_RefSeg(EnRr* this, s32 k) {
    return CLAMP((k * this->bodySegCount + RR_REF_SEGS / 2) / RR_REF_SEGS, 0, this->bodySegCount);
}

// Resting body length in local units (4500, whatever the segment count).
static f32 EnRr_BodyRestLength(EnRr* this) {
    return EnRr_RefProfile(RR_REF_SEGS);
}

// Two-part bend: `lean` spread toward the base by (1 - t)^leanPow, `hook` gathered toward the mouth by t^hookPow
// (t = 0 at the base, 1 at the mouth, by length). Uses the height targets just set, so call it right after a
// pose. Fills rots[] (per segment) and lens[] (segment lengths, local units).
static void EnRr_BendProfile(EnRr* this, s32 lean, f32 leanPow, s32 hook, f32 hookPow, f32* rots, f32* lens) {
    s16 n = this->bodySegCount;
    f32 wl[EN_RR_BODY_SEG_COUNT];
    f32 wh[EN_RR_BODY_SEG_COUNT];
    f32 sum = 0.0f;
    f32 sumL = 0.0f;
    f32 sumH = 0.0f;
    f32 run = 0.0f;

    for (s16 i = 1; i <= n; i++) {
        lens[i - 1] = CLAMP_MIN(EnRr_SegRestHeight(this, i) + this->bodySegs[i].heightTarget, 1.0f);
        sum += lens[i - 1];
    }
    for (s16 i = 1; i <= n; i++) {
        f32 mid = (run + lens[i - 1] * 0.5f) / sum;

        run += lens[i - 1];
        wl[i - 1] = lens[i - 1] * powf(1.0f - mid, leanPow);
        wh[i - 1] = lens[i - 1] * powf(mid, hookPow);
        sumL += wl[i - 1];
        sumH += wh[i - 1];
    }
    for (s16 i = 0; i < n; i++) {
        rots[i] = lean * wl[i] / CLAMP_MIN(sumL, 0.0001f) + hook * wh[i] / CLAMP_MIN(sumH, 0.0001f);
    }
}

// Where those rotations put the mouth, local units from the base: forward and up. Each segment runs along the
// angle before it plus half its own bend (the draw's spline rounds the joints about that much).
static void EnRr_BendTip(EnRr* this, const f32* rots, const f32* lens, f32* fwd, f32* up) {
    f32 cum = 0.0f;

    *fwd = *up = 0.0f;
    for (s16 i = 0; i < this->bodySegCount; i++) {
        f32 a = (cum + rots[i] * 0.5f) * ((f32)M_PI / 32768.0f);

        *fwd += lens[i] * sinf(a);
        *up += lens[i] * cosf(a);
        cum += rots[i];
    }
}

static void EnRr_ApplyRots(EnRr* this, const f32* rots, s16 frames) {
    s32 maxDiff = 0;

    this->animOwnsRot = true;
    for (s16 i = 1; i <= this->bodySegCount; i++) {
        EnRrStruct* seg = &this->bodySegs[i];
        s16 rot = (s16)CLAMP(rots[i - 1], -0x7FFF, 0x7FFF);

        seg->rotBaseX = seg->rotTargetX = rot;
        maxDiff = MAX(maxDiff, ABS(rot - seg->rot.x));
    }
    this->rotXRate = CLAMP((maxDiff * 2) / MAX(frames, 1), 64, 0x2000);
}

static void EnRr_ApplyProfile(EnRr* this, s16 frames, s32 lean, f32 leanPow, s32 hook, f32 hookPow) {
    f32 rots[EN_RR_BODY_SEG_COUNT];
    f32 lens[EN_RR_BODY_SEG_COUNT];

    EnRr_BendProfile(this, lean, leanPow, hook, hookPow, rots, lens);
    EnRr_ApplyRots(this, rots, frames);
}

// The lunge's target, local units from the base: forward along the facing and up (flipped on the ceiling).
static void EnRr_LungeTarget(EnRr* this, PlayState* play, f32* fwd, f32* up) {
    Player* player = GET_PLAYER(play);
    f32 sign = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? -1.0f : 1.0f;
    f32 scale = CLAMP_MIN(this->actor.scale.y, 0.0001f);
    f32 aimY = player->actor.world.pos.y +
               player->ageProperties->unk_30 *
                   ((EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? RR_LUNGE_AIM_HEIGHT : RR_LUNGE_AIM_HEIGHT_FLOOR);

    *fwd = CLAMP_MIN(this->actor.xzDistToPlayer - player->cylinder.dim.radius * 0.5f, 1.0f) / scale;
    *up = (aimY - this->actor.world.pos.y) * sign / scale;
}

// Cast ? : with the stem leaning back by `lean`, the curl that points the mouth at the player. Solved from the
// mouth's own position, a few passes since the curl moves the mouth.
static s32 EnRr_SolveCastHook(EnRr* this, PlayState* play, s32 lean) {
    f32 rots[EN_RR_BODY_SEG_COUNT];
    f32 lens[EN_RR_BODY_SEG_COUNT];
    f32 tgtF;
    f32 tgtU;
    f32 tipF = 0.0f;
    f32 tipU = EnRr_BodyRestLength(this);
    s32 hook = 0x4000;

    EnRr_LungeTarget(this, play, &tgtF, &tgtU);
    for (s32 k = 0; k < 3; k++) {
        s32 point = (s32)(atan2f(tgtF - tipF, tgtU - tipU) * (32768.0f / (f32)M_PI));

        point = CLAMP(point, RR_CAST_HOOK_MIN, RR_CAST_HOOK_MAX);
        hook = point - lean;
        EnRr_BendProfile(this, lean, RR_CAST_LEAN_POW, hook, RR_CAST_HOOK_POW, rots, lens);
        EnRr_BendTip(this, rots, lens, &tipF, &tipU);
    }
    return hook;
}

// Strike: the base-weighted lean that lines the mouth up with the target (the hook rides along as a share of it).
static void EnRr_ReachShape(EnRr* this, f32 topLength, s16 frames);
static void EnRr_StrikeStart(EnRr* this, s16 frames);
static void EnRr_TweenSmoothStart(EnRr* this, s16 frames);
static void EnRr_UpdateMouthRatio(EnRr* this);
static f32 EnRr_RateTo(f32 current, f32 target, s16 frames);
static void EnRr_StrikeStop(EnRr* this);
static s16 EnRr_StrikeArriveFrames(EnRr* this, s16 frames);

// Where the strike puts the mouth (local units from the base: forward, up) with every body segment bent by the same
// `theta` and `length` extra spread up the body graduated (segment i gets length x i / (1 + 2 + ... + n)).
// The mouth segment isn't bent: it carries on in line with the neck (EnRr_ApplyLungeBend).
static void EnRr_LungeTip(EnRr* this, f32 theta, f32 length, f32* fwd, f32* up) {
    s16 n = this->bodySegCount;
    f32 segSum = n * (n + 1) * 0.5f;
    f32 cum = 0.0f;

    *fwd = *up = 0.0f;
    for (s16 i = 1; i <= n; i++) {
        f32 segTheta = (i == n && n > 1) ? 0.0f : theta;
        f32 len = CLAMP_MIN(EnRr_SegRestHeight(this, i) + length * i / segSum, 1.0f);
        f32 a = (cum + segTheta * 0.5f) * ((f32)M_PI / 32768.0f);

        *fwd += len * sinf(a);
        *up += len * cosf(a);
        cum += segTheta;
    }
}

// Bent segments in the lunge: all but the mouth.
static s16 EnRr_LungeBentSegs(EnRr* this) {
    return (this->bodySegCount > 1) ? this->bodySegCount - 1 : 1;
}

// Strike: the per-segment angle (direction) and graduated extra length (distance) that put the mouth on the
// target. Each pass corrects the angle, then takes a Newton step on the length.
static void EnRr_SolveLunge(EnRr* this, PlayState* play, f32 maxLength, f32* outTheta, f32* outLength) {
    s16 n = this->bodySegCount;
    f32 tgtF;
    f32 tgtU;
    f32 wantAng;
    f32 wantDist;
    f32 theta;
    f32 length;

    EnRr_LungeTarget(this, play, &tgtF, &tgtU);
    wantAng = atan2f(tgtF, tgtU) * (32768.0f / (f32)M_PI);
    wantDist = sqrtf(SQ(tgtF) + SQ(tgtU)) * RR_LUNGE_OVERREACH;
    theta = 2.0f * wantAng / n;
    length = CLAMP(wantDist - EnRr_BodyRestLength(this), 0.0f, maxLength);
    for (s32 k = 0; k < 16; k++) { // a 2D chain of a few segments; 16 passes settle to within a unit or two
        f32 tipF;
        f32 tipU;
        f32 dist;
        f32 dist2;

        EnRr_LungeTip(this, theta, length, &tipF, &tipU);
        theta += 2.0f * (wantAng - atan2f(tipF, tipU) * (32768.0f / (f32)M_PI)) / n;
        theta = CLAMP(theta, 0.0f, RR_LUNGE_SEG_ANGLE_MAX * RR_REF_SEGS / n);

        EnRr_LungeTip(this, theta, length, &tipF, &tipU);
        dist = sqrtf(SQ(tipF) + SQ(tipU));
        EnRr_LungeTip(this, theta, length + 100.0f, &tipF, &tipU);
        dist2 = sqrtf(SQ(tipF) + SQ(tipU));
        if (dist2 > dist + 0.01f) {
            length += (wantDist - dist) / ((dist2 - dist) / 100.0f);
        }
        length = CLAMP(length, 0.0f, maxLength);
    }

    // Can't reach: bend more, until the mouth (its tangent, n x theta) points at the target from where it is.
    for (s32 k = 0; k < 6; k++) {
        f32 tipF;
        f32 tipU;
        f32 point;

        EnRr_LungeTip(this, theta, length, &tipF, &tipU);
        if (sqrtf(SQ(tgtF - tipF) + SQ(tgtU - tipU)) < wantDist * 0.05f) {
            break;
        }
        point = atan2f(tgtF - tipF, tgtU - tipU) * (32768.0f / (f32)M_PI);
        if (point * RR_LUNGE_FAR_AIM <= theta * EnRr_LungeBentSegs(this)) {
            break;
        }
        theta += (point * RR_LUNGE_FAR_AIM - theta * EnRr_LungeBentSegs(this)) / EnRr_LungeBentSegs(this) * 0.5f;
        theta = CLAMP(theta, 0.0f, RR_LUNGE_SEG_ANGLE_MAX * RR_REF_SEGS / n);
    }
    *outTheta = theta;
    *outLength = length;
}

// Reach detection, from the strike's own geometry (EnRr_SolveLunge / EnRr_LungeTip / EnRr_LungeTarget, which already
// flip for the ceiling): solve the strike's bend for where the player is now, then stretch it all the way. It can reach
// if that full-stretch mouth gets RR_REACH_DETECT_SHARE of the way past the target along the line to it (so it starts
// with some room, since he can back off during the wind-up), within the mouth's width plus his radius to the side.
// Outputs the target's distance as a share of the full-stretch reach, for the detection cone.
#define RR_REACH_DETECT_SHARE 1.05f     // floor: readies up once the target is within this share of the full-stretch reach
                                        // (over 1: a little early, for a player walking in during the wind-up)
#define RR_REACH_DETECT_SHARE_CEIL 0.95f // ceiling (hanging down, it can't follow him as well)
static bool EnRr_LungeCanReach(EnRr* this, PlayState* play, f32* outRatio) {
    Player* player = GET_PLAYER(play);
    f32 maxLength = (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) ? RR_LUNGE_LENGTH_ROAM : RR_LUNGE_LENGTH_STAT;
    f32 share = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? RR_REACH_DETECT_SHARE_CEIL : RR_REACH_DETECT_SHARE;
    f32 scale = CLAMP_MIN(this->actor.scale.y, 0.0001f);
    f32 theta;
    f32 length;
    f32 tgtF;
    f32 tgtU;
    f32 tipF;
    f32 tipU;
    f32 tgtDist;
    f32 along;
    f32 side;

    EnRr_SolveLunge(this, play, maxLength, &theta, &length);
    EnRr_LungeTarget(this, play, &tgtF, &tgtU);
    EnRr_LungeTip(this, theta, maxLength, &tipF, &tipU);
    tgtDist = CLAMP_MIN(sqrtf(SQ(tgtF) + SQ(tgtU)), 1.0f);
    along = (tipF * tgtF + tipU * tgtU) / tgtDist;
    side = fabsf(tipF * tgtU - tipU * tgtF) / tgtDist;
    *outRatio = (along > 1.0f) ? tgtDist / along : 1.0f;
    return (tgtDist <= along * share) && (side <= (this->mouthRadiusRef + player->cylinder.dim.radius) / scale);
}

// The lunge's bend: every body segment by theta, the mouth by none, so the mouth faces the way the neck does.
static void EnRr_ApplyLungeBend(EnRr* this, f32 theta, s16 frames) {
    f32 rots[EN_RR_BODY_SEG_COUNT];

    for (s16 i = 0; i < this->bodySegCount; i++) {
        rots[i] = theta;
    }
    if (this->bodySegCount > 1) {
        rots[this->bodySegCount - 1] = 0.0f;
    }
    EnRr_ApplyRots(this, rots, frames);
}

void EnRr_SetSpeed(EnRr* this, f32 speed) {
    this->actor.speedXZ = speed * RR_TEMPO(this); // steps come quicker at a faster tempo, so it covers more ground
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_WALK, this->pitchScale);
}

// ==========================================
// REACH (Phase 4b)
// ==========================================
// Reel back -> cast into a ready pose -> wait -> prep reel (reverse wave) -> lunge -> retract -> recover.
// Only the lunge can grab. If the player gets right up to the mouth before that, it lunges early.
// A player falling from above gets the CATCH variant: point straight up, mouth wide, lunge when close.

static void EnRr_ReachPose(EnRr* this, s16 frames, f32 height, bool stack, s16 rotX, f32 bodyScale, f32 mouthScale,
                           bool noRamp, u16 sfx) {
    EnRrAnimKey key = { 0 };

    key.frames = frames;
    key.fields = RR_ANIM_HEIGHT | RR_ANIM_ROT | RR_ANIM_BODY_SCALE | RR_ANIM_MOUTH_SCALE |
                 (stack ? RR_ANIM_HEIGHT_STACK : 0) | (noRamp ? RR_ANIM_NO_RAMP : 0);
    f32 n = (f32)this->bodySegCount;
    f32 segSum = n * (n + 1.0f) * 0.5f;

    // Values are authored for 4 segments; spread them over the real count so the total stays the same.
    key.height = stack ? height * (RR_REF_SEG_SUM / segSum) : height * (RR_REF_SEGS / n);
    key.rotX = (s16)(rotX * (RR_REF_SEGS / n));
    key.bodyScale = bodyScale;
    key.bodyTaper = 0.0375f * (RR_REF_SEGS / n);
    key.mouthScale = mouthScale;
    key.sfx = sfx;
    EnRr_SegAnimApply(this, &key);
}

// Spreads a total bend over the segments using the height targets just set. Call right after a pose.
// hookShare = 0: in proportion to each segment's length, an even arc whatever the segment count or stretch.
// Otherwise hookShare of the bend is weighted toward the mouth by (position along the body)^hookPow and the rest
// stays even. The ready pose uses a high power (a hook at the top); the lunge a low one (the upper body bends).
static void EnRr_ApplyBend(EnRr* this, s32 totalBend, s16 frames, f32 hookShare, f32 hookPow) {
    s16 n = this->bodySegCount;
    f32 lens[EN_RR_BODY_SEG_COUNT];
    f32 hook[EN_RR_BODY_SEG_COUNT];
    f32 sum = 0.0f;
    f32 hookSum = 0.0f;
    f32 run = 0.0f;
    s32 maxDiff = 0;

    for (s16 i = 1; i <= n; i++) {
        f32 base = EnRr_SegRestHeight(this, i);

        lens[i - 1] = CLAMP_MIN(base + this->bodySegs[i].heightTarget, 1.0f);
        sum += lens[i - 1];
    }
    for (s16 i = 1; i <= n; i++) {
        f32 mid = (run + lens[i - 1] * 0.5f) / sum; // 0 at the base, 1 at the mouth

        run += lens[i - 1];
        hook[i - 1] = lens[i - 1] * powf(mid, hookPow);
        hookSum += hook[i - 1];
    }
    hookSum = CLAMP_MIN(hookSum, 0.0001f);
    this->animOwnsRot = true;
    for (s16 i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];
        f32 w = (1.0f - hookShare) * (lens[i - 1] / sum) + hookShare * (hook[i - 1] / hookSum);
        s16 rot = (s16)(totalBend * w);

        seg->rotBaseX = seg->rotTargetX = rot;
        maxDiff = MAX(maxDiff, ABS(rot - seg->rot.x));
    }
    this->rotXRate = CLAMP((maxDiff * 2) / MAX(frames, 1), 64, 0x2000);
}

void EnRr_SetupReach(EnRr* this, PlayState* play) {
    this->reachState = RR_REACH_REEL;
    this->actionTimer = RR_TF(RR_REACH_REEL_FRAMES);
    this->phaseCycleCount = 0;
    this->actor.speedXZ = 0.0f;
    this->wobbleSizeTarget = 600.0f;
    this->wobbleSizeRate = 200.0f;
    this->segPhaseVelTarget = 3600;
    this->segPhaseVelRate = 150;

    // Reel (remake): it draws itself up taller and tips back a little, mouth pinched.
    EnRr_ReachPose(this, RR_TF(RR_REACH_REEL_FRAMES), RR_CAST_HEIGHT, true, -0x300, 0.95f, 0.7f, false, NA_SE_EN_LIKE_EAT);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EV_BUYODOOR_OPEN, this->pitchScale);
    this->actionFunc = EnRr_Reach;
}

static void EnRr_SetupReachCatch(EnRr* this, PlayState* play) {
    this->catchMode = true;
    this->reachState = RR_REACH_CATCH;
    this->actionTimer = RR_REACH_CATCH_GIVEUP;
    this->phaseCycleCount = 0;
    this->actor.speedXZ = 0.0f;
    this->wobbleSizeTarget = 300.0f;
    this->wobbleSizeRate = 200.0f;

    // Point straight up with the mouth wide open.
    EnRr_ReachPose(this, 8, -60.0f, false, 0, 0.9f, 1.7f, false, NA_SE_EN_LIKE_UNARI);
    this->actionFunc = EnRr_Reach;
}

void EnRr_SetupUnderwaterVacuum(EnRr* this, PlayState* play) {
    EnRrStruct* bodySegment;
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];
    s16 i;
    EnRr_SegAnimStop(this, true); // hand the bend back from any reach pose
    this->catchMode = false;

    this->vacuumCooldown = true;
    this->segMoveRate = 0.0f;
    this->transitionRate = 5.0f;
    this->segPhaseVelTarget = 5461;
    this->segPhaseVelRate = (this->segPhaseVelTarget - this->segPhaseVel) / this->transitionRate;
    this->wobbleSizeTarget = 256.0f;
    this->wobbleSizeRate = (this->wobbleSize - this->wobbleSizeTarget) / this->transitionRate;
    this->pulseSizeTarget = 0.175f;
    this->pulseSizeRate = (this->pulseSizeTarget - this->pulseSize) / this->transitionRate;
    this->segScaleModYTarget = 0.1f;
    for (i = 1; i <= this->bodySegCount; i++) {
        bodySegment = &this->bodySegs[i];
        bodySegment->scaleTarget = 0.75f;
        bodySegment->rotTargetX = 0;
        bodySegment->rotTargetZ = 0;
    }

    mouthSegment->scaleTarget = 1.5f;
    this->scaleRate2 = fabsf(mouthSegment->scaleTarget - mouthSegment->scale) / this->transitionRate;
    this->phaseCycleCount = 24;
    this->actionFunc = EnRr_UnderwaterVacuum;
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_UNARI, this->pitchScale);
}

void EnRr_SetupNeutral(EnRr* this, PlayState* play) {
    EnRrStruct* bodySegment;
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];
    s16 i;
    EnRr_SegAnimStop(this, true); // hand the bend back from any reach pose
    this->catchMode = false;

    this->reachState = 0;
    this->segMoveRate = 0.0f;
    this->transitionRate = !this->reachUp ? 12.0f : 24.0f;
    EnRr_SetDefaultMotionParams(this, this->transitionRate);
    this->phaseCycleCount = this->retreat || this->vacuumCooldown ? 14 : RR_THROW_REACH_CYCLES; // (was 6)
    this->vacuumCooldown = false;
    this->rotXRate = !this->reachUp ? this->reachAngle / this->transitionRate : 384.0f;
    this->rotZRate = 1024;
    this->heightRate = mouthSegment->height / this->transitionRate;
    this->scaleRate1 = this->bodySegs[1].scaleTarget / this->transitionRate;
    this->scaleRate2 = mouthSegment->scaleTarget / this->transitionRate;

    for (i = 1; i <= this->bodySegCount; i++) {
        bodySegment = &this->bodySegs[i];
        bodySegment->heightTarget = 0.0f;
        bodySegment->rotTargetX = bodySegment->rotTargetZ = 0;
        bodySegment->scaleTarget = 1.0f - (f32)i * (0.15f / this->bodySegCount); // mouth ends at 0.85
    }

    this->actionFunc = EnRr_Approach;
    if (this->retreat) {
        EnRr_SetupSwallowItem(this);
    }
}

void EnRr_SetGrabParams(EnRr* this, Player* player, PlayState* play) {
    EnRrStruct* bodySegment;
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];
    s16 i;

    // Puts player item/weapon away to prevent clipping issues.
    player->heldItemId = ITEM_NONE;
    player->heldItemAction = PLAYER_IA_NONE;
    Player_SetEquipmentData(play, player);
    player->swallowed = true;

    this->grabState = RR_GRAB_REEL;
    this->phaseCycleCount = 8;
    this->soundEatCounter = 0;
    this->struggleCounter = 0;
    this->stolenLife = 0;
    this->stealTrigger = false;
    this->throwStrength = 0;
    this->damageRelease = 0;
    this->slimeCounter = 0;
    this->actor.flags &= ~ACTOR_FLAG_ATTENTION_ENABLED;
    this->cylinder.base.ocFlags1 &= ~OC1_TYPE_PLAYER;
    this->bodySph.base.ocFlags1 &= ~OC1_TYPE_PLAYER;
    this->ocPlayerTimer = 10;
    this->reachState = 0;
    this->actor.colChkInfo.mass = MASS_IMMOVABLE; // Immovable while holding player.
    player->cylinder.base.ocFlags1 &= ~OC1_ON;    // Prevents other actors from shoving player out.
    this->segMoveRate = this->actor.speedXZ = 0.0;
    this->wobbleSize = this->reachUp ? 0.0f : this->wobbleSize;
    this->segWobblePhaseDiffX = 4.0f;
    this->segWobbleXTarget = 4.0f;
    this->segWobblePhaseDiffZ = 3.0f;
    this->segWobbleZTarget = 3.0f;
    this->segScaleModYTarget =
        EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN || (EN_RR_GET_SIZE(this) == RR_SIZE_SMALL && LINK_IS_ADULT)
            ? SCALE_MOD_Y_DEFAULT
            : 0.05f;

    for (i = 1; i <= this->bodySegCount; i++) {
        bodySegment = &this->bodySegs[i];
        bodySegment->heightTarget = 0.0f;
        bodySegment->rotTargetX = this->bodySegs[i].rotTargetZ = 0;
        bodySegment->scaleTarget = 1.0f;
    }

    mouthSegment->scaleTarget = 0.85f;

    if (EN_RR_GET_BASE_TYPE(this) == RR_BASE_STEAL) {
        this->pulseSizeRate = PULSE_SIZE_DEFAULT / 5.0f;
    }

    bodySegment = &this->bodySegs[1];
    this->transitionRate = !this->reachUp ? 15.0f : CLAMP_MIN(mouthSegment->height / 100.0f, 5.0f);
    this->rotXRate = !this->reachUp ? CLAMP_MIN(this->reachAngle / this->transitionRate, 256.0f) : 384.0f;
    this->heightRate = mouthSegment->height / this->transitionRate;
    this->scaleRate1 = (bodySegment->scaleTarget - bodySegment->scale) / (this->transitionRate * 1.75f);
    this->scaleRate2 = mouthSegment->scaleTarget / this->transitionRate;
}

// The player's shadow is drawn by Actor_Draw, not Player_Draw, so DISABLE_DRAW leaves it on the ground.
// Take it away while they are inside and give it back on release (as the vanilla cutscenes do).
void EnRr_HidePlayerShadow(EnRr* this, Player* player) {
    if (player->actor.shape.shadowDraw != NULL) {
        this->playerShadowDraw = player->actor.shape.shadowDraw;
        player->actor.shape.shadowDraw = NULL;
    }
}

void EnRr_RestorePlayerShadow(EnRr* this, Player* player) {
    if (this->playerShadowDraw != NULL && player->actor.shape.shadowDraw == NULL) {
        player->actor.shape.shadowDraw = this->playerShadowDraw;
    }
    this->playerShadowDraw = NULL;
}

// The catch's clamp and recoil: the body starts pulling back in with the player at the mouth.
// The swallow bulge right behind the lips as they clamp down on whoever was caught.
static void EnRr_CatchBulge(EnRr* this) {
    EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];
    s32 idx = EnRr_ReactBulge(this, RR_CATCH_BULGE_FROM, RR_CATCH_BULGE_TO, RR_CATCH_BULGE_WIDTH, RR_CATCH_BULGE_AMP,
                              RR_CATCH_BULGE_FRAMES);

    this->reactions[idx].attack = RR_CATCH_BULGE_ATTACK;
    this->reactions[idx].flags |= RR_REACT_F_FADE_LONG | RR_REACT_F_UNDER_LIPS;
    // The lips snap shut quicker than the rest of the recoil (the pose just set the mouth's target).
    this->scaleRate2 = MAX(EnRr_RateTo(mouth->scale, mouth->scaleTarget, RR_TF(RR_CATCH_CLOSE_FRAMES)), 0.001f);
    EnRr_SpawnDribble(this, RR_CATCH_DRIBBLE, RR_FX_DRIBBLE_SIZE, RR_CATCH_DRIBBLE_HANG);
}

// The held player's yaw: toward the Like-Like's front, or straight away from it (storedPlayerIsFacing, set at the grab).
static s16 EnRr_GrabFacingYaw(EnRr* this) {
    return this->storedPlayerIsFacing ? BINANG_ROT180(this->actor.shape.rot.y) : this->actor.shape.rot.y;
}

static void EnRr_GrabCatchRecoil(EnRr* this) {
    EnRr_ReachPose(this, RR_TF(RR_GRAB_RECOIL_FRAMES), 0.0f, false, 0, 1.0f, RR_CATCH_MOUTH, true, 0);
    EnRr_TweenSmoothStart(this, RR_TF(RR_GRAB_RECOIL_FRAMES)); // from the pose it caught them in
    EnRr_ReactStart(this, RR_REACT_JOLT, 12, 4, 0x500, 0x8000, RR_REACT_F_MOUTH_ONLY);
    EnRr_CatchBulge(this);
}

void EnRr_SetupGrabPlayer(EnRr* this, Player* player, PlayState* play) {
    // Facing, chosen once here: toward the Like-Like if he was facing it at all, else straight away from it. It holds
    // for the whole grab (and decides which way he tips in head-first) and the throw (EnRr_GrabFacingYaw).
    this->storedPlayerIsFacing = Player_IsFacingActor(&this->actor, 0x4000, play);
    player->actor.shape.rot.y = player->actor.world.rot.y = EnRr_GrabFacingYaw(this);
    this->grabHeldItem = player->heldItemId; // read before SetGrabParams puts it away

    // It bites through a Giant's Knife (not the Biggoron's Sword), quietly; the player is told on release.
    if (gSaveContext.equips.buttonItems[0] == ITEM_SWORD_BGS && !gSaveContext.bgsFlag &&
        gSaveContext.swordHealth > 0.0f) {
        gSaveContext.swordHealth = 0.0f;
        func_800849EC(play); // same as the knife breaking in Player: it becomes the broken knife
        this->knifeBroke = true;
    }
    // Caught by the strike: the lunge carries on to full stretch with the player in its mouth, then the catch
    // proper (clamp, recoil, reel) starts from there (RR_GRAB_FOLLOW in EnRr_GrabSequence).
    bool follow = this->actionFunc == EnRr_Reach && this->reachState == RR_REACH_LUNGE && !this->catchMode;
    s16 followFrames = this->actionTimer - (RR_REACH_LUNGE_HOLD - RR_TF(RR_LUNGE_GRAB_EXTRA));

    this->actionFunc = EnRr_GrabPlayer; // from here on, timers are at the grab's tempo (RR_TEMPO)
    EnRr_SetGrabParams(this, player, play);
    this->swallowOffset = 1.0f;
    this->catchMode = false;

    if (follow && followFrames > 0) {
        EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];

        this->grabState = RR_GRAB_FOLLOW;
        this->actionTimer = followFrames;
        mouth->scaleTarget = RR_LUNGE_BITE_MOUTH; // bites down on them as it goes
        this->scaleRate2 = MAX(EnRr_RateTo(mouth->scale, mouth->scaleTarget, RR_TF(RR_LUNGE_BITE_FRAMES)), 0.001f);
    } else {
        EnRr_StrikeStop(this);
        EnRr_SegAnimStop(this, true); // hand the bend back from any reach pose
        this->grabState = RR_GRAB_REEL;
        this->actionTimer = RR_TF(RR_GRAB_REEL_MAX_FRAMES);
    }
    this->grabStartHeight = CLAMP_MIN(this->bodySegs[this->bodySegCount].height, 1.0f);
    this->chewsLeft = 0;
    this->stealMode = false;
    this->grabRuto = false;
    // The player stays visible, head-first in the mouth with the legs sticking out, until they've slid in for a few
    // frames (EnRr_GrabHeadFirst); a throat bulge shows them going down. No shadow: they're off the ground.
    this->hidePlayer = false;
    this->grabSlideFrames = 0;
    EnRr_HidePlayerShadow(this, player);
    this->struggleIdle = 0;
    this->stomachBulgeTarget = RR_GRAB_THROAT_BULGE;
    this->stomachBulgePos = RR_GRAB_THROAT_POS;
    this->wobbleSizeTarget = 400.0f;

    // Catch: the mouth clamps down and recoils, and the body starts retracting right away (after the
    // follow-through, if it was caught mid-strike: see EnRr_GrabCatchRecoil).
    if (this->grabState == RR_GRAB_REEL) {
        EnRr_GrabCatchRecoil(this);
    }
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_FALL_CATCH, this->pitchScale);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_OCTAROCK_BUBLE, this->pitchScale);
    Player_PlaySfx(&player->actor, NA_SE_PL_BODY_HIT); // the thump of hitting a wall
    EnRr_SpawnSpitUp(this, RR_FX_CATCH_COUNT, 3.5f, 1.2f, RR_FX_SPIT_SIZE);
    EnRr_SpawnDribble(this, 3, RR_FX_DRIBBLE_SIZE, 10);
}

void EnRr_SetupGrabRuto(EnRr* this, EnRu1* ruto, PlayState* play) {
    // Same catch as the player (EnRr_SetupGrabPlayer), and she always gets the steal-length chew.
    this->actionFunc = (ActorFunc)EnRr_GrabRuto; // first, so the timers are at the grab's tempo (RR_TEMPO)
    EnRr_SegAnimStop(this, true); // hand the bend back from any reach pose
    this->catchMode = false;
    this->grabRuto = true;

    this->grabState = RR_GRAB_REEL;
    this->actionTimer = RR_TF(RR_GRAB_REEL_MAX_FRAMES);
    this->grabStartHeight = CLAMP_MIN(this->bodySegs[this->bodySegCount].height, 1.0f);
    this->phaseCycleCount = 8;
    this->chewsLeft = 0;
    this->stealMode = false;
    this->stealTrigger = false;
    this->soundEatCounter = 0;
    this->throwStrength = 0;
    this->damageRelease = 0;
    this->slimeCounter = 0;
    this->swallowOffset = 1.0f;

    // Stop the Like-Like from moving
    this->segMoveRate = this->actor.speedXZ = 0.0;
    this->actor.colChkInfo.mass = MASS_IMMOVABLE;
    this->wobbleSizeTarget = 400.0f;

    // She vanishes into the mouth on contact (restored when she's thrown); a throat bulge shows her going down.
    if (ruto->actor.draw != NULL) {
        this->rutoDraw = ruto->actor.draw;
        ruto->actor.draw = NULL;
    }
    this->stomachBulgeTarget = RR_GRAB_THROAT_BULGE;
    this->stomachBulgePos = RR_GRAB_THROAT_POS;

    EnRr_ReachPose(this, 10, 0.0f, false, 0, 1.0f, RR_CATCH_MOUTH, true, 0);
    EnRr_ReactStart(this, RR_REACT_JOLT, 8, 2, 0x900, 0x8000, RR_REACT_F_MOUTH_ONLY);
    EnRr_CatchBulge(this);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_FALL_CATCH, this->pitchScale);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_OCTAROCK_BUBLE, this->pitchScale);
    Sfx_PlaySfxAtPos(&this->actor.projectedPos, NA_SE_VO_RT_UNBALLANCE);
    EnRr_SpawnSpitUp(this, RR_FX_CATCH_COUNT, 3.5f, 1.2f, RR_FX_SPIT_SIZE);
    EnRr_SpawnDribble(this, 3, RR_FX_DRIBBLE_SIZE, 10);

    this->rutoHitDamage = 0;
}

// Body-relative direction of the last hit (0 = in front, 0x4000 = its left).
static s16 EnRr_HitDirRel(EnRr* this) {
    return (s16)(this->lastHitYaw - this->actor.shape.rot.y);
}

// Remake-style damage: a quick spastic recoil away from the hit. The Like Like only staggers (stops what it's
// doing) when it is between actions or when the caller forces it (e.g. after spitting the player out); in the
// middle of an action it flinches and keeps going.
void EnRr_SetupDamage(EnRr* this, bool forceStagger) {
    s16 away = EnRr_HitDirRel(this) + 0x8000;
    bool stagger = forceStagger || this->actionFunc == EnRr_Approach || this->actionFunc == EnRr_Idle ||
                   this->actionFunc == EnRr_Damage || this->actionFunc == EnRr_Stunned;
    // Committed to a reach (cast through the strike): it takes the damage and flashes, but doesn't flinch.
    bool committed = this->actionFunc == EnRr_Reach && this->reachState != RR_REACH_NONE &&
                     this->reachState != RR_REACH_RETRACT && this->reachState != RR_REACH_RECOVER;

    this->stunTimer = 0;
    this->invincibilityTimer = (this->actor.colChkInfo.damageEffect == RR_DMG_ICE) ? 80 : 16;
    Actor_SetColorFilter(&this->actor, 0x4000, 255, 0, this->invincibilityTimer);
    if (committed && !forceStagger) {
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DAMAGE, this->pitchScale);
        return;
    }

    EnRr_ReactClear(this, RR_REACT_JOLT);
    EnRr_ReactClear(this, RR_REACT_SHUDDER);
    EnRr_ReactClear(this, RR_REACT_SCALE_PULSE);
    EnRr_ReactStart(this, RR_REACT_JOLT, 14, 2, 0x1C00, away, 0);
    EnRr_ReactStart(this, RR_REACT_SHUDDER, 16, 1, 0x1800, 0, 0);
    EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 10, 2, -0.12f, 0, 0);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DAMAGE, this->pitchScale);

    if (!stagger) {
        return;
    }

    EnRr_SegAnimStop(this, true);
    this->reachState = 0;
    this->phaseCycleCount = 0;
    this->actor.speedXZ = 0.0f;
    this->actionTimer = 12;
    this->actionFunc = EnRr_Damage;
}

void EnRr_SetupReleasePlayer(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    f32 launchXZ;
    f32 launchY;

    player->actor.parent = NULL;
    player->swallowed = false;
    player->cylinder.base.ocFlags1 |= OC1_ON;
    player->stateFlags2 &= ~PLAYER_STATE2_DISABLE_DRAW; // visible again on release
    if (EN_RR_SMALL_ADULT(this) && !this->hidePlayer) {
        player->actor.shape.rot.x = player->actor.world.rot.x = 0; // was held head-first
        player->actor.shape.rot.z = player->actor.world.rot.z = 0;
    }
    EnRr_RestorePlayerShadow(this, player);
    this->hidePlayer = false;
    this->stomachBulgeTarget = 0.0f;

    this->actor.flags |= ACTOR_FLAG_ATTENTION_ENABLED;
    this->phaseCycleCount = 4;
    this->regrabTimer = 50;
    // Reset the reach so it doesn't carry over from before the grab (and can't lunge again right away).
    this->reachState = RR_REACH_NONE;
    this->actionTimer = 0;
    this->catchMode = false;
    this->reachCooldown = 0; // the step timer starts when it's upright again (EnRr_SetupNeutral)
    this->segMoveRate = 0.0f;
    EnRr_SetDefaultMotionParams(this, 20);
    this->actor.colChkInfo.mass = (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING)
                                      ? this->massRef
                                      : MASS_IMMOVABLE; // Return mass to original state.

    if ((this->msgEaten != -1) && (Message_GetState(&play->msgCtx) == TEXT_STATE_NONE)) {

        if (this->msgEaten == 6) {
            EnRr_SetKnifeBrokeMessage(); // Formats 0x3060
            Message_StartTextbox(play, TEXT_KNIFE_BROKE, NULL);
        } else {
            const char* stolenName = NULL;

            switch (this->msgEaten) {
                case 0: // Sword
                    if (this->eatenSword == EQUIP_VALUE_SWORD_KOKIRI)
                        stolenName = "Kokiri Sword";
                    else if (this->eatenSword == EQUIP_VALUE_SWORD_MASTER)
                        stolenName = "Master Sword";
                    else if (this->eatenSword == EQUIP_VALUE_SWORD_BIGGORON)
                        stolenName = "Biggoron's Sword";
                    break;
                case 1: // Shield
                    if (this->eatenShield == EQUIP_VALUE_SHIELD_DEKU)
                        stolenName = "Deku Shield";
                    else if (this->eatenShield == EQUIP_VALUE_SHIELD_HYLIAN)
                        stolenName = "Hylian Shield";
                    else if (this->eatenShield == EQUIP_VALUE_SHIELD_MIRROR)
                        stolenName = "Mirror Shield";
                    break;
                case 2: // Tunic
                    if (this->eatenTunic == EQUIP_VALUE_TUNIC_KOKIRI)
                        stolenName = "Kokiri Tunic";
                    else if (this->eatenTunic == EQUIP_VALUE_TUNIC_GORON)
                        stolenName = "Goron Tunic";
                    else if (this->eatenTunic == EQUIP_VALUE_TUNIC_ZORA)
                        stolenName = "Zora Tunic";
                    break;
                case 3: // Boots
                    if (this->eatenBoots == EQUIP_VALUE_BOOTS_KOKIRI)
                        stolenName = "Kokiri Boots";
                    else if (this->eatenBoots == EQUIP_VALUE_BOOTS_IRON)
                        stolenName = "Iron Boots";
                    else if (this->eatenBoots == EQUIP_VALUE_BOOTS_HOVER)
                        stolenName = "Hover Boots";
                    break;
                case 4: // Bottle
                    if (this->eatenBottle == ITEM_BOTTLE)
                        stolenName = "Empty Bottle";
                    else if (this->eatenBottle == ITEM_POTION_RED)
                        stolenName = "Bottle with Red Potion";
                    else if (this->eatenBottle == ITEM_POTION_GREEN)
                        stolenName = "Bottle with Green Potion";
                    else if (this->eatenBottle == ITEM_POTION_BLUE)
                        stolenName = "Bottle with Blue Potion";
                    else if (this->eatenBottle == ITEM_FAIRY)
                        stolenName = "Bottled Fairy";
                    else if (this->eatenBottle == ITEM_FISH)
                        stolenName = "Bottled Fish";
                    else if (this->eatenBottle == ITEM_MILK_BOTTLE || this->eatenBottle == ITEM_MILK_HALF) 
                        stolenName = "Bottle with Milk";
                    else if (this->eatenBottle == ITEM_BUG)
                        stolenName = "Bottle with Bugs";
                    else if (this->eatenBottle == ITEM_POE)
                        stolenName = "Bottled Poe";
                    break;
                case 5: // Item
                    if (this->eatenItem == ITEM_HOOKSHOT)
                        stolenName = "Hookshot";
                    else if (this->eatenItem == ITEM_LONGSHOT)
                        stolenName = "Longshot";
                    else if (this->eatenItem == ITEM_BOOMERANG)
                        stolenName = "Boomerang";
                    else if (this->eatenItem == ITEM_LENS)
                        stolenName = "Lens of Truth";
                    else if (this->eatenItem == ITEM_HAMMER)
                        stolenName = "Megaton Hammer";
                    break;
            }

            if (stolenName != NULL) {
                u8 icon = ITEM_NONE;

                switch (this->msgEaten) {
                    case 0:
                        icon = ITEM_SWORD_KOKIRI + this->eatenSword - EQUIP_VALUE_SWORD_KOKIRI;
                        break;
                    case 1:
                        icon = ITEM_SHIELD_DEKU + this->eatenShield - EQUIP_VALUE_SHIELD_DEKU;
                        break;
                    case 2:
                        icon = ITEM_TUNIC_KOKIRI + this->eatenTunic - EQUIP_VALUE_TUNIC_KOKIRI;
                        break;
                    case 3:
                        icon = ITEM_BOOTS_KOKIRI + this->eatenBoots - EQUIP_VALUE_BOOTS_KOKIRI;
                        break;
                    case 4:
                        icon = this->eatenBottle;
                        break;
                    case 5:
                        icon = this->eatenItem;
                        break;
                }
                // Boots are plural: "Your Iron Boots were swiped."
                EnRr_NotifySteal(stolenName, icon, (this->msgEaten == 3) ? "were swiped." : "was swiped.");
            }
        }

        this->msgEaten = -1;
    }

    if (this->knifeBroke) {
        this->knifeBroke = false;
        EnRr_NotifySteal("Giant's Knife", ITEM_SWORD_KNIFE, "broke!");
    }

    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR) {
        // Spit (Phase 4d): much shorter than before and flat (no upward launch).
        f32 throwModXZ = this->actor.colChkInfo.health <= 0 ? 0.0f : 0.5f + (f32)this->throwStrength * 0.1f;
        launchXZ = (this->actor.scale.x * 200.0f + 1.0f) * throwModXZ * RR_SPIT_DISTANCE_MULT;
        launchY = this->actor.colChkInfo.health <= 0 ? -4.0f * (this->actor.scale.x * 375.0f + 1.0f)
                                                     : RR_THROW_POP * (this->actor.scale.x * 375.0f + 1.0f);
        if (this->vacuumCooldown) {
            launchXZ *= 0.25f;
            launchY *= 1.33f;
        }
    } else {
        launchXZ = 0.0f;
        launchY = this->actor.bgCheckFlags & 0x20 ? -(this->actor.scale.x * 1200.0f + 1.0f) : 0.0f;
    }

    player->actor.world.pos.x += launchXZ * Math_SinS(this->actor.shape.rot.y);
    player->actor.world.pos.y += launchY;
    player->actor.world.pos.z += launchXZ * Math_CosS(this->actor.shape.rot.y);
    GameInteractor_GetLinkSize(GI_LINK_SIZE_RESET);

    // Knockback only, no damage. Player adds colChkInfo.damage to the knockback damage, so clear any
    // leftover value from an earlier hit.
    player->actor.colChkInfo.damage = 0;
    func_8002F6D4(play, &this->actor, launchXZ, this->actor.shape.rot.y, launchY, 0);
    u16 releaseSound = NA_SE_EN_AWA_BREAK; // spit: Shabom pop
    Audio_StopSfxById(NA_SE_EN_OCTAROCK_BUBLE);
    Audio_StopSfxById(NA_SE_EN_LIKE_UNARI);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, releaseSound, this->pitchScale);
    CollisionCheck_SpawnWaterDroplets(play, &this->bodySphPos[3]);
    EnRr_SpawnSpitRelease(this);
     
    if (this->damageRelease != 0) {
        EnRr_SetupDamage(this, true);
    }
}

// Shared start of the throw, player or Ruto: reel back first (like the reach); EnRr_ThrowStep casts after.
static void EnRr_ThrowStart(EnRr* this) {
    s16 bodySegSum = (this->bodySegCount * (this->bodySegCount + 1)) / 2;

    EnRr_SegAnimStop(this, true); // the throw sets its own bend
    EnRr_SetPhaseMode(this, RR_PHASE_CONSTANT, 0, RR_PHASE_CONSTANT, 0.0f, 0.0f);
    this->grabState = RR_GRAB_NONE;
    this->stealTrigger = false;

    if (this->damageRelease != 0) {
        this->throwStrength = 0;
    }

    this->segMoveRate = 0.0f;
    this->reachAngle = (13312.0f / this->bodySegCount) * (1.35f - (f32)this->throwStrength * 0.07f);
    this->reachHeight = (3000.0f / bodySegSum) * (0.3f + (f32)this->throwStrength * 0.14f);
    this->transitionRate = this->slimeCounter > 600 ? 25.0f : 8.0f + (this->throwStrength * 2);

    EnRr_ReachPose(this, RR_TF(RR_THROW_REEL_FRAMES), -150.0f, false, -0x400, RR_THROW_WINDUP_SCALE, 0.6f, false,
                   NA_SE_EN_LIKE_EAT);
    this->actionTimer = RR_TF(RR_THROW_REEL_FRAMES);
    this->reachState = 1;

    Audio_StopSfxById(NA_SE_EN_BIRI_BUBLE);
    Audio_StopSfxById(NA_SE_EV_WATER_BUBBLE);
}

void EnRr_SetupThrowPlayer(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    player->av2.actionVar2 = 0;
    // Let go before they'd slid in: they go back inside for the throw, as before (shown again at the release).
    // Adult Link in a small one never went in: he stays legs-out (EnRr_GrabPlaceHeadFirst).
    if (!this->hidePlayer && !EN_RR_SMALL_ADULT(this)) {
        this->hidePlayer = true;
        player->stateFlags2 |= PLAYER_STATE2_DISABLE_DRAW;
        player->actor.shape.rot.z = player->actor.world.rot.z = 0; // the throw only sets pitch
    }

    // The steal always happens if there's something to take, right as the player is spat out.
    this->pendingSteal =
        EN_RR_GET_BASE_TYPE(this) == RR_BASE_STEAL && !this->retreat && EnRr_HasSomethingToSteal(this);

    this->actionFunc = EnRr_ThrowPlayer; // before EnRr_ThrowStart: its timers are at the throw's tempo (RR_TEMPO)
    EnRr_ThrowStart(this);

    // Slime from the chews (RR_GRAB_CHEW_SLIME each) goes onto the player's debuff, stacking with any left over.
    // Player caps it at 60 s and doesn't count it down while the player is held.
    if (this->slimeCounter > 0) {
        player->slimeTimer += this->slimeCounter;
    }

    player->actor.shape.rot.y = player->actor.world.rot.y = EnRr_GrabFacingYaw(this); // as he was held
}

// Ruto gets the same throw as the player; only the launch at the end differs (EnRr_ThrowRuto).
void EnRr_SetupThrowRuto(EnRr* this, PlayState* play) {
    this->actionFunc = (ActorFunc)EnRr_ThrowRuto; // before EnRr_ThrowStart (RR_TEMPO)
    EnRr_ThrowStart(this);
}

void EnRr_SetupApproach(EnRr* this) {
    EnRrStruct* segment;
    s16 i;
    EnRr_SegAnimStop(this, true); // hand the bend back from any reach pose
    this->catchMode = false;

    this->segMoveRate = 0.0f;
    this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
    this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT;
    this->pulseSizeTarget = PULSE_SIZE_DEFAULT;

    for (i = 1; i <= this->bodySegCount; i++) {
        segment = &this->bodySegs[i];
        segment->heightTarget = 0.0f;
        segment->scaleTarget = 0.8f;
        segment->rotTargetX = segment->rotTargetZ = 0;
    }

    this->actionFunc = EnRr_Approach;
}

void EnRr_SetupDeath(EnRr* this) {
    EnRrStruct* segment;
    s16 i;

    this->stunTimer = 0;
    this->actor.colorFilterTimer = 40;
    this->frameCount = 0;
    this->actor.speedXZ = 0.0f;
    EnRr_SegAnimStop(this, true);
    EnRr_ReactClear(this, RR_REACT_NONE);
    // The whip starts bent away from the killing blow and swings around the side the hit came from.
    this->whipYaw = EnRr_HitDirRel(this) + 0x8000;
    this->whipSign = (Math_SinS(EnRr_HitDirRel(this)) >= 0.0f) ? 1 : -1;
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
    Actor_SetColorFilter(&this->actor, 0x4000, 255, 0, 40);
    this->segMoveRate = 0.0f;

    for (i = 0; i <= this->bodySegCount; i++) {
        segment = &this->bodySegs[i];
        segment->heightTarget = 0.0f;
        segment->rotTargetX = 0;
        segment->rotTargetZ = 0;
    }

    this->actionFunc = EnRr_Death;
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DEAD, this->pitchScale);
    this->actor.flags &= ~ACTOR_FLAG_ATTENTION_ENABLED;
}

void EnRr_SetupStunned(EnRr* this, PlayState* play) {
    EnRrStruct* segment;
    s16 i;

    // Remake-style stun: the body freezes where it is (stunTimer stops the wave and all target stepping),
    // except for a jolt diagonally back to its left or right (away from the hit side) that holds until the
    // stun wears off.
    this->actor.speedXZ = 0.0f;
    this->segPhaseVel = 0;
    this->wobbleSize = 0.0f;
    this->segWobblePhaseDiffX = 0.0f;
    this->segWobblePhaseDiffZ = 0.0f;
    EnRr_SetDefaultMotionParams(this, 100);
    EnRr_SegAnimStop(this, true);
    EnRr_ReactClear(this, RR_REACT_NONE);

    if (this->actor.colChkInfo.damageEffect != RR_DMG_ICE) {
        // 0x8000 = straight back, 0x4000 = its left: back-left = 0x6000, back-right = -0x6000.
        s16 side = (Math_SinS(EnRr_HitDirRel(this)) >= 0.0f) ? -0x6000 : 0x6000;

        EnRr_ReactStart(this, RR_REACT_JOLT, 3 + 14, 3, 0x2400, side, RR_REACT_F_HOLD);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DAMAGE, this->pitchScale);
    }

    for (i = 1; i <= this->bodySegCount; i++) {
        segment = &this->bodySegs[i];
        segment->scaleTarget = 0.8f;
        segment->rotTargetX = 0;
        segment->rotTargetY = 0;
        segment->rotTargetZ = 0;
    }

    this->actionFunc = EnRr_Stunned;
}

s32 EnRr_CollisionCheck(EnRr* this, PlayState* play) {
    ColliderCylinder* acHit;

    // Mouth plane: the teeth shield the body. A hit here flashes white, jolts the mouth and does no damage.
    // It also cancels any body hit from the same swing so the swing can't reach past the teeth.
    if (this->mouthTris.base.acFlags & AC_HIT) {
        Actor* attacker = this->mouthTris.base.ac;

        this->mouthTris.base.acFlags &= ~AC_HIT;
        this->cylinder.base.acFlags &= ~AC_HIT;
        this->bodySph.base.acFlags &= ~AC_HIT;
        if (this->invincibilityTimer == 0) {
            this->lastHitYaw = (attacker != NULL) ? Actor_WorldYawTowardActor(&this->actor, attacker)
                                                  : this->actor.yawTowardsPlayer;
            this->invincibilityTimer = 6;
            EnRr_ReactStart(this, RR_REACT_JOLT, 12, 2, 0x1400, EnRr_HitDirRel(this) + 0x8000,
                            RR_REACT_F_MOUTH_ONLY);
        }
        return false;
    }

    s32 flag1 = (this->cylinder.base.acFlags & AC_HIT) != 0 && this->invincibilityTimer == 0;
    s32 flag2 = (this->bodySph.base.acFlags & AC_HIT) != 0 && this->invincibilityTimer == 0;

    if (flag1 || flag2) {
        // Find out who attacked the Like-Like
        Actor* attacker = flag1 ? this->cylinder.base.ac : this->bodySph.base.ac;

        // IGNORE RUTO: If she hits the Like-Like, clear the hit and take no damage!
        if (attacker != NULL && attacker->id == ACTOR_EN_RU1 &&
            (this->actionFunc == EnRr_Reach || this->actionFunc == EnRr_GrabRuto)) {
            this->cylinder.base.acFlags &= ~AC_HIT;
            this->bodySph.base.acFlags &= ~AC_HIT;
            return false;
        }

        this->lastHitYaw = (attacker != NULL) ? Actor_WorldYawTowardActor(&this->actor, attacker)
                                              : this->actor.yawTowardsPlayer;

        if (flag1) {
            acHit = &this->cylinder;
        } else if (flag2) {
            acHit = &this->bodySph;
        }

        this->cylinder.base.acFlags &= ~AC_HIT;
        this->bodySph.base.acFlags &= ~AC_HIT;

        Actor_SetDropFlag(&this->actor, &this->cylinder.info, 1);
        
        // 1. SURVIVED DAMAGE while holding someone: the hit reaction plays (no stagger, no stun) and it keeps
        // hold of the player. Ruto is spat out once it has taken RR_RUTO_SPIT_DAMAGE while holding her.
        if ((this->actionFunc == EnRr_GrabPlayer || this->actionFunc == (ActorFunc)EnRr_GrabRuto) && Actor_ApplyDamage(&this->actor)) {
            EnRr_SetupDamage(this, false); // reactions only while holding
            this->invincibilityTimer = 20;

            if (this->actionFunc == (ActorFunc)EnRr_GrabRuto) {
                this->rutoHitDamage = (u8)CLAMP_MAX(this->rutoHitDamage + this->actor.colChkInfo.damage, 255);
                if (this->rutoHitDamage >= RR_RUTO_SPIT_DAMAGE) {
                    this->grabState = RR_GRAB_NONE;
                    EnRr_SetupThrowRuto(this, play);
                }
            }
            return true;

        } else if (!Actor_ApplyDamage(&this->actor)) {
            // 2. FATAL DAMAGE: The Like-Like was killed!
            Enemy_StartFinishingBlow(play, &this->actor);
            if (this->actor.colChkInfo.damageEffect == RR_DMG_ICE) {
                this->cylinder.base.acFlags &= ~AC_ON;
                this->bodySph.base.acFlags &= ~AC_ON;
                this->stunTimer = 80;
                EnRr_SetupStunned(this, play);
            } else {
                // Drop whoever is currently in the stomach
                if (this->actionFunc == EnRr_GrabPlayer) {
                    this->throwStrength = 0;
                    EnRr_SetupReleasePlayer(this, play);
                } else if (this->actionFunc == (ActorFunc)EnRr_GrabRuto) {
                    EnRu1* ruto = (EnRu1*)this->actor.child;
                    EnRr_RestoreRuto(this, ruto);
                    if (ruto != NULL) {
                        ruto->actor.parent = NULL;
                        this->actor.child = NULL;
                        ruto->actor.bgCheckFlags &= ~1;
                        ruto->actor.gravity = -((kREG(23) * 0.01f) + 1.3f);
                        ruto->actor.minVelocityY = -((kREG(24) * 0.01f) + 6.8f);
                        ruto->action = 28;
                        ruto->collider.base.ocFlags1 |= OC1_ON;
                        ruto->collider2.base.ocFlags1 |= OC1_ON;
                    }
                }
                EnRr_SetupDeath(this);
            }
        } else if (this->actor.colChkInfo.damageEffect == RR_DMG_STUN) {
            Actor_SetColorFilter(&this->actor, 0, 255, 0, 80);
            this->stunTimer = 80;
            EnRr_SetupStunned(this, play);
        } else if (this->actor.colChkInfo.damageEffect == RR_DMG_ICE) {
            Actor_SetColorFilter(&this->actor, 0, 255, 0, 80);
            this->stunTimer = 80;
            EnRr_SetupStunned(this, play);
        } else if (this->actor.colChkInfo.damageEffect == RR_DMG_NONE) {
            return false;
        } else {
            EnRr_SetupDamage(this, false);
        }
        return true;
    }
    return false;
}

// Ruto's cylinder, placed at her current position (her own collider may not be updated while she's carried).
static bool EnRr_RutoTouchingMouthPlane(EnRr* this, EnRu1* ruto) {
    Cylinder16 cyl = ruto->collider.dim;

    cyl.pos.x = (s16)ruto->actor.world.pos.x;
    cyl.pos.y = (s16)ruto->actor.world.pos.y;
    cyl.pos.z = (s16)ruto->actor.world.pos.z;
    return EnRr_CylTouchingMouthPlane(this, &cyl);
}

EnRu1* EnRr_CheckRutoGrab(EnRr* this, PlayState* play) {
    Actor* actorIt = play->actorCtx.actorLists[ACTORCAT_NPC].head;

    while (actorIt != NULL) {
        if (actorIt->id == ACTOR_EN_RU1) {
            EnRu1* ruto = (EnRu1*)actorIt;
            
            if (ruto->action == 46) { 
                return NULL;
            }

            // Target the mouth instead of the actor's base position
            Vec3f mouthPos = this->bodySphPos[3];
            f32 mouthRadius = this->mouthRadius;
            
            float distToMouth = Math_Vec3f_DistXZ(&mouthPos, &ruto->actor.world.pos);
            float heightDiff = ruto->actor.world.pos.y - mouthPos.y;

            // Danger Zone now perfectly matches the mouth's spherical bounding box!
            // Same as the player: only the mouth plane grabs her (the underwater vacuum keeps the old range).
            if (this->actionFunc == EnRr_UnderwaterVacuum
                    ? (distToMouth < mouthRadius && heightDiff > -mouthRadius && heightDiff < mouthRadius)
                    : EnRr_RutoTouchingMouthPlane(this, ruto)) {
                return ruto;
            }
        }
        actorIt = actorIt->next;
    }
    
    return NULL;
}

// Grab window: from the strike's start until RR_LUNGE_GRAB_EXTRA frames after the mouth arrives; the rest of the hold can't grab.
// The falling-player catch keeps its mouth open through the hold, so it can still grab then.
static bool EnRr_LungeCanGrab(EnRr* this) {
    return this->actionFunc == EnRr_Reach && this->reachState == RR_REACH_LUNGE &&
           (this->catchMode || this->actionTimer > RR_TF(RR_REACH_LUNGE_HOLD) - RR_TF(RR_LUNGE_GRAB_EXTRA));
}

// Grab contact: a body cylinder (player or Ruto) against the mouth plane. This is the only thing that decides a
// lunge grab; proximity (EnRr_PlayerAtMouth) only triggers an early lunge. The cylinder is padded by half of how far
// the plane moved since last frame, so a fast lunge can't pass through between frames.
static bool EnRr_CylTouchingMouthPlane(EnRr* this, Cylinder16* body) {
    Cylinder16 cyl = *body;
    Vec3f hit;
    s16 pad = (s16)(Math_Vec3f_DistXYZ(&this->mouthPlaneCenter, &this->mouthPlanePrev) * 0.5f);
    s32 i;

    pad = CLAMP(pad, 0, 40);
    cyl.radius += pad;
    cyl.height += pad * 2;
    cyl.yShift -= pad;
    for (i = 0; i < 2; i++) {
        if (Math3D_CylTriVsIntersect(&cyl, &this->mouthTris.elements[i].dim, &hit)) {
            return true;
        }
    }
    return false;
}

void EnRr_PlayerCollisionCheck(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    bool lungeGrab = EnRr_LungeCanGrab(this);
    bool ocHit = ((this->cylinder.base.ocFlags1 & OC1_HIT) || (this->bodySph.base.ocFlags1 & OC1_HIT)) &&
                 ((this->cylinder.base.oc == &player->actor) || (this->bodySph.base.oc == &player->actor));
    bool mouthHit = lungeGrab && EnRr_CylTouchingMouthPlane(this, &player->cylinder.dim);
    // Held by another enemy (ReDead/Gibdo, Floormaster, Dead Hand's hands...), but not by a Like-Like (another
    // Like-Like has swallowed him, or is his parent). Wallmaster's take-away is a cutscene, so it can't be stolen.
    bool heldByOther = (player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY) && !player->swallowed &&
                       (player->actor.parent == NULL || player->actor.parent->id != ACTOR_EN_RR);

    // Stealing him, part 2: the other enemy has had a full frame to see him let go (they all release when the
    // grabbed flag clears), so the grab can go through now.
    if (this->stealGrabTimer > 0) {
        this->stealGrabTimer--;
        if (this->stealGrabTimer == 0 && !(player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY) &&
            !player->swallowed && player->invincibilityTimer >= 0 &&
            (this->actionFunc == EnRr_Reach || this->actionFunc == EnRr_UnderwaterVacuum)) {
            if (play->grabPlayer(play, player)) {
                player->actor.parent = &this->actor;
                EnRr_SetupGrabPlayer(this, player, play);
            }
        }
        return;
    }

    // Check for Link (Standard OoT logic). The damage flash (colorFilterTimer) blocks grabs, except the lunge's: it
    // doesn't flinch from hits once committed, so a hit just before (or during) the strike mustn't spoil the catch.
    if ((this->regrabTimer == 0) && (this->actor.colorFilterTimer == 0 || lungeGrab) &&
        (!(player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY) || heldByOther) && !(player->swallowed) &&
        (heldByOther ? (player->invincibilityTimer >= 0) : (player->invincibilityTimer == 0)) &&
        (ocHit || mouthHit) && this->actionFunc != EnRr_Death) {
        
        this->cylinder.base.ocFlags1 &= ~OC1_HIT;
        this->bodySph.base.ocFlags1 &= ~OC1_HIT;

        // Lunge/catch: the mouth plane alone decides. The underwater vacuum still grabs on body contact.
        if (heldByOther && (mouthHit || (ocHit && this->actionFunc == EnRr_UnderwaterVacuum))) {
            // Stealing him, part 1: make the other enemy let go (clearing the grabbed flag is what they all watch
            // for), then grab next frame.
            player->stateFlags2 &= ~PLAYER_STATE2_GRABBED_BY_ENEMY;
            player->actor.parent = NULL;
            this->stealGrabTimer = RR_STEAL_GRAB_DELAY;
        } else if (mouthHit || (ocHit && this->actionFunc == EnRr_UnderwaterVacuum)) {
            if (play->grabPlayer(play, player)) {
                player->actor.parent = &this->actor;
                EnRr_SetupGrabPlayer(this, player, play);
            }
        }
        // Touching it outside the lunge does nothing (the old scoop, which started a reach on contact, is gone:
        // the early lunge and the short step timer cover it).
    } 
    // Check for Ruto (Custom Logic)
    else if ((this->regrabTimer == 0) && (this->actor.colorFilterTimer == 0 || lungeGrab) &&
             this->actionFunc != EnRr_Death) {
        
        EnRu1* ruto = EnRr_CheckRutoGrab(this, play);
        
        if (ruto != NULL && (EnRr_LungeCanGrab(this) || this->actionFunc == EnRr_UnderwaterVacuum)) {
            Player* player = GET_PLAYER(play);
            
            // THE STEAL: If Link is currently holding her, force him to drop her!
            if (ruto->actor.parent == &player->actor) {
                player->heldActor = NULL;
                player->interactRangeActor = NULL;
                player->stateFlags1 &= ~PLAYER_STATE1_CARRYING_ACTOR; // Break the carrying pose
            }
            
            // Attach Ruto to the Like-Like
            ruto->actor.parent = &this->actor;
            this->actor.child = &ruto->actor; 
            ruto->action = 46; 
            
            EnRr_SetupGrabRuto(this, ruto, play); 
        }
    }
}

// ==========================================
// ANIMATION LAYER (Phase 3)
// ==========================================
// Three tools for building actions:
//   1. Phase modes  - how the body wave (segMovePhase) advances: constant, reverse, sine swing, hold.
//   2. SegAnim      - keyed targets for height, bend, scale and wave params, with rates computed from a
//                     frame count. EnRr_SegAnimApply sets one key now; EnRr_SegAnimPlay runs a sequence.
//   3. Reactions    - short additive motions (jolt, shudder, traveling bulge, scale pulse) layered on top
//                     of whatever the action is doing. They only change what is drawn (and the colliders,
//                     which follow the drawn body), never the action's own targets.

// ------------------------------------------
// 1. Phase modes
// ------------------------------------------

// Switches how the body wave advances. frames > 0: return to `after` when it runs out (0 = stay).
// For RR_PHASE_SINE, swingAmp is the swing in binangs and swingRate the radians per frame.
void EnRr_SetPhaseMode(EnRr* this, u8 mode, s16 frames, u8 after, f32 swingAmp, f32 swingRate) {
    this->phaseMode = mode;
    this->phaseModeTimer = frames;
    this->phaseModeAfter = after;
    if (mode == RR_PHASE_SINE) {
        this->phaseWaveCenter = this->segMovePhase;
        this->phaseWaveT = 0.0f;
        this->phaseWaveAmp = swingAmp;
        this->phaseWaveRate = swingRate;
    }
}

// Called once per frame by EnRr_UpdateBodySegments. Always records the previous phase, so wave crossing
// checks (oldPhase ^ currentPhase) work in every mode, including when the phase does not move.
static void EnRr_AdvancePhase(EnRr* this) {
    this->prevSegMovePhase = this->segMovePhase;

    if (this->stunTimer != 0) {
        return;
    }
    // This size's tempo: the wave (and the steps and timers counted off it) runs faster.
    s16 vel = (s16)(this->segPhaseVel * RR_TEMPO(this));

    switch (this->phaseMode) {
        case RR_PHASE_REVERSE:
            this->segMovePhase -= vel;
            break;
        case RR_PHASE_SINE:
            this->phaseWaveCenter += vel;
            this->phaseWaveT += this->phaseWaveRate * RR_TEMPO(this);
            if (this->phaseWaveT > 2.0f * (f32)M_PI) {
                this->phaseWaveT -= 2.0f * (f32)M_PI;
            }
            this->segMovePhase = this->phaseWaveCenter + (s16)(sinf(this->phaseWaveT) * this->phaseWaveAmp);
            break;
        case RR_PHASE_HOLD:
            break;
        case RR_PHASE_CONSTANT:
        default:
            this->segMovePhase += vel;
            break;
    }

    if (this->phaseModeTimer > 0) {
        this->phaseModeTimer--;
        if (this->phaseModeTimer == 0) {
            EnRr_SetPhaseMode(this, this->phaseModeAfter, 0, RR_PHASE_CONSTANT, this->phaseWaveAmp,
                              this->phaseWaveRate);
        }
    }
}

// ------------------------------------------
// 2. SegAnim
// ------------------------------------------

static f32 EnRr_RateTo(f32 current, f32 target, s16 frames) {
    return fabsf(target - current) / (f32)MAX(frames, 1);
}

// Applies one key now: sets the flagged targets and the rates needed to reach them in about key->frames.
// (The existing step functions ease in over ~5 frames via segMoveRate unless RR_ANIM_NO_RAMP is set.)
void EnRr_SegAnimApply(EnRr* this, const EnRrAnimKey* key) {
    EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];
    s16 frames = MAX(key->frames, 1);
    s16 i;

    this->transitionRate = frames;

    if (key->fields & RR_ANIM_HEIGHT) {
        f32 maxDiff = 0.0f;

        for (i = 1; i <= this->bodySegCount; i++) {
            EnRrStruct* seg = &this->bodySegs[i];

            seg->heightTarget = (key->fields & RR_ANIM_HEIGHT_STACK) ? key->height * i : key->height;
            maxDiff = MAX(maxDiff, fabsf(seg->heightTarget - seg->height));
        }
        this->heightRate = MAX(maxDiff / frames, 1.0f);
    }

    if (key->fields & RR_ANIM_ROT) {
        s32 maxDiffX = 0;
        s32 maxDiffZ = 0;

        this->animOwnsRot = true;
        for (i = 1; i <= this->bodySegCount; i++) {
            EnRrStruct* seg = &this->bodySegs[i];

            seg->rotBaseX = seg->rotTargetX = key->rotX;
            seg->rotBaseZ = seg->rotTargetZ = key->rotZ;
            maxDiffX = MAX(maxDiffX, ABS(key->rotX - seg->rot.x));
            maxDiffZ = MAX(maxDiffZ, ABS(key->rotZ - seg->rot.z));
        }
        // SmoothStepToS (scale 5) closes about a fifth of the gap per frame, so allow a larger step.
        this->rotXRate = CLAMP((maxDiffX * 2) / frames, 64, 0x2000);
        this->rotZRate = CLAMP((maxDiffZ * 2) / frames, 64, 0x2000);
    }

    if (key->fields & RR_ANIM_BODY_SCALE) {
        f32 maxDiff = 0.0f;

        for (i = 1; i < this->bodySegCount; i++) {
            EnRrStruct* seg = &this->bodySegs[i];

            seg->scaleTarget = key->bodyScale - (f32)i * key->bodyTaper;
            maxDiff = MAX(maxDiff, fabsf(seg->scaleTarget - seg->scale));
        }
        this->scaleRate1 = MAX(maxDiff / frames, 0.001f);
    }

    if (key->fields & RR_ANIM_MOUTH_SCALE) {
        mouth->scaleTarget = key->mouthScale;
        this->scaleRate2 = MAX(EnRr_RateTo(mouth->scale, mouth->scaleTarget, frames), 0.001f);
    }

    if (key->fields & RR_ANIM_PHASE_VEL) {
        this->segPhaseVelTarget = key->phaseVel;
        this->segPhaseVelRate = MAX(ABS((s32)key->phaseVel - (s32)this->segPhaseVel) / frames, 1);
    }

    if (key->fields & RR_ANIM_PULSE) {
        this->pulseSizeTarget = key->pulseSize;
        this->pulseSizeRate = MAX(EnRr_RateTo(this->pulseSize, key->pulseSize, frames), 0.0005f);
    }

    if (key->fields & RR_ANIM_WOBBLE) {
        this->wobbleSizeTarget = key->wobbleSize;
        this->wobbleSizeRate = MAX(EnRr_RateTo(this->wobbleSize, key->wobbleSize, frames), 1.0f);
    }

    if (key->fields & RR_ANIM_SCALE_MOD_Y) {
        this->segScaleModYTarget = key->scaleModY;
        this->segScaleModYRate = MAX(EnRr_RateTo(this->segScaleModY, key->scaleModY, frames), 0.0005f);
    }

    if (key->fields & RR_ANIM_PHASE_MODE) {
        EnRr_SetPhaseMode(this, key->phaseMode, 0, RR_PHASE_CONSTANT, this->phaseWaveAmp, this->phaseWaveRate);
    }

    this->segMoveRate = (key->fields & RR_ANIM_NO_RAMP) ? 1.0f : 0.0f;

    if (key->sfx != 0) {
        Audio_PlaySoundTransposed(&this->actor.projectedPos, key->sfx, this->pitchScale);
    }
}

// Plays a sequence of keys. `keys` must stay valid while playing (use static const arrays).
void EnRr_SegAnimPlay(EnRr* this, const EnRrAnimKey* keys, u8 count) {
    if (keys == NULL || count == 0) {
        return;
    }
    this->animKeys = keys;
    this->animKeyCount = count;
    this->animKeyIndex = 0;
    this->animPlaying = true;
    this->animKeyTimer = MAX(keys[0].frames, 1) + keys[0].hold;
    EnRr_SegAnimApply(this, &keys[0]);
}

// Stops the sequence. releaseRot hands the bend back to the idle wobble.
void EnRr_SegAnimStop(EnRr* this, bool releaseRot) {
    this->animPlaying = false;
    this->animKeys = NULL;
    this->segScaleModYRate = 0.0f;
    if (releaseRot) {
        this->animOwnsRot = false;
    }
}

static void EnRr_SegAnimUpdate(EnRr* this) {
    const EnRrAnimKey* key;

    if (!this->animPlaying || this->animKeys == NULL) {
        return;
    }

    if (--this->animKeyTimer > 0) {
        return;
    }

    key = &this->animKeys[this->animKeyIndex];
    if (key->fields & RR_ANIM_RELEASE_ROT) {
        this->animOwnsRot = false;
    }

    this->animKeyIndex++;
    if (this->animKeyIndex >= this->animKeyCount) {
        EnRr_SegAnimStop(this, false);
        return;
    }

    key = &this->animKeys[this->animKeyIndex];
    this->animKeyTimer = MAX(key->frames, 1) + key->hold;
    EnRr_SegAnimApply(this, key);
}

// ------------------------------------------
// 3. Reactions
// ------------------------------------------

static EnRrReaction* EnRr_ReactAlloc(EnRr* this) {
    EnRrReaction* oldest = &this->reactions[0];
    s32 i;

    for (i = 0; i < EN_RR_MAX_REACTIONS; i++) {
        if (this->reactions[i].type == RR_REACT_NONE) {
            return &this->reactions[i];
        }
        if (this->reactions[i].timer > oldest->timer) {
            oldest = &this->reactions[i];
        }
    }
    return oldest;
}

// Starts a JOLT, SHUDDER or SCALE_PULSE. attack: frames to peak. Returns the slot index.
s32 EnRr_ReactStart(EnRr* this, u8 type, s16 duration, s16 attack, f32 amp, s16 dirYaw, u8 flags) {
    EnRrReaction* r = EnRr_ReactAlloc(this);

    r->type = type;
    r->flags = flags & ~RR_REACT_F_RELEASED;
    r->timer = 0;
    r->duration = MAX(duration, 1);
    r->attack = CLAMP(attack, 1, r->duration);
    r->amp = amp;
    r->dirYaw = dirYaw;
    r->freq = 1.9f;
    r->from = r->to = r->width = 0.0f;
    r->curPos = r->curAmp = 0.0f;
    return r - this->reactions;
}

// Starts a bulge traveling from `from` to `to` (0 = base, 1 = mouth) over `duration` frames.
s32 EnRr_ReactBulge(EnRr* this, f32 from, f32 to, f32 width, f32 amp, s16 duration) {
    s32 idx = EnRr_ReactStart(this, RR_REACT_BULGE, duration, duration / 5, amp, 0, 0);
    EnRrReaction* r = &this->reactions[idx];

    r->from = from;
    r->to = to;
    r->width = MAX(width, 0.02f);
    r->curPos = from;
    return idx;
}

// Lets a RR_REACT_F_HOLD reaction decay. type = RR_REACT_NONE releases every held reaction.
void EnRr_ReactRelease(EnRr* this, u8 type) {
    s32 i;

    for (i = 0; i < EN_RR_MAX_REACTIONS; i++) {
        if (this->reactions[i].type != RR_REACT_NONE && (type == RR_REACT_NONE || this->reactions[i].type == type)) {
            this->reactions[i].flags |= RR_REACT_F_RELEASED;
        }
    }
}

// Removes reactions immediately. type = RR_REACT_NONE clears all.
void EnRr_ReactClear(EnRr* this, u8 type) {
    s32 i;

    for (i = 0; i < EN_RR_MAX_REACTIONS; i++) {
        if (type == RR_REACT_NONE || this->reactions[i].type == type) {
            this->reactions[i].type = RR_REACT_NONE;
        }
    }
}

// 0..1 envelope: smooth rise over attack, optional hold at peak, then quadratic decay.
static f32 EnRr_ReactEnvelope(EnRrReaction* r) {
    f32 u;

    if (r->timer < r->attack) {
        u = (f32)r->timer / r->attack;
        return u * u * (3.0f - 2.0f * u);
    }
    if ((r->flags & RR_REACT_F_HOLD) && !(r->flags & RR_REACT_F_RELEASED)) {
        return 1.0f;
    }
    if (r->duration <= r->attack) {
        return 0.0f;
    }
    u = 1.0f - (f32)(r->timer - r->attack) / (f32)(r->duration - r->attack);
    u = CLAMP(u, 0.0f, 1.0f);
    return u * u;
}

// Runs every frame (also while stunned). Rebuilds the per-segment offsets from the active reactions.
static void EnRr_ReactionsUpdate(EnRr* this) {
    s32 n = this->bodySegCount;
    s32 i;
    s32 k;

    for (i = 0; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        seg->rotOfs.x = seg->rotOfs.y = seg->rotOfs.z = 0;
        seg->scaleOfs = 0.0f;
        seg->heightOfs = 0.0f;
    }

    for (k = 0; k < EN_RR_MAX_REACTIONS; k++) {
        EnRrReaction* r = &this->reactions[k];
        f32 env;

        if (r->type == RR_REACT_NONE) {
            continue;
        }

        env = EnRr_ReactEnvelope(r);

        switch (r->type) {
            case RR_REACT_JOLT: {
                // Split the total bend across the segments so the body curves instead of kinking.
                s32 first = (r->flags & RR_REACT_F_MOUTH_ONLY) ? n : 1;
                f32 perSeg = (r->amp * env) / (f32)(n - first + 1);

                for (i = first; i <= n; i++) {
                    if (r->flags & RR_REACT_F_TWIST) {
                        this->bodySegs[i].rotOfs.y += (s16)perSeg;
                    } else {
                        this->bodySegs[i].rotOfs.x += (s16)(perSeg * Math_CosS(r->dirYaw));
                        this->bodySegs[i].rotOfs.z += (s16)(perSeg * Math_SinS(r->dirYaw));
                    }
                }
                break;
            }
            case RR_REACT_SPRING: {
                // Starts at zero and swings the opposite way first (the overshoot), decaying to rest. Upper
                // segments carry more of it, so the top lags and whips like a heavy sack.
                f32 decay = 1.0f - CLAMP((f32)r->timer / (f32)r->duration, 0.0f, 1.0f);
                f32 swing = -r->amp * sinf(r->timer * r->freq) * decay * decay;
                f32 wSum = (f32)(n * (n + 1)) * 0.5f;

                for (i = 1; i <= n; i++) {
                    f32 perSeg = swing * (f32)i / wSum;

                    this->bodySegs[i].rotOfs.x += (s16)(perSeg * Math_CosS(r->dirYaw));
                    this->bodySegs[i].rotOfs.z += (s16)(perSeg * Math_SinS(r->dirYaw));
                }
                break;
            }
            case RR_REACT_SHUDDER: {
                s32 first = (r->flags & RR_REACT_F_MOUTH_ONLY) ? n : 1;
                f32 perSeg = (r->amp * env) / (f32)(n - first + 1);

                for (i = first; i <= n; i++) {
                    f32 t = r->timer * r->freq + i * 1.3f;

                    this->bodySegs[i].rotOfs.z += (s16)(perSeg * sinf(t));
                    this->bodySegs[i].rotOfs.x += (s16)(perSeg * 0.6f * sinf(t * 1.7f + 0.5f));
                }
                break;
            }
            case RR_REACT_SCALE_PULSE:
                for (i = 0; i <= n; i++) {
                    this->bodySegs[i].scaleOfs += r->amp * env;
                }
                break;
            case RR_REACT_BULGE: {
                f32 u = CLAMP((f32)r->timer / (f32)r->duration, 0.0f, 1.0f);

                u = u * u * (3.0f - 2.0f * u);
                r->curPos = r->from + (r->to - r->from) * u;
                // Fade in over the first fifth and out over the last fifth (FADE_LONG: out over everything after
                // the attack).
                if (r->flags & RR_REACT_F_FADE_LONG) {
                    r->curAmp = r->amp * MIN((f32)r->timer / r->attack, (f32)(r->duration - r->timer) /
                                                                            (f32)CLAMP_MIN(r->duration - r->attack, 1));
                } else {
                    r->curAmp = r->amp * MIN(1.0f, MIN((f32)r->timer / r->attack,
                                                       (f32)(r->duration - r->timer) / (f32)r->attack));
                }
                r->curAmp = CLAMP_MIN(r->curAmp, 0.0f);

                // Gulp: the rings around the bulge spread apart, so the body lengthens as it passes. The window is
                // wider than the swelling itself.
                if ((r->flags & RR_REACT_F_STRETCH) && r->amp != 0.0f) {
                    f32 fade = r->curAmp / r->amp;

                    for (i = 1; i <= n; i++) {
                        f32 d = (((f32)i - 0.5f) / (f32)n - r->curPos) / (r->width * 1.8f);

                        this->bodySegs[i].heightOfs += EnRr_SegRestHeight(this, i) * r->freq * fade * expf(-d * d);
                    }
                }
                break;
            }
        }

        // Advance; held reactions pause at their peak.
        if (!((r->flags & RR_REACT_F_HOLD) && !(r->flags & RR_REACT_F_RELEASED) && r->timer >= r->attack)) {
            r->timer++;
        }
        if (r->timer > r->duration) {
            r->type = RR_REACT_NONE;
        }
    }
}

// Extra scale for a visual ring at body position t (0 = base, 1 = mouth) from active bulges. Used by Draw.
static f32 EnRr_BulgeFactor(EnRr* this, f32 t) {
    f32 factor = 1.0f;
    // The swallowed player's bulge and the catch's stay under the lips: they fade out over the top rings, so the
    // rim stays clamped tight on top of a swollen neck (remake reference) instead of swelling with it.
    f32 rim = CLAMP((1.0f - t) / RR_BULGE_RIM_FADE, 0.0f, 1.0f);
    s32 k;

    rim = rim * rim * (3.0f - 2.0f * rim);

    // Swallowed player
    if (this->stomachBulgeAmp > 0.0f) {
        f32 widthK = RR_BULGE_REF_SCALE_Y / CLAMP_MIN(this->actor.scale.y, 0.001f);
        f32 ampK = CLAMP(RR_BULGE_REF_SCALE_XZ / CLAMP_MIN(this->actor.scale.x, 0.001f), 0.5f, 1.5f);
        f32 d = (t - this->stomachBulgePos) / (RR_GRAB_BULGE_WIDTH * widthK);

        // (Only while it holds them: spitting them out, the bulge does push the lips open on the way out.)
        bool held = this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_GrabRuto;

        factor += this->stomachBulgeAmp * ampK * expf(-d * d) * (held ? rim : 1.0f) *
                  (EN_RR_IS_SMALL(this) ? RR_SMALL_BULGE : 1.0f);
    }

    for (k = 0; k < EN_RR_MAX_REACTIONS; k++) {
        EnRrReaction* r = &this->reactions[k];

        if (r->type == RR_REACT_BULGE && r->curAmp != 0.0f) {
            f32 d = (t - r->curPos) / r->width;

            factor += r->curAmp * expf(-d * d) *
                      ((r->flags & RR_REACT_F_UNDER_LIPS) ? rim * (EN_RR_IS_SMALL(this) ? RR_SMALL_BULGE : 1.0f) : 1.0f);
        }
    }
    return factor;
}

// ------------------------------------------
// Debug test hook
// ------------------------------------------
// In the SoH console: set gCJH.EnRr.Test <n>   (it resets itself to 0 after firing)
//   1 jolt left    2 stun jolt right + hold 40f    3 shudder    4 bulge base->mouth    5 bulge mouth->base
//   6 reverse wave 90f    7 sine-swing wave 120f    8 scale pulse    9 SegAnim demo (reel back, cast, settle)
static const EnRrAnimKey sRrTestAnim[] = {
    // Reel back: compress, lean away, wave speeds up
    { 10, 4, RR_ANIM_HEIGHT | RR_ANIM_ROT | RR_ANIM_BODY_SCALE | RR_ANIM_PHASE_VEL, -150.0f, -0x600, 0, 1.05f,
      0.0f, 0.0f, 4000, 0.0f, 0.0f, 0.0f, 0, NA_SE_EN_LIKE_EAT },
    // Cast: stretch up and forward, mouth flares
    { 6, 12, RR_ANIM_HEIGHT | RR_ANIM_HEIGHT_STACK | RR_ANIM_ROT | RR_ANIM_BODY_SCALE | RR_ANIM_MOUTH_SCALE | RR_ANIM_NO_RAMP,
      120.0f, 0x700, 0, 0.8f, 0.0f, 1.5f, 0, 0.0f, 0.0f, 0.0f, 0, NA_SE_EN_LIKE_UNARI },
    // Settle back to neutral and return control to the wobble
    { 16, 0, RR_ANIM_HEIGHT | RR_ANIM_ROT | RR_ANIM_BODY_SCALE | RR_ANIM_MOUTH_SCALE | RR_ANIM_PHASE_VEL | RR_ANIM_RELEASE_ROT,
      0.0f, 0, 0, 1.0f, RR_NEUTRAL_TAPER, 0.85f, SEG_PHASE_VEL_DEFAULT, 0.0f, 0.0f, 0.0f, 0,
      0 },
};

static void EnRr_DebugTestHook(EnRr* this) {
    s32 test = CVarGetInteger("gCJH.EnRr.Test", 0);

    if (test == 0) {
        return;
    }
    this->debugTestLast = 0;

    switch (test) {
        case 1:
            EnRr_ReactStart(this, RR_REACT_JOLT, 18, 3, 0x1800, 0x4000, 0);
            break;
        case 2:
            EnRr_ReactStart(this, RR_REACT_JOLT, 16, 3, 0x2000, -0x4000, RR_REACT_F_HOLD);
            this->debugTestLast = -2; // release after the hold below
            break;
        case 3:
            EnRr_ReactStart(this, RR_REACT_SHUDDER, 14, 1, 0x1400, 0, 0);
            break;
        case 4:
            EnRr_ReactBulge(this, 0.0f, 1.0f, 0.12f, 0.35f, 40);
            break;
        case 5:
            EnRr_ReactBulge(this, 1.0f, 0.0f, 0.12f, 0.45f, 30);
            break;
        case 6:
            EnRr_SetPhaseMode(this, RR_PHASE_REVERSE, 90, RR_PHASE_CONSTANT, 0.0f, 0.0f);
            break;
        case 7:
            EnRr_SetPhaseMode(this, RR_PHASE_SINE, 120, RR_PHASE_CONSTANT, 12000.0f, 0.12f);
            break;
        case 8:
            EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 20, 4, 0.25f, 0, 0);
            break;
        case 9:
            EnRr_SegAnimPlay(this, sRrTestAnim, ARRAY_COUNT(sRrTestAnim));
            break;
    }
    CVarSetInteger("gCJH.EnRr.Test", 0);
}

// Releases the held stun jolt from test 2 after ~40 frames.
static void EnRr_DebugTestTick(EnRr* this) {
    static s16 sHoldFrames = 0;

    if (this->debugTestLast == -2) {
        if (++sHoldFrames >= 40) {
            EnRr_ReactRelease(this, RR_REACT_JOLT);
            sHoldFrames = 0;
            this->debugTestLast = 0;
        }
    }
}


void EnRr_InitBodySegments(EnRr* this, PlayState* play) {
    EnRrStruct* segment;
    s16 i;

    this->segMovePhase = 0;
    this->rotXRate = 368;
    this->rotZRate = 1024;
    EnRr_SetDefaultMotionParams(this, 100);

    for (i = 0; i < ARRAY_COUNT(this->bodySegs); i++) {
        segment = &this->bodySegs[i];
        segment->scale = 0.8f;
        segment->scaleTarget = 0.8f;
        segment->scaleMod = 0.0f;
        segment->rotTargetX = 0;
        segment->rotTargetY = 0;
        segment->rotTargetZ = 0;
    }
    this->bodySegs[0].scaleTarget = 1.0f;
    // Matches the old "phase - vel" crossing check on the first frame.
    this->prevSegMovePhase = (s16)(this->segMovePhase - this->segPhaseVel);
}

void EnRr_UpdateBodySegments(EnRr* this, PlayState* play) {
    EnRrStruct* segment;
    s16 i;
    s16 pulseIncrement = 0x10000 / this->bodySegCount;
    // Per-segment wobble phase step and size are authored for 4 segments; spread over the real count.
    u16 phaseDiffXIncrement = this->segWobblePhaseDiffX * 0x2000 * RR_REF_SEGS / this->bodySegCount;
    u16 phaseDiffZIncrement = this->segWobblePhaseDiffZ * 0x2000 * RR_REF_SEGS / this->bodySegCount;
    f32 wobblePerSeg = this->wobbleSize * RR_REF_SEGS / this->bodySegCount;
    f32 pulseStuffed = (EN_RR_IS_SMALL(this) && EN_RR_HOLDING(this)) ? RR_SMALL_STUFFED_PULSE
                       : (EN_RR_IS_GIANT(this) && EN_RR_HOLDING(this) && this->grabState == RR_GRAB_CHEW)
                           ? (RR_GIANT_PULSE / RR_CHEW_PULSE) // 0.15 -> 0.175
                                              : 1.0f;

    if (this->actionFunc != EnRr_Death) {
        for (i = 0; i <= this->bodySegCount; i++) {
            u16 phasePulse = this->segMovePhase + i * pulseIncrement;
            f32 pulseRadians = (phasePulse * (2.0f * M_PI)) / 65536.0f;

            u16 ySquish = this->segMovePhase + i * (pulseIncrement >> 1);
            f32 ySquishRadians = (ySquish * (2.0f * M_PI)) / 65536.0f;

            segment = &this->bodySegs[i];
            segment->scaleMod = sinf(pulseRadians) * this->pulseSize * pulseStuffed;
            segment->ySquishMod = sinf(ySquishRadians) * this->segScaleModY;
        }

        if (this->animOwnsRot) {
            // A SegAnim key owns the bend: wobble rides on top of the keyed base pose.
            for (i = 1; i <= this->bodySegCount; i++) {
                u16 phaseDiffX = this->segMovePhase + i * phaseDiffXIncrement;
                u16 phaseDiffZ = this->segMovePhase + i * phaseDiffZIncrement;
                f32 diffXRadians = (phaseDiffX * (2.0f * M_PI)) / 65536.0f;
                f32 diffZRadians = (phaseDiffZ * (2.0f * M_PI)) / 65536.0f;

                segment = &this->bodySegs[i];
                segment->rotTargetX = segment->rotBaseX + (s16)(sinf(diffXRadians) * wobblePerSeg);
                segment->rotTargetZ = segment->rotBaseZ + (s16)(cosf(diffZRadians) * wobblePerSeg);
            }
        } else if (this->actionFunc != EnRr_Reach && this->actionFunc != EnRr_ThrowPlayer &&
                   this->actionFunc != EnRr_ThrowRuto) {
            for (i = 1; i <= this->bodySegCount; i++) {
                u16 phaseDiffX = this->segMovePhase + i * phaseDiffXIncrement;
                u16 phaseDiffZ = this->segMovePhase + i * phaseDiffZIncrement;
                f32 diffXRadians = (phaseDiffX * (2.0f * M_PI)) / 65536.0f;
                f32 diffZRadians = (phaseDiffZ * (2.0f * M_PI)) / 65536.0f;

                segment = &this->bodySegs[i];
                segment->rotTargetX = sinf(diffXRadians) * wobblePerSeg;
                segment->rotTargetZ = cosf(diffZRadians) * wobblePerSeg;
            }
        }
    }

    EnRr_AdvancePhase(this);
}

// Dynamic proximity detection based on total body length and angle to player.
void EnRr_ReachDetect(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    f32 playerHeight = player->ageProperties->unk_30;
    s16 playerRadius = player->cylinder.dim.radius;
    f32 deltaX = this->actor.xzDistToPlayer;
    f32 deltaY = this->actor.yDistToPlayer;
    f32 scaleX = this->actor.scale.x;
    f32 scaleY = this->actor.scale.y;

    // ==========================================
    // 1. DYNAMIC ARC MATH (The Predictor)
    // ==========================================
    f32 velocityFactor = player->actor.velocity.y < -10.0f ? player->actor.velocity.y * 5.0f : 0.0f;
    f32 baseHeightOffset = scaleY * BASE_SEG_HEIGHT * 0.5f;

    f32 distXZ = CLAMP_MIN(deltaX - playerRadius, 1.0f);
    f32 yBias = CLAMP(deltaY / (f32)playerHeight, -1.0f, 1.0f);
    f32 targetFrac = 0.85f - (yBias * 0.3f);
    f32 targetY = deltaY + velocityFactor + ((f32)playerHeight * targetFrac) + baseHeightOffset;

    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) {
        targetY = -targetY;
    }

    // ==========================================
    // 2. LIMITS, CONDITIONS & LINE OF SIGHT
    // ==========================================
    // The ceiling's drop: the player straight below, further down than its body.
    f32 restRatio = EnRr_BodyRestLength(this) / (BASE_SEG_HEIGHT * (RR_REF_SEGS + 0.5f));
    bool isVertical = (distXZ < scaleX * 2000.0f + playerRadius) && (targetY > scaleY * 5000.0f * restRatio);

    Vec3f playerChest = player->actor.world.pos;
    playerChest.y += playerHeight; 

    Vec3f mouthPos = this->bodySphPos[3];
    mouthPos.y += EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? -15.0f : 15.0f;

    Vec3f hitPos;
    CollisionPoly* poly;
    s32 bgId;

    bool isLineOfSightBlocked =
        BgCheck_EntityLineTest1(&play->colCtx, &playerChest, &mouthPos, &hitPos, &poly, true, true, true, true, &bgId);

    // Reachable by the strike itself (EnRr_LungeCanReach), floor and ceiling alike. The old arc estimate above only
    // still decides isVertical for the ceiling's drop.
    f32 distRatio;
    bool mathematicallyReachable = EnRr_LungeCanReach(this, play, &distRatio) && !isLineOfSightBlocked;

    // ==========================================
    // 3. DYNAMIC DETECTION CONE
    // ==========================================
    // Close range (0%) = 120 degrees (0x6000). Max range (100%) = 60 degrees (0x2AAB).
    distRatio = CLAMP(distRatio, 0.0f, 1.0f);
    s16 dynamicCone = 0x6000 - (s16)(distRatio * (0x6000 - 0x2AAB));

    // ==========================================
    // 4. THE DETECTION LOGIC
    // ==========================================
    if ((this->phaseCycleCount == 0) && (this->reachCooldown == 0) && !(player->swallowed) &&
        (Player_GetMask(gPlayState) != PLAYER_MASK_SKULL)) {
        if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR && EnRr_PlayerFallingAbove(this, play)) {
            EnRr_SetupReachCatch(this, play);
        } else if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR) {
            // UPRIGHT (FLOOR)
            if (mathematicallyReachable && targetY > -(scaleY * 3500.0f + playerHeight) &&
                       Actor_IsFacingPlayer(&this->actor, dynamicCone)) {
                EnRr_SetupReach(this, play);
            } else if ((EN_RR_GET_MOVEMENT(this) == RR_MOVE_STAT) && (this->actor.yDistToWater > this->heightRef) &&
                       (deltaY < 400.0f) && (deltaY > this->heightRef) && (deltaX < scaleX * 10000.0f + playerRadius) &&
                       (player->actor.bgCheckFlags & 0x20)) {
                EnRr_SetupUnderwaterVacuum(this, play);
            }
        } else {
            // INVERTED (CEILING)
            // (Straight-up reach removed for now; a player falling onto a floor Like-Like gets the catch instead.)
            if (mathematicallyReachable && targetY > -(scaleY * 3500.0f + playerHeight) &&
                       Actor_IsFacingPlayer(&this->actor, dynamicCone)) {
                EnRr_SetupReach(this, play);
            } else if ((EN_RR_GET_MOVEMENT(this) == RR_MOVE_STAT) && (this->actor.yDistToWater > this->heightRef) &&
                       (deltaY > -(400.0f + playerHeight)) && (deltaY < -this->heightRef) &&
                       (deltaX < scaleX * 10000.0f + playerRadius) && (player->actor.bgCheckFlags & 0x20)) {
                EnRr_SetupUnderwaterVacuum(this, play);
            } else if (!mathematicallyReachable && isVertical) {
                // If the player is directly below the Like-Like but out of range, it will try and fall onto the player.
                this->fallTimer = 6;
            }
        }
    }
}

static f32 EnRr_ApproachRange(EnRr* this) {
    return (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? 500.0f : 350.0f) + this->actor.scale.y * 4500.0f;
}

static bool EnRr_PlayerInApproachRange(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    f32 range = EnRr_ApproachRange(this);

    return ((this->actor.xyzDistToPlayerSq < SQ(range)) || this->actor.isTargeted) && !(player->swallowed);
}

void EnRr_Approach(EnRr* this, PlayState* play) {
    this->actor.world.rot.y = this->actor.shape.rot.y;

    // Faces the player if in range. Fast enough to keep up with young Link walking around it.
    if (this->actor.xyzDistToPlayerSq < SQ(650.0f)) {
        Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 5, 0x400, 0x40);
    }

    if (EnRr_PlayerInApproachRange(this, play)) {
        // Only check to reach when in movement range.
        EnRr_ReachDetect(this, play);

        if (this->actionFunc == EnRr_Approach) {
            this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
            this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT;
            this->pulseSizeTarget = PULSE_SIZE_DEFAULT;
            // Now and then a strand of drool slips off the lip.
            if (Rand_ZeroOne() < RR_FX_DROOL_CHANCE) {
                EnRr_SpawnDribble(this, 1, RR_FX_DRIBBLE_SIZE * 0.8f, 14);
            }
        }
    } else if (this->retreat) {
        EnRr_SetupSwallowItem(this);
    } else {
        EnRr_SetupIdle(this);
    }
}

// ==========================================
// IDLE
// ==========================================
// Out of range: a slow pulse that is a little irregular. Each time the wave crosses over it re-rolls its speed
// and size.
void EnRr_SetupIdle(EnRr* this) {
    this->actionTimer = 0;
    this->segPhaseVelRate = 30;
    this->wobbleSizeRate = 40.0f;
    this->pulseSizeRate = 0.002f;
    this->wobbleSizeTarget = 700.0f;
    this->actionFunc = EnRr_Idle;
}

void EnRr_Idle(EnRr* this, PlayState* play) {
    this->actor.world.rot.y = this->actor.shape.rot.y;

    if (EnRr_PlayerInApproachRange(this, play)) {
        // Wake up: ease back to the approach rhythm.
        this->segPhaseVelRate = 120;
        this->wobbleSizeRate = WOBBLE_SIZE_DEFAULT / 12.0f;
        this->pulseSizeRate = PULSE_SIZE_DEFAULT / 12.0f;
        this->actionFunc = EnRr_Approach;
        EnRr_ReachDetect(this, play);
        return;
    }

    if ((this->prevSegMovePhase ^ this->segMovePhase) < 0) {
        this->segPhaseVelTarget = 1300 + (u16)(Rand_ZeroOne() * 900.0f);
        this->pulseSizeTarget = 0.05f + Rand_ZeroOne() * 0.05f;
    }
}

// Turns toward the player. Fast enough to follow a wide arc at range, slower when the player is close, so
// side-stepping right next to it works.
static void EnRr_ReachTrackYaw(EnRr* this, PlayState* play) {
    f32 ref = this->actor.scale.y * 12000.0f;
    f32 f = CLAMP(this->actor.xzDistToPlayer / ref, 0.35f, 1.0f);

    Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 3, (s16)(0x700 * f), 0x20);
    this->actor.world.rot.y = this->actor.shape.rot.y;
}

static bool EnRr_PlayerAtMouth(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f chest = player->actor.world.pos;
    // Nearly point blank: the player's chest has to be about at the mouth (was mouth radius x 1.2 + full radius).
    f32 r = this->mouthRadius * RR_EARLY_LUNGE_MOUTH + player->cylinder.dim.radius * RR_EARLY_LUNGE_PLAYER;

    chest.y += player->ageProperties->unk_30 * 0.5f;
    return Math_Vec3f_DistXYZ(&chest, &this->bodySphPos[3]) < r;
}

static bool EnRr_PlayerFallingAbove(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    f32 above = this->actor.yDistToPlayer;

    if ((player->actor.bgCheckFlags & 1) || player->actor.velocity.y >= 0.0f || player->swallowed) {
        return false;
    }
    if (above < this->actor.scale.y * 4000.0f) {
        return false;
    }
    // Catch cone widens a little with height.
    return this->actor.xzDistToPlayer < this->actor.scale.x * 2500.0f + player->cylinder.dim.radius + above * 0.25f;
}

// Reach shape, on top of the height targets just set (call right after a pose, before any bend solve):
// the bottom half squats to RR_REACH_BOTTOM_HEIGHT of its rest height, and `topLength` extra length goes onto the
// top half, growing toward the mouth (segment weights 1, 2, 3... above the midpoint). Re-times the height change
// over `frames`.
static void EnRr_ReachShape(EnRr* this, f32 topLength, s16 frames) {
    s16 n = this->bodySegCount;
    s16 half = n / 2;
    f32 wSum = 0.0f;
    f32 maxDiff = 0.0f;

    for (s16 i = half + 1; i <= n; i++) {
        wSum += i - half;
    }
    for (s16 i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        if (i <= half) {
            seg->heightTarget -= (1.0f - RR_REACH_BOTTOM_HEIGHT) * EnRr_SegRestHeight(this, i);
        } else if (wSum > 0.0f) {
            seg->heightTarget += topLength * (i - half) / wSum;
        }
        maxDiff = MAX(maxDiff, fabsf(seg->heightTarget - seg->height));
    }
    this->heightRate = MAX(maxDiff / MAX(frames, 1), 1.0f);
}

static void EnRr_ReachStartLunge(EnRr* this, PlayState* play) {
    s16 bodySegSum = (this->bodySegCount * (this->bodySegCount + 1)) / 2;
    f32 maxLength = (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) ? RR_LUNGE_LENGTH_ROAM : RR_LUNGE_LENGTH_STAT;
    f32 length = maxLength;
    s16 frames = (s16)CLAMP_MIN(RR_REACH_LUNGE_FRAMES * (this->actor.scale.y / BASE_SCALE_Y), 2.0f);
    f32 theta = 0.0f;
    bool straightUp = this->reachUp || this->catchMode;

    if (!straightUp) {
        // Same angle on every segment, graduated length, solved so the mouth lands on the target.
        EnRr_SolveLunge(this, play, maxLength, &theta, &length);
    }

    this->wobbleSize = 0.0f;
    this->wobbleSizeTarget = 0.0f;
    EnRr_SetPhaseMode(this, RR_PHASE_CONSTANT, 0, RR_PHASE_CONSTANT, 0.0f, 0.0f);
    EnRr_ReachPose(this, frames, length / RR_REF_SEG_SUM, true, 0, 0.75f, 1.5f, true, NA_SE_EN_DEKU_ATTACK);
    if (straightUp) {
        EnRr_ApplyBend(this, 0, frames, 0.0f, 1.0f);
    } else {
        EnRr_ApplyLungeBend(this, theta, frames); // the mouth straightens into line with the neck
        EnRr_StrikeStart(this, frames);           // staggered, eased; the mouth arrives last
    }
    this->lungeLean = (s32)(theta * EnRr_LungeBentSegs(this)); // total bend
    this->lungeLength = length;
    this->reachAngle = (s16)theta; // per segment, used by the grab's retract rates
    this->reachHeight = length / bodySegSum;
    this->reachState = RR_REACH_LUNGE;
    // Grab window runs until the mouth has arrived plus RR_LUNGE_GRAB_EXTRA (see EnRr_LungeCanGrab).
    this->actionTimer = (straightUp ? frames : EnRr_StrikeArriveFrames(this, frames)) + RR_TF(RR_REACH_LUNGE_HOLD);
}

// Overstretched at the end of the strike: it snaps back a little, mouth shut.
static void EnRr_ReachRubberband(EnRr* this) {
    EnRr_StrikeStop(this); // the step-to takes over from wherever the strike got to
    EnRr_ReachPose(this, RR_TF(RR_LUNGE_RUBBER_FRAMES), this->lungeLength * RR_LUNGE_RUBBER / RR_REF_SEG_SUM, true, 0, 0.8f,
                   RR_LUNGE_BITE_MOUTH, true, 0);
    EnRr_ApplyLungeBend(this, (f32)this->lungeLean / EnRr_LungeBentSegs(this), RR_TF(RR_LUNGE_RUBBER_FRAMES));
}

static void EnRr_ReachStartRetract(EnRr* this) {
    // Whips back toward standing, a little slower than the strike: the base comes up and leans back while the top
    // is still curled over; RECOVER then flicks the top up into the stance.
    EnRr_ReachPose(this, RR_TF(RR_REACH_RETRACT_FRAMES), -80.0f, false, 0, 0.85f, 0.8f, false, 0);
    EnRr_ApplyProfile(this, RR_TF(RR_REACH_RETRACT_FRAMES), RR_RETRACT_LEAN, 1.0f, RR_RETRACT_HOOK, 2.0f);
    EnRr_SpawnDribble(this, 3, RR_FX_DRIBBLE_SIZE, 10);
    this->reachState = RR_REACH_RETRACT;
    this->actionTimer = RR_TF(RR_REACH_RETRACT_FRAMES);
}

static void EnRr_ReachFinish(EnRr* this, PlayState* play) {
    EnRr_SegAnimStop(this, true);
    this->reachState = RR_REACH_NONE;
    this->catchMode = false;
    this->phaseCycleCount = RR_REACH_RETRY_STEPS;
    this->reachCooldown = 0;
    this->regrabTimer = 0;
    EnRr_SetDefaultMotionParams(this, 12.0f);
    for (s16 i = 1; i <= this->bodySegCount; i++) {
        this->bodySegs[i].rotTargetX = this->bodySegs[i].rotTargetZ = 0;
    }
    this->actionFunc = EnRr_Approach;
}

void EnRr_Reach(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    bool early = false;

    if (this->actionTimer > 0) {
        this->actionTimer--;
    }

    if (Player_GetMask(gPlayState) == PLAYER_MASK_SKULL && this->reachState < RR_REACH_LUNGE) {
        EnRr_ReachStartRetract(this);
    }

    // Before the lunge, getting right up to the mouth triggers it early.
    if (this->reachState >= RR_REACH_REEL && this->reachState <= RR_REACH_PREP && !player->swallowed) {
        early = EnRr_PlayerAtMouth(this, play);
    }

    switch (this->reachState) {
        case RR_REACH_REEL:
            EnRr_ReachTrackYaw(this, play);
            if (early) {
                EnRr_ReachStartLunge(this, play);
            } else if (this->actionTimer == 0) {
                // Cast: the mouth whips forward into the ? , pointed at the player, and overshoots a little.
                EnRr_ReachPose(this, RR_TF(RR_REACH_CAST_FRAMES), RR_CAST_HEIGHT, true, 0, 0.85f, 1.35f, true, 0);
                if (this->reachUp) {
                    this->castLean = this->castHook = 0;
                    EnRr_ApplyBend(this, 0, RR_TF(RR_REACH_CAST_FRAMES), 0.0f, 1.0f);
                } else {
                    this->castLean = -RR_CAST_LEAN;
                    this->castHook = EnRr_SolveCastHook(this, play, this->castLean);
                    EnRr_ApplyProfile(this, RR_TF(RR_REACH_CAST_FRAMES), (s32)(this->castLean * RR_CAST_WHIP),
                                      RR_CAST_LEAN_POW, (s32)(this->castHook * RR_CAST_WHIP), RR_CAST_HOOK_POW);
                }
                this->reachState = RR_REACH_CAST;
                this->actionTimer = RR_TF(RR_REACH_CAST_FRAMES);
            }
            break;

        case RR_REACH_CAST:
            EnRr_ReachTrackYaw(this, play);
            if (early) {
                EnRr_ReachStartLunge(this, play);
            } else if (this->actionTimer == 0) {
                // Settle out of the whip's overshoot into the ? itself.
                if (!this->reachUp) {
                    EnRr_ApplyProfile(this, RR_TF(RR_CAST_SETTLE_FRAMES), this->castLean, RR_CAST_LEAN_POW, this->castHook,
                                      RR_CAST_HOOK_POW);
                }
                this->reachState = RR_REACH_WAIT;
                this->actionTimer = RR_TF(RR_REACH_WAIT_FRAMES);
            }
            break;

        case RR_REACH_WAIT:
            EnRr_ReachTrackYaw(this, play);
            if (early) {
                EnRr_ReachStartLunge(this, play);
            } else if (this->actionTimer == 0) {
                // Prep, part 1: the curled top of the ? is drawn up and back, quickly at first, mouth tightening.
                // A reverse wave runs up the body.
                EnRr_ReachPose(this, RR_TF(RR_REACH_PULL_FRAMES), RR_PREP_OVER_HEIGHT * RR_PREP_PULL_SHARE / RR_REF_SEG_SUM,
                               true, 0, 0.95f, 0.8f, true, NA_SE_EN_LIKE_UNARI);
                EnRr_ReachShape(this, 0.0f, RR_TF(RR_REACH_PULL_FRAMES));
                if (!this->reachUp) {
                    f32 hookKeep = 1.0f + (RR_PREP_HOOK_KEEP - 1.0f) * RR_PREP_PULL_SHARE;
                    s32 lean = this->castLean + (s32)((-RR_PREP_LEAN - this->castLean) * RR_PREP_PULL_SHARE);

                    EnRr_ApplyProfile(this, RR_TF(RR_REACH_PULL_FRAMES), lean, RR_CAST_LEAN_POW,
                                      (s32)(this->castHook * hookKeep), RR_CAST_HOOK_POW);
                }
                EnRr_SetPhaseMode(this, RR_PHASE_REVERSE, RR_TF(RR_REACH_PREP_FRAMES), RR_PHASE_CONSTANT, 0.0f, 0.0f);
                this->segPhaseVel = this->segPhaseVelTarget = 6000;
                this->reachState = RR_REACH_PREP;
                this->actionTimer = RR_TF(RR_REACH_PREP_FRAMES);
            }
            break;

        case RR_REACH_PREP:
            EnRr_ReachTrackYaw(this, play);
            if (!early && this->actionTimer == RR_TF(RR_REACH_PREP_FRAMES) - RR_TF(RR_REACH_PULL_FRAMES)) {
                // Part 2: keeps drawing up and back, more slowly, the mouth opening to its widest.
                s16 overFrames = RR_TF(RR_REACH_PREP_FRAMES) - RR_TF(RR_REACH_PULL_FRAMES);

                EnRr_ReachPose(this, overFrames, RR_PREP_OVER_HEIGHT / RR_REF_SEG_SUM, true, 0, 0.95f,
                               RR_PREP_OVER_MOUTH, false, 0);
                EnRr_ReachShape(this, 0.0f, overFrames);
                if (!this->reachUp) {
                    EnRr_ApplyProfile(this, overFrames, -RR_PREP_LEAN, RR_CAST_LEAN_POW,
                                      (s32)(this->castHook * RR_PREP_HOOK_KEEP), RR_CAST_HOOK_POW);
                }
            }
            if (early || this->actionTimer == 0) {
                EnRr_ReachStartLunge(this, play);
            }
            break;

        case RR_REACH_LUNGE:
            // No turning during the strike. The mouth snaps shut over the last frames of the extension (the
            // falling-player catch keeps it open).
            if (!this->catchMode &&
                this->actionTimer == RR_TF(RR_REACH_LUNGE_HOLD) - RR_TF(RR_LUNGE_GRAB_EXTRA) + RR_TF(RR_LUNGE_BITE_FRAMES)) {
                EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];

                mouth->scaleTarget = RR_LUNGE_BITE_MOUTH;
                this->scaleRate2 = MAX(EnRr_RateTo(mouth->scale, mouth->scaleTarget, RR_TF(RR_LUNGE_BITE_FRAMES)), 0.001f);
            }
            if (!this->catchMode && this->actionTimer == RR_TF(RR_REACH_LUNGE_HOLD) - RR_TF(RR_LUNGE_GRAB_EXTRA)) {
                // Fully stretched with the mouth snapped shut: slime sprays out ahead and it rubberbands back from
                // overreaching.
                Vec3f fwd = { Math_SinS(this->actor.shape.rot.y), 0.4f, Math_CosS(this->actor.shape.rot.y) };

                EnRr_SpawnSpit(this, &fwd, RR_SLAM_SPRAY_COUNT, 3.0f, 2.5f, RR_FX_SPIT_SIZE * 0.8f);
                EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 10, 2, 0.1f, 0, 0);
                // The wave (fast through the prep and strike) eases off once it's fully stretched.
                this->segPhaseVelTarget = RR_LUNGE_END_WAVE_VEL;
                this->segPhaseVelRate = RR_LUNGE_END_WAVE_RATE;
                if (!this->reachUp) {
                    EnRr_ReachRubberband(this);
                }
            }
            if (this->actionTimer == 0) {
                EnRr_ReachStartRetract(this);
            }
            break;

        case RR_REACH_RETRACT:
            if (this->actionTimer == 0) {
                // Recover: stand back up to neutral, wave settles back in.
                EnRr_ReachPose(this, RR_TF(RR_REACH_RECOVER_FRAMES), 0.0f, false, 0, 1.0f, 0.85f, false, 0);
                this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
                this->segPhaseVelRate = 200;
                this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT;
                this->wobbleSizeRate = WOBBLE_SIZE_DEFAULT / RR_TF(RR_REACH_RECOVER_FRAMES);
                this->reachState = RR_REACH_RECOVER;
                this->actionTimer = RR_TF(RR_REACH_RECOVER_FRAMES);
            }
            break;

        case RR_REACH_RECOVER:
            if (this->actionTimer == 0) {
                EnRr_ReachFinish(this, play);
            }
            break;

        case RR_REACH_CATCH: {
            f32 reach = ((EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) ? RR_LUNGE_LENGTH_ROAM : RR_LUNGE_LENGTH_STAT) *
                        this->actor.scale.y * 0.8f;
            f32 gap = player->actor.world.pos.y - this->bodySphPos[3].y;

            if (!EnRr_PlayerFallingAbove(this, play) || this->actionTimer == 0) {
                EnRr_ReachStartRetract(this);
            } else if (gap < reach) {
                EnRr_ReachStartLunge(this, play);
            }
            break;
        }

        default:
            EnRr_ReachFinish(this, play);
            break;
    }
}

void Math3D_Vec3fNormalize(Vec3f* v) {
    float magSq = (v->x * v->x) + (v->y * v->y) + (v->z * v->z);

    if (magSq > 0.0f) {
        float invMag = 1.0f / sqrtf(magSq);
        v->x *= invMag;
        v->y *= invMag;
        v->z *= invMag;
    }
}

void EnRr_UnderwaterVacuum(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    f32 invScaleY = 1.0f / this->actor.scale.y;
    Math_SmoothStepToS(&this->actor.shape.rot.y, this->actor.yawTowardsPlayer, 4, (s16)(5.0f * invScaleY),
                       (s16)(2.5f * invScaleY));
    this->actor.world.rot.y = this->actor.shape.rot.y;

    Vec3f playerTargetPos = player->actor.world.pos;
    playerTargetPos.y += player->ageProperties->unk_30 * 0.5f;

    Vec3f mouthTargetPos = this->bodySphPos[3];

    Vec3f diff;
    Math_Vec3f_Diff(&mouthTargetPos, &playerTargetPos, &diff);

    f32 distSq = SQ(diff.x) + SQ(diff.y) + SQ(diff.z);

    float maxDistSq = SQ(400.0f);

    if ((player->actor.bgCheckFlags & 0x20) && (distSq < maxDistSq)) {
        f32 dist = sqrtf(distSq);

        // Normalize direction
        Math3D_Vec3fNormalize(&diff);

        // Stronger pull when closer
        f32 strengthMod = 0.225f;
        f32 pullRatio = 1.0f - (distSq / maxDistSq); // 1.0 when close, 0.0 at max range
        f32 suctionStrength = pullRatio * 30.0f * strengthMod;

        f32 yMod = EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR ? 0.3f : 0.25f;

        // Apply force toward mouth
        player->actor.world.pos.x += diff.x * suctionStrength;
        player->actor.velocity.y += diff.y * suctionStrength * yMod;
        player->actor.world.pos.z += diff.z * suctionStrength;
    }

    // Calculate the phase crossing locally
    s16 oldPhase = (s16)this->prevSegMovePhase;
    s16 currentPhase = (s16)this->segMovePhase;

    // Fire audio and dust exactly when the visual geometry hits a peak/valley!
    if ((oldPhase ^ currentPhase) < 0) {
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_PL_MOVE_BUBBLE, this->pitchScale);
        Actor_SpawnFloorDustRing(play, &this->actor, &this->actor.world.pos, this->cylinder.dim.radius * 0.8f, 8, 5.0f,
                                 250, 10, 1);
        if (this->phaseCycleCount % 2 == 0) {
            Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_OCTAROCK_BUBLE, this->pitchScale);
        }
    }

    if (this->phaseCycleCount == 0) {
        EnRr_SetupNeutral(this, play);
    }
}

Vec3f EnRr_SampleTrackLinear(Vec3f* track, f32 t) {
    Vec3f pos;
    
    // Safely extrapolate below the stomach to prevent singularities
    if (t <= 0.0f) {
        f32 over = 0.0f - t;
        pos.x = track[0].x + (track[0].x - track[1].x) * over;
        pos.y = track[0].y + (track[0].y - track[1].y) * over;
        pos.z = track[0].z + (track[0].z - track[1].z) * over;
        return pos;
    }
    
    // Safely extrapolate above the mouth
    if (t >= 4.0f) {
        f32 over = t - 4.0f; 
        pos.x = track[4].x + (track[4].x - track[3].x) * over;
        pos.y = track[4].y + (track[4].y - track[3].y) * over;
        pos.z = track[4].z + (track[4].z - track[3].z) * over;
        return pos;
    }

    int idx = (int)t;
    f32 localT = t - (f32)idx;
    
    pos.x = F32_LERPIMP(track[idx].x, track[idx+1].x, localT);
    pos.y = F32_LERPIMP(track[idx].y, track[idx+1].y, localT);
    pos.z = F32_LERPIMP(track[idx].z, track[idx+1].z, localT);
    
    return pos;
}

// All of the following helper functions below are for GrabPlayer.

// Breakfree: wiggles only count during the chew. Each one makes a small bump in the body and needs
// RR_STRUGGLE_RECOVERY frames before the next counts. RR_STRUGGLE_INPUTS wiggles force a throw. Breaking free
// doesn't save your item (the steal happens at release regardless); it only saves you the remaining chews.
void EnRr_GrabStruggleHandler(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    bool input = player->av2.actionVar2 > 0;

    player->av2.actionVar2 = 0; // inputs outside the chew are thrown away

    if (this->struggleIdle > 0) {
        this->struggleIdle--; // recovering from the last bump
    }
    if (!input || this->grabState != RR_GRAB_CHEW || this->struggleIdle > 0) {
        return;
    }

    // Two broad, soft presses around the player's upper and lower body, a little uneven each time, plus a slight
    // give of the whole body away from the push and a couple of drops from the mouth. All of it runs on top of the
    // chew, which carries on regardless.
    f32 half = CLAMP(this->grabTSize, 0.05f, 0.5f);
    f32 mid = this->stomachBulgePos;
    f32 width = half * RR_STRUGGLE_WIDTH;
    s32 k;

    for (k = 0; k < 2; k++) {
        f32 side = (k == 0) ? 1.0f : -1.0f;
        f32 pos = CLAMP(mid + side * half * RR_STRUGGLE_SPREAD * (0.8f + Rand_ZeroOne() * 0.4f), 0.05f, 0.95f);
        f32 amp = RR_STRUGGLE_AMP * (0.75f + Rand_ZeroOne() * 0.5f);
        s32 idx = EnRr_ReactBulge(this, pos, pos, width, amp, RR_TF(RR_STRUGGLE_FRAMES));

        this->reactions[idx].attack = RR_STRUGGLE_ATTACK;
    }
    EnRr_ReactStart(this, RR_REACT_JOLT, RR_TF(RR_STRUGGLE_FRAMES), RR_STRUGGLE_ATTACK,
                    RR_STRUGGLE_JOLT * (0.75f + Rand_ZeroOne() * 0.5f), (s16)(Rand_ZeroOne() * 0x10000), 0);
    EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, RR_TF(RR_STRUGGLE_FRAMES), RR_STRUGGLE_ATTACK, RR_STRUGGLE_PULSE, 0, 0);
    EnRr_SpawnSpitUp(this, RR_STRUGGLE_SPIT, 1.8f, 0.9f, RR_FX_SPIT_SIZE * 0.75f);

    this->struggleCounter++;
    this->struggleIdle = RR_STRUGGLE_RECOVERY;
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_PL_BODY_BOUND, this->pitchScale);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_PL_MOVE_BUBBLE, this->pitchScale);
}

#define RR_GRAB_LEGS_OUT 0.4f    // caught: share of the player's height still sticking out of the mouth (was 0.6)
#define RR_GRAB_HIDE_FRAMES 4    // frames of sliding in before the player is hidden

static void EnRr_MouthBasis(EnRr* this, Vec3f* n, Vec3f* u, Vec3f* v);

// Caught, still visible: head-first into the mouth. The player's up axis points into the body (against the mouth's
// outward normal) and their feet stick out of it, following the swallow point (`center`) in as it slides. Once
// they've slid in for RR_GRAB_HIDE_FRAMES they're hidden for the rest of the grab.
static void EnRr_GrabSlideCount(EnRr* this, Player* player) {
    if (EN_RR_SMALL_ADULT(this)) {
        return; // he never fits: he stays visible, legs out, until he's spat out
    }
    if (this->swallowOffset < 0.999f) {
        this->grabSlideFrames++;
    }
    if (this->grabSlideFrames >= RR_GRAB_HIDE_FRAMES) {
        this->hidePlayer = true;
        player->stateFlags2 |= PLAYER_STATE2_DISABLE_DRAW;
        player->actor.shape.rot.x = player->actor.world.rot.x = 0;
        player->actor.shape.rot.z = player->actor.world.rot.z = 0;
    }
}

static void EnRr_GrabHeadFirst(EnRr* this, Player* player, Vec3f* center, f32 fullHeight) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    f32 out = fullHeight * (EN_RR_SMALL_ADULT(this) ? RR_SMALL_ADULT_LEGS_OUT : RR_GRAB_LEGS_OUT);

    EnRr_MouthBasis(this, &n, &u, &v);
    player->actor.world.pos.x = center->x + n.x * out;
    player->actor.world.pos.y = center->y + n.y * out;
    player->actor.world.pos.z = center->z + n.z * out;
    // Yaw locked from the catch on: the Like-Like's facing, turned around if he was facing it (EnRr_GrabFacingYaw).
    // Only the mouth's forward/back tilt in that yaw's plane pitches him head-first into it; its side rocks, twists
    // and the rest of the chew's motion don't turn or roll him. Drawn with Ry(yaw) . Rx(pitch), up is
    // (sin pitch sin yaw, cos pitch, sin pitch cos yaw): pitch = the angle of -n in that plane.
    {
        s16 yaw = EnRr_GrabFacingYaw(this);
        f32 fwd = -n.x * Math_SinS(yaw) - n.z * Math_CosS(yaw); // -n along his forward

        player->actor.shape.rot.y = yaw;
        player->actor.shape.rot.x = (s16)(atan2f(fwd, -n.y) * (32768.0f / (f32)M_PI));
        player->actor.shape.rot.z = 0;
    }
    player->actor.world.rot = player->actor.shape.rot;
}

static void EnRr_PoseNow(EnRr* this, PlayState* play);
static f32 EnRr_SmallAdultMouthScale(EnRr* this, Player* player);

// End of the update, once the body has moved for this frame: re-pose it and put the caught (still visible) player
// on the mouth as it will be drawn, so they don't trail it by a frame.
static void EnRr_GrabPlaceHeadFirst(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f track[5];

    // Adult Link in a small one stays like this through the throw too, until he's let go.
    bool legsOut = EN_RR_SMALL_ADULT(this) && this->actionFunc == EnRr_ThrowPlayer &&
                   player->actor.parent == &this->actor;

    if ((this->actionFunc != EnRr_GrabPlayer && !legsOut) || this->hidePlayer) {
        return;
    }
    if (EN_RR_SMALL_ADULT(this)) {
        EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];

        mouth->scale = MAX(mouth->scale, EnRr_SmallAdultMouthScale(this, player));
    }
    EnRr_PoseNow(this, play);
    track[0] = this->actor.world.pos;
    track[1] = this->bodySphPos[0];
    track[2] = this->bodySphPos[1];
    track[3] = this->bodySphPos[2];
    track[4] = this->bodySphPos[3];
    {
        // He doesn't slide in: always from the mouth.
        Vec3f center = EN_RR_SMALL_ADULT(this) ? this->bodySphPos[3]
                                                : EnRr_SampleTrackLinear(track, this->swallowOffset * 4.0f);

        EnRr_GrabHeadFirst(this, player, &center, player->ageProperties->unk_30);
    }
}

void EnRr_GrabPlayerPositionHandler(EnRr* this, PlayState* play) {
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];
    Player* player = GET_PLAYER(play);
    player->actor.velocity.y = 0.0f;
    f32 playerHeight = player->ageProperties->unk_30 * 0.5f;

    // ==========================================
    // 1. THE LINEAR TRACK
    // ==========================================
    Vec3f track[5];
    track[0] = this->actor.world.pos; 
    track[1] = this->bodySphPos[0];
    track[2] = this->bodySphPos[1];
    track[3] = this->bodySphPos[2];
    track[4] = this->bodySphPos[3];

    // ==========================================
    // 2. DYNAMIC TRACK SIZING
    // ==========================================
    f32 spineLength = 0.0f; 
    for (int i = 0; i < 4; i++) {
        spineLength += Math_Vec3f_DistXYZ(&track[i], &track[i + 1]);
    }
    spineLength = CLAMP_MIN(spineLength, 10.0f); // Failsafe

    // Calculate Link's height as a percentage of the entire track (0.0 to 1.0)
    f32 linkTSize = playerHeight / spineLength; 
    linkTSize = CLAMP_MAX(linkTSize, 1.0f); 

    // Ceiling types stop early so his head doesn't clip. Floor types go all the way to 0.0.
    f32 offsetTarget = EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? linkTSize : 0.0f;
    
    // Reduce the starting point by Link's quarter-height
    f32 offsetStart = 1.0f; 
    f32 totalDistance = offsetStart - offsetTarget;

    // ==========================================
    // 3. TIMING & PROGRESS
    // ==========================================
    // Dynamically scale the divisor so shorter distances take the exact same amount of time.
    f32 dropDivisor = 327680.0f * (1.0f / totalDistance);
    f32 baseDropSpeed = ((f32)this->segPhaseVel / dropDivisor) *
                        (EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN ? 1.4f : 1.0f);

    // Pause the swallow track if it reached up and hasn't finished retracting.
    bool isRetracting = (this->reachUp && mouthSegment->height > 500.0f);

    // GrabPlayer drives swallowOffset itself (Phase 4c); other callers keep the old automatic slide.
    if (!isRetracting && this->actionFunc != EnRr_GrabPlayer) {
        this->swallowOffset -= baseDropSpeed * (1.0f + Math_SinS(this->segMovePhase));
    }

    this->swallowOffset = CLAMP(this->swallowOffset, offsetTarget, offsetStart);

    // grabProgress smoothly maps from 0.0 (Mouth) to 1.0 (Stomach)
    f32 grabProgress = (offsetStart - this->swallowOffset) / totalDistance;
    grabProgress = CLAMP(grabProgress, 0.0f, 1.0f);

    // ==========================================
    // 4. POSITION ASSIGNMENT
    // ==========================================
    // Safely map directly onto the 4-segment track
    f32 exactSeg = this->swallowOffset * 4.0f;
    Vec3f centerPos = EnRr_SampleTrackLinear(track, exactSeg);

    // Add the gentle stomach bob directly to his absolute position
    centerPos.y += Math_SinS(this->segMovePhase) * grabProgress;
    
    player->actor.world.pos.x = centerPos.x;
    player->actor.world.pos.z = centerPos.z;
    
    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) {
        // Ceiling: Offset downward by Link's full height to hang below the track
        player->actor.world.pos.y = centerPos.y - playerHeight;
    } else {
        // Never below its base (the floor): at the bottom of the swallow the stomach bob dipped him up to a unit under
        // the ground, Player's own floor check popped him back up before the next frame, and the camera saw him
        // jitter between the two.
        player->actor.world.pos.y = MAX(centerPos.y, this->actor.world.pos.y);
    }
    if (!this->hidePlayer && this->actionFunc == EnRr_GrabPlayer) {
        EnRr_GrabSlideCount(this, player); // placed head-first at the end of the update (EnRr_GrabPlaceHeadFirst)
    }

    // ==========================================
    // 5. LIMB LOCKING
    // ==========================================
    f32 squeezeT = (1.0f - this->swallowOffset) / 0.2f;
    squeezeT = CLAMP(squeezeT, 0.0f, 1.0f);

    if (squeezeT > 0.0f) {
        // Straighten the upper legs completely
        u8 straightLimbs[] = {
            PLAYER_LIMB_L_THIGH,
            PLAYER_LIMB_R_THIGH,
        };

        for (int i = 0; i < ARRAY_COUNT(straightLimbs); i++) {
            u8 limb = straightLimbs[i];
            player->skelAnime.jointTable[limb].x -= (s16)(player->skelAnime.jointTable[limb].x * squeezeT);
            player->skelAnime.jointTable[limb].y -= (s16)(player->skelAnime.jointTable[limb].y * squeezeT);
            player->skelAnime.jointTable[limb].z -= (s16)(player->skelAnime.jointTable[limb].z * squeezeT);
        }
    }
}

void EnRr_AddStolenShield(u8 itemId) {
    if (gSaveContext.inventory.eatenShield == EQUIP_VALUE_SHIELD_MIRROR) {
        gSaveContext.inventory.eatenShield = itemId;
    }
    return;
}

void EnRr_AddStolenBottle(u8 itemId) {
    s16 i;
    for (i = 0; i < ARRAY_COUNT(gSaveContext.inventory.eatenBottles); i++) {
        if (gSaveContext.inventory.eatenBottles[i] != ITEM_BOTTLE) {
            gSaveContext.inventory.eatenBottles[i] = ITEM_BOTTLE;
            break;
        }
    }
}

void EnRr_AddStolenItem(u8 itemId) {
    s16 i;
    for (i = 0; i < ARRAY_COUNT(gSaveContext.inventory.eatenItems); i++) {
        if (gSaveContext.inventory.eatenItems[i] == 0) {
            gSaveContext.inventory.eatenItems[i] = itemId;
            return;
        }
    }
}

// ------------------------------------------
// Steal (single priority list)
// ------------------------------------------
static bool EnRr_FindRandomBottle(u8* outSlot, u8* outItem) {
    u8 slots[4];
    u8 count = 0;

    for (u8 slot = SLOT_BOTTLE_1; slot <= SLOT_BOTTLE_4; slot++) {
        u8 item = gSaveContext.inventory.items[slot];
        if ((item >= ITEM_BOTTLE && item <= ITEM_POE) && (item != ITEM_LETTER_RUTO) && (item != ITEM_BLUE_FIRE) &&
            (item != ITEM_BIG_POE)) {
            slots[count++] = slot;
        }
    }
    if (count == 0) {
        return false;
    }
    *outSlot = slots[(u8)(Rand_ZeroOne() * count) % count];
    *outItem = gSaveContext.inventory.items[*outSlot];
    return true;
}

// The item the player had in hand when grabbed, if it is one a Like Like can steal.
static bool EnRr_FindHeldStealable(EnRr* this, u8* outSlot, u8* outItem) {
    static const u8 sSlots[] = { SLOT_HOOKSHOT, SLOT_BOOMERANG, SLOT_LENS, SLOT_HAMMER };

    if (this->grabHeldItem == ITEM_NONE) {
        return false;
    }
    for (u32 i = 0; i < ARRAY_COUNT(sSlots); i++) {
        u8 item = gSaveContext.inventory.items[sSlots[i]];

        if (item != ITEM_NONE && item == this->grabHeldItem &&
            ((LINK_IS_ADULT && (item == ITEM_HOOKSHOT || item == ITEM_LONGSHOT || item == ITEM_HAMMER)) ||
             (LINK_IS_CHILD && item == ITEM_BOOMERANG) || item == ITEM_LENS)) {
            *outSlot = sSlots[i];
            *outItem = item;
            return true;
        }
    }
    return false;
}

static bool EnRr_CanSteal(EnRr* this, u8 kind, u8* slot, u8* item) {
    switch (kind) {
        case RR_STEAL_SHIELD:
            return this->eatenShield == 0 && CUR_EQUIP_VALUE(EQUIP_TYPE_SHIELD) != EQUIP_VALUE_SHIELD_NONE;
        case RR_STEAL_HELD:
            return this->eatenItem == 0 && EnRr_FindHeldStealable(this, slot, item);
        case RR_STEAL_TUNIC:
            return this->eatenTunic == 0 && CUR_EQUIP_VALUE(EQUIP_TYPE_TUNIC) != EQUIP_VALUE_TUNIC_NONE;
        case RR_STEAL_BOOTS:
            // A small one can't get adult Link's feet in: they hang out of its mouth.
            return this->eatenBoots == 0 && CUR_EQUIP_VALUE(EQUIP_TYPE_BOOTS) != EQUIP_VALUE_BOOTS_KOKIRI &&
                   !EN_RR_SMALL_ADULT(this);
        case RR_STEAL_BOTTLE:
            return this->eatenBottle == 0 && EnRr_FindRandomBottle(slot, item);
    }
    return false;
}

static bool EnRr_HasSomethingToSteal(EnRr* this) {
    u8 slot;
    u8 item;

    for (u32 i = 0; i < ARRAY_COUNT(sRrStealPriority); i++) {
        if (EnRr_CanSteal(this, sRrStealPriority[i], &slot, &item)) {
            return true;
        }
    }
    return false;
}

// Takes the first thing on the priority list. Returns true if something was taken.
static bool EnRr_StealNext(EnRr* this, PlayState* play) {
    u8 slot = 0;
    u8 item = ITEM_NONE;

    for (u32 i = 0; i < ARRAY_COUNT(sRrStealPriority); i++) {
        u8 kind = sRrStealPriority[i];

        if (!EnRr_CanSteal(this, kind, &slot, &item)) {
            continue;
        }
        switch (kind) {
            case RR_STEAL_SHIELD:
                this->eatenShield = CUR_EQUIP_VALUE(EQUIP_TYPE_SHIELD);
                this->heldItem = EQUIP_TYPE_SHIELD;
                EnRr_AddStolenShield(this->eatenShield);
                Inventory_DeleteEquipment(play, EQUIP_TYPE_SHIELD); // returns the equip value, not the category
                this->msgEaten = EQUIP_TYPE_SHIELD;
                break;
            case RR_STEAL_HELD:
                this->eatenItem = item;
                EnRr_AddStolenItem(this->eatenItem);
                this->msgEaten = this->heldItem = 5;
                Inventory_DeleteItem(item, slot);
                break;
            case RR_STEAL_TUNIC:
                this->eatenTunic = CUR_EQUIP_VALUE(EQUIP_TYPE_TUNIC);
                Inventory_DeleteEquipment(play, EQUIP_TYPE_TUNIC);
                this->msgEaten = this->heldItem = EQUIP_TYPE_TUNIC;
                break;
            case RR_STEAL_BOOTS:
                this->eatenBoots = CUR_EQUIP_VALUE(EQUIP_TYPE_BOOTS);
                this->heldItem = EQUIP_TYPE_BOOTS;
                Inventory_DeleteEquipment(play, EQUIP_TYPE_BOOTS);
                this->msgEaten = EQUIP_TYPE_BOOTS;
                break;
            case RR_STEAL_BOTTLE:
                this->eatenBottle = item;
                this->msgEaten = this->heldItem = 4;
                EnRr_AddStolenBottle(this->eatenBottle);
                Inventory_DeleteItem(item, slot);
                break;
        }
        // No damage here: this runs at the throw, and the chews already dealt it (16 x 4 = 64 for a steal).
        this->retreat = true;
        Audio_StopSfxById(NA_SE_EN_BIRI_BUBLE);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EV_WATER_BUBBLE, this->pitchScale);
        return true;
    }
    return false;
}

// ------------------------------------------
// Chew
// ------------------------------------------
// Chewing shape: the mouth clamps tight and the body swells out like a pot, from the neck down to the segment
// above the base. The base (segment 0) is the root and never changes, which sells the size difference.
// Profile over the body (0 = base, 1 = mouth): broad and flat-sided, widest a little below the middle, with
// rounded shoulders tucking in under the mouth.
static f32 EnRr_ChewProfile(f32 f) {
    f32 g = sinf((f32)M_PI * powf(CLAMP(f, 0.0f, 1.0f), 0.85f));

    return sqrtf(CLAMP_MIN(g, 0.0f));
}

// Sets this frame's chew shape directly. The chew is driven frame by frame along a curve, so the targets are
// snapped (huge rates) rather than eased.
static void EnRr_ChewShape(EnRr* this, f32 heightRef, f32 arcAmp, f32 mouthScale) {
    s16 n = this->bodySegCount;

    this->chewMotion = fabsf(heightRef - this->chewHeightPrev);
    this->chewHeightPrev = heightRef;

    for (s16 i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        seg->heightTarget = heightRef * RR_REF_SEGS / n;
        if (i < n) {
            seg->scaleTarget = 1.0f + arcAmp * EnRr_ChewProfile((f32)i / (f32)n);
        }
    }
    this->bodySegs[n].scaleTarget = mouthScale;
    this->heightRate = 100.0f;
    this->scaleRate1 = this->scaleRate2 = 5.0f;
    this->segMoveRate = 1.0f;
}

// One chew is a ball bounce. Frames 0..SQUASH-1: it hits bottom, squashes and springs back. The rest: airtime on
// a parabola, so it leaves fast, lingers around the peak, then drops back for the next impact.
// The chew's shape at frame k of a chew.
static void EnRr_ChewPoseAt(EnRr* this, s16 k, f32* outHeight, f32* outArc, f32* outMouth) {
    f32 height;
    f32 arc;
    f32 mouth;

    if (k < RR_SQUASH_FRAMES(this)) {
        // sin^2 rather than sin: it eases into the squash from the landing instead of dropping straight to ~half depth.
        f32 sq = SQ(sinf((f32)M_PI * (k + 1) / (RR_SQUASH_FRAMES(this) + 1)));

        height = RR_CHEW_SQUASH_HEIGHT * sq;
        arc = RR_CHEW_ARC_BOUNCE + (RR_CHEW_ARC_COMPRESS - RR_CHEW_ARC_BOUNCE) * sq;
        mouth = RR_CHEW_MOUTH_SCALE + (RR_CHEW_MOUTH_COMPRESS - RR_CHEW_MOUTH_SCALE) * sq;
    } else {
        f32 u = (f32)(k - RR_SQUASH_FRAMES(this) + 1) / (RR_CHEW_FRAMES(this) - RR_SQUASH_FRAMES(this));
        f32 air = 4.0f * u * (1.0f - u);

        height = RR_CHEW_PEAK_HEIGHT * air;
        arc = RR_CHEW_ARC_BOUNCE * (1.0f - RR_CHEW_ARC_PEAK_SLIM * air);
        mouth = RR_CHEW_MOUTH_SCALE + (RR_CHEW_MOUTH_BOUNCE - RR_CHEW_MOUTH_SCALE) * air;
    }
    *outHeight = height;
    *outArc = arc;
    *outMouth = mouth;
}

static void EnRr_GrabChewFrame(EnRr* this, s16 k) {
    f32 height;
    f32 arc;
    f32 mouth;

    EnRr_ChewPoseAt(this, k, &height, &arc, &mouth);
    EnRr_ChewShape(this, height, arc, mouth);

    if (k == 0 && this->chewRamp >= 1.0f) {
        // Impact: lock the wave to the bounce. With one cycle per chew this only corrects rounding drift after
        // the first chew, so it doesn't visibly jump. (chewRamp is set after the first chew's first frame.)
        this->segMovePhase = RR_CHEW_WAVE_SYNC;
        this->prevSegMovePhase = (s16)(RR_CHEW_WAVE_SYNC - RR_CHEW_WAVE_VEL);
    }
    this->chewRamp = 1.0f;
}

// RR_GRAB_TO_CHEW: blends the settle pose into the first chew's first frame.
static void EnRr_GrabToChewFrame(EnRr* this) {
    f32 u = 1.0f - (f32)this->actionTimer / RR_TF(RR_GRAB_TO_CHEW_FRAMES);
    f32 e = u * u * (3.0f - 2.0f * u);
    f32 height;
    f32 arc;
    f32 mouth;

    EnRr_ChewPoseAt(this, 0, &height, &arc, &mouth);
    EnRr_ChewShape(this, this->chewHeightStart + (height - this->chewHeightStart) * e, arc * e,
                   this->chewMouthStart + (mouth - this->chewMouthStart) * e);
}

// Giant: one of the extra hits as it grinds down through the compress (the impact deals the first).
static void EnRr_GiantChewHit(EnRr* this, PlayState* play) {
    if (this->grabRuto) {
        return;
    }
    play->damagePlayer(play, -RR_GIANT_CHEW_DAMAGE);
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP * 1.45f; // keeps the bulge squeezed
    EnRr_SpawnSpitUp(this, 2, 2.0f, 0.9f, RR_FX_SPIT_SIZE * 0.7f);
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_PL_BODY_BOUND, this->pitchScale);
}

// Impact: start of each chew.
static void EnRr_GrabChewCompress(EnRr* this, PlayState* play) {
    // Rock: lean to alternating sides with a little randomness, plus a slight twist, peaking at the top of the
    // bounce (attack = half a chew) and back by the next impact.
    {
        s16 side = (this->chewRockSign >= 0) ? 0x4000 : -0x4000;
        s16 dir = side + (s16)Rand_CenteredFloat(RR_CHEW_ROCK_JITTER);
        f32 rock = RR_CHEW_ROCK_AMP * (0.75f + Rand_ZeroOne() * 0.5f);
        f32 twist = RR_CHEW_TWIST_AMP * (0.5f + Rand_ZeroOne() * 0.5f) * ((Rand_ZeroOne() < 0.5f) ? -1.0f : 1.0f);

        this->chewRockSign = (this->chewRockSign >= 0) ? -1 : 1;
        EnRr_ReactStart(this, RR_REACT_JOLT, RR_CHEW_FRAMES(this), RR_CHEW_FRAMES(this) / 2, rock, dir, 0);
        EnRr_ReactStart(this, RR_REACT_JOLT, RR_CHEW_FRAMES(this), RR_CHEW_FRAMES(this) / 2, twist, 0, RR_REACT_F_TWIST);
    }

    // Always the steal chew's sound, whether or not there's something to steal.
    Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_UNARI, this->pitchScale);
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP * 1.45f;

    // Slime squeezes out of the mouth on each impact: a short spray and a drip or two down the lip.
    EnRr_SpawnSpitUp(this, this->stealMode ? 4 : 3, 2.6f, 1.0f, RR_FX_SPIT_SIZE * 0.8f);
    EnRr_SpawnDribble(this, this->stealMode ? 2 : 1, RR_FX_DRIBBLE_SIZE, 8);

    this->soundEatCounter++;
    if (this->throwStrength < 5 && this->soundEatCounter % 3 == 0) {
        this->throwStrength++;
    }
    if (this->grabRuto) {
        return; // the rest (damage, slime, drain) is for the player
    }

    play->damagePlayer(play, -(EN_RR_IS_SMALL(this)   ? RR_SMALL_CHEW_DAMAGE
                               : EN_RR_IS_GIANT(this) ? RR_GIANT_CHEW_DAMAGE
                                                      : RR_GRAB_CHEW_DAMAGE));
    this->slimeCounter += EN_RR_IS_SMALL(this) ? RR_SMALL_CHEW_SLIME : RR_GRAB_CHEW_SLIME;

    // Drain types take their cut on every chew.
    if (EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN) {
        s16 filterFrames = RR_CHEW_FRAMES(this);

        if (EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_LIFE) {
            this->stolenLife++;
            if (this->stolenLife == 4) {
                if (this->maximumHealth < 12 && this->actor.colChkInfo.health == this->maximumHealth) {
                    this->maximumHealth++;
                }
                if (this->actor.colChkInfo.health < this->maximumHealth) {
                    this->actor.colChkInfo.health++;
                }
                this->stolenLife = 0;
                play->damagePlayer(play, -8);
                Audio_PlayActorSound2(&this->actor, NA_SE_SY_HP_RECOVER);
                Actor_SetColorFilter(&this->actor, 0x4000, 98, 0, filterFrames);
            }
        } else if (EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_MAGIC) {
            Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_SY_GLASSMODE_ON, this->pitchScale);
            if (gSaveContext.magic != 0 && !(Flags_GetRandomizerInf(RAND_INF_HAS_INFINITE_MAGIC_METER))) {
                gSaveContext.magic = CLAMP_MIN(gSaveContext.magic - 2, 0);
                gSaveContext.magicTarget = gSaveContext.magic;
                Actor_SetColorFilter(&this->actor, 0x0000, 98, 0, filterFrames);
            }
        }
    }
}

// Lift-off: leaves the ground for the airtime.
static void EnRr_GrabChewBounce(EnRr* this, PlayState* play) {
    this->stomachBulgeTarget = RR_GRAB_BULGE_AMP;
    if (this->stealMode) {
        Audio_StopSfxById(NA_SE_EN_LIKE_UNARI);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_AWA_BOUND, this->pitchScale - 3);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EV_WATER_BUBBLE, this->pitchScale);
    }
}

// ------------------------------------------
// Grab sequence, shared by the player and Ruto: reel -> swallow -> settle -> chew.
// tSize: half the height of whoever is inside, as a share of the spine. Returns true when the chewing is done.
// ------------------------------------------
static bool EnRr_GrabSequence(EnRr* this, PlayState* play, f32 linkTSize, f32 offsetTarget) {
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];

    switch (this->grabState) {
        case RR_GRAB_FOLLOW:
            // Caught mid-strike: hold the player at the mouth while the strike finishes, then clamp and reel.
            this->swallowOffset = 1.0f;
            if (this->actionTimer == 0) {
                EnRr_StrikeStop(this);
                EnRr_SegAnimStop(this, true); // hand the bend back from the reach pose
                this->grabStartHeight = CLAMP_MIN(mouthSegment->height, 1.0f);
                EnRr_GrabCatchRecoil(this);
                this->grabState = RR_GRAB_REEL;
                this->actionTimer = RR_TF(RR_GRAB_REEL_MAX_FRAMES);
            }
            break;

        case RR_GRAB_REEL:
            // Player is held at the mouth while the body pulls back in; swallow once it's halfway down.
            this->swallowOffset = 1.0f;
            if (mouthSegment->height <= this->grabStartHeight * 0.5f || this->actionTimer == 0) {
                EnRr_StrikeStop(this); // the swallow steps on from wherever the recoil got to
                EnRr_ReachPose(this, RR_TF(RR_GRAB_SWALLOW_FRAMES), -120.0f, false, 0, 1.05f, 0.6f, true, 0);
                EnRr_SpawnDribble(this, 2, RR_FX_DRIBBLE_SIZE, 12); // gulp spills over the lip
                this->grabState = RR_GRAB_SWALLOW;
            }
            break;

        case RR_GRAB_SWALLOW:
            // Goes down quickly. The throat bulge eases into the stomach bulge on the way.
            this->swallowOffset -= (1.0f - offsetTarget) / RR_TF(RR_GRAB_SWALLOW_FRAMES);
            this->stomachBulgeTarget =
                F32_LERPIMP(RR_GRAB_THROAT_BULGE, RR_GRAB_BULGE_AMP,
                            CLAMP((1.0f - this->swallowOffset) / CLAMP_MIN(1.0f - offsetTarget, 0.01f), 0.0f, 1.0f));
            if (this->swallowOffset <= offsetTarget) {
                this->swallowOffset = offsetTarget;
                // Quick pulse now, slow "settling in" pulse during SETTLE.
                EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 8, 2, 0.18f, 0, 0);
                // Follow-through: it has just swung back upright with Link inside, so it overshoots and wobbles.
                {
                    f32 followAmp = CLAMP(ABS(this->reachAngle * this->bodySegCount) * RR_FOLLOW_AMP_SCALE,
                                          RR_FOLLOW_AMP_MIN, RR_FOLLOW_AMP_MAX);
                    s32 idx = EnRr_ReactStart(this, RR_REACT_SPRING, RR_TF(RR_FOLLOW_FRAMES), 1, followAmp, 0, 0);

                    this->reactions[idx].freq = 2.0f * (f32)M_PI / RR_TF(RR_FOLLOW_PERIOD);
                }
                EnRr_ReachPose(this, 20, 0.0f, false, 0, 1.0f, 0.85f, false, 0);
                // Remake detail: while it holds someone it leans back in a slight arch (away from its front). The
                // chew poses don't touch the bend, so this holds until the throw.
                EnRr_ApplyBend(this, -RR_CHEW_ARCH_BACK, 20, RR_CHEW_ARCH_HOOK, RR_CHEW_ARCH_POW);
                Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DRINK, this->pitchScale); // gulp
                this->segPhaseVelTarget = 1600;
                this->segPhaseVelRate = 80;
                this->actionTimer = RR_TF(RR_GRAB_SETTLE_FRAMES);
                this->grabState = RR_GRAB_SETTLE;
            }
            break;

        case RR_GRAB_SETTLE:
            if (this->actionTimer == RR_TF(RR_GRAB_SETTLE_FRAMES) - 10) {
                EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 26, 12, 0.08f, 0, 0);
            }
            if (this->actionTimer == 0) {
                this->stealTrigger = true;
                this->stealMode = this->grabRuto || (EN_RR_GET_BASE_TYPE(this) == RR_BASE_STEAL && !this->retreat &&
                                                     EnRr_HasSomethingToSteal(this));
                this->chewsLeft = EN_RR_IS_SMALL(this)   ? RR_SMALL_CHEWS
                                  : EN_RR_IS_GIANT(this) ? RR_GIANT_CHEWS
                                  : this->stealMode       ? RR_GRAB_CHEWS_STEAL
                                                          : RR_GRAB_CHEWS;
                this->struggleIdle = 0;
                this->struggleCounter = 0;
                this->grabState = RR_GRAB_TO_CHEW;
                this->actionTimer = RR_TF(RR_GRAB_TO_CHEW_FRAMES);
                this->chewHeightPrev = 0.0f;
                this->chewMotion = 0.0f;

                // Continuous wave, one cycle per chew; locked to the bounce at each impact (EnRr_GrabChewFrame).
                this->pulseSizeTarget = RR_CHEW_PULSE;
                this->pulseSizeRate = 0.01f;
                this->segPhaseVelTarget = RR_CHEW_WAVE_VEL; // eased in, not snapped
                this->segPhaseVelRate = 80;
                this->chewRamp = 0.0f;
                this->chewMouthStart = this->bodySegs[this->bodySegCount].scale;
                this->chewHeightStart = this->bodySegs[1].height * this->bodySegCount / RR_REF_SEGS;
                EnRr_SetPhaseMode(this, RR_PHASE_CONSTANT, 0, RR_PHASE_CONSTANT, 0.0f, 0.0f);
                EnRr_GrabToChewFrame(this);
            }
            break;

        case RR_GRAB_TO_CHEW:
            EnRr_GrabToChewFrame(this);
            if (this->actionTimer == 0) {
                this->grabState = RR_GRAB_CHEW; // actionTimer 0: the first chew starts next frame
            }
            break;

        case RR_GRAB_CHEW:
            if (this->actionTimer == 0) {
                if (this->chewsLeft == 0) {
                    return true;
                }
                this->chewsLeft--;
                this->actionTimer = RR_CHEW_FRAMES(this);
                EnRr_GrabChewCompress(this, play);
            } else if (this->actionTimer == RR_CHEW_FRAMES(this) - RR_SQUASH_FRAMES(this)) {
                EnRr_GrabChewBounce(this, play);
            }
            EnRr_GrabChewFrame(this, RR_CHEW_FRAMES(this) - this->actionTimer);
            if (EN_RR_IS_GIANT(this)) {
                // Two more quarter-heart hits through the compress, after the impact's: halfway and at the bottom.
                s16 k = RR_CHEW_FRAMES(this) - this->actionTimer;

                if (k == RR_SQUASH_FRAMES(this) / 2 || k == RR_SQUASH_FRAMES(this) - 1) {
                    EnRr_GiantChewHit(this, play);
                }
            }
            break;
    }

    // Bulge sits around the middle of whoever is inside; in the throat until they're swallowed past it.
    this->stomachBulgePos = CLAMP(MIN(this->swallowOffset + linkTSize, RR_GRAB_THROAT_POS), 0.08f, 1.0f);
    return false;

}

// ------------------------------------------
// GrabPlayer: reel -> swallow -> settle -> chew
// ------------------------------------------
void EnRr_GrabPlayer(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);

    func_800AA000(this->actor.xyzDistToPlayerSq, 120, 2, 120);

    this->regrabTimer = 8;
    player->actor.speedXZ = 0.0f;
    player->actor.velocity.y = this->actor.velocity.y;

    if (this->actionTimer > 0) {
        this->actionTimer--;
    }

    EnRr_GrabStruggleHandler(this, play);

    // Where the player ends up at the bottom of the swallow (same math as the position handler).
    Vec3f track[5];
    track[0] = this->actor.world.pos;
    track[1] = this->bodySphPos[0];
    track[2] = this->bodySphPos[1];
    track[3] = this->bodySphPos[2];
    track[4] = this->bodySphPos[3];

    f32 spineLength = 0.0f;
    for (int i = 0; i < 4; i++) {
        spineLength += Math_Vec3f_DistXYZ(&track[i], &track[i + 1]);
    }
    spineLength = CLAMP_MIN(spineLength, 10.0f);

    f32 linkTSize = (player->ageProperties->unk_30 * 0.5f) / spineLength;
    linkTSize = CLAMP_MAX(linkTSize, 1.0f);
    f32 offsetTarget = EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? linkTSize : 0.0f;
    this->grabTSize = linkTSize; // the struggle presses use it next frame

    // Rupee drain runs continuously once the player is inside.
    if ((this->stealTrigger) && (EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN) &&
        (EN_RR_GET_DRAIN_SUBTYPE(this) == RR_DRAIN_RUPEE) && (gSaveContext.rupees > 0) &&
        !(Flags_GetRandomizerInf(RAND_INF_HAS_INFINITE_MONEY))) {
        s16 phaseRupeeTarget;
        phaseRupeeTarget = CLAMP_MIN(0x6000 - (gSaveContext.rupees * 0x20), 0x2000);
        this->phaseRupeeTimer += this->segPhaseVel;
        if (this->phaseRupeeTimer > phaseRupeeTarget) { // Steal 1 rupee every quarter-cycle.
            this->phaseRupeeTimer -= phaseRupeeTarget;
            Rupees_ChangeBy(-1);
        }
    }

    if (EnRr_GrabSequence(this, play, linkTSize, offsetTarget)) {
        this->grabState = RR_GRAB_NONE;
        this->stealTrigger = false;
        EnRr_SetupThrowPlayer(this, play);
        return;
    }

    if (this->struggleCounter >= RR_STRUGGLE_INPUTS || !(player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY)) {
        this->grabState = RR_GRAB_NONE;
        this->stealTrigger = false;
        EnRr_SetupThrowPlayer(this, play);
    } else {
        EnRr_GrabPlayerPositionHandler(this, play);
    }
}

// How far the snap has gone, 0..1: 1 when the mouth arrives (the release).
static f32 EnRr_ThrowArrive(EnRr* this) {
    f32 total = this->strikeFrames + this->strikeStagger * (this->bodySegCount - 1);

    if (!this->strikeActive) {
        return 1.0f;
    }
    return CLAMP(this->strikeTimer / CLAMP_MIN(total, 1.0f), 0.0f, 1.0f);
}

// After letting go: dip (follow-through) -> recoil (slow rise, mouth still open) -> settle -> neutral.
static void EnRr_ThrowFollowPose(EnRr* this, s16 frames, f32 bendShare, f32 height, f32 mouth, u8 ease) {
    EnRr_ReachPose(this, frames, height, false, 0, 1.0f, mouth, true, 0);
    EnRr_ApplyBend(this, (s32)(this->throwBend * bendShare), frames, RR_THROW_HOOK, RR_THROW_HOOK_POW);
    EnRr_TweenSmoothStart(this, frames);
    this->strikeEase = ease;
    this->actionTimer = frames;
}

static void EnRr_SetupThrowFollow(EnRr* this) {
    this->actor.speedXZ = 0.0f;
    this->throwPhase = 0;
    EnRr_ThrowFollowPose(this, RR_TF(RR_THROW_DIP_FRAMES), RR_THROW_DIP_BEND, RR_THROW_DIP_HEIGHT, RR_PREP_OVER_MOUTH,
                         RR_TWEEN_EASE_OUT);
    this->actionFunc = EnRr_ThrowFollow;
}

void EnRr_ThrowFollow(EnRr* this, PlayState* play) {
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
    } else if (this->throwPhase == 2) {
        EnRr_ThrowFollowPose(this, RR_TF(RR_THROW_SETTLE_FRAMES), 0.0f, 0.0f, 0.85f, RR_TWEEN_SMOOTH);
    } else {
        EnRr_StrikeStop(this);
        EnRr_SetupNeutral(this, play);
    }
}

// Throw, player or Ruto: reel (reachState 1) -> cast (reachState 2). Returns how far the cast has gone (0..1).
static f32 EnRr_ThrowStep(EnRr* this) {
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];

    if (this->actionTimer > 0) {
        this->actionTimer--;
    }

    // Reel (reachState 1) -> cast (reachState 2). The player only moves up and out during the cast.
    if (this->reachState == 1 && this->actionTimer == 0) {
        bool bend = EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR && !this->vacuumCooldown;
        s16 castFrames = CLAMP((s16)(this->transitionRate * 0.35f), RR_THROW_CAST_MIN, RR_THROW_CAST_MAX);
        s16 n = this->bodySegCount;

        f32 segSum = (this->bodySegCount * (this->bodySegCount + 1)) / 2.0f;

        // reachHeight is already per-segment for the real count; ReachPose wants the 4-segment value.
        // The snap: eased in, staggered base to mouth, the mouth whipping past and settling back (strike tween).
        EnRr_ReachPose(this, castFrames, this->reachHeight * segSum / RR_REF_SEG_SUM, true, 0, 0.925f,
                       RR_PREP_OVER_MOUTH, true, 0);
        this->throwBend = bend ? this->reachAngle * this->bodySegCount : 0;
        EnRr_ApplyBend(this, this->throwBend, castFrames, RR_THROW_HOOK, RR_THROW_HOOK_POW);
        EnRr_StrikeStart(this, castFrames);
        this->strikeStagger = (n > 1) ? RR_TFF(RR_THROW_STAGGER) / (n - 1) : 0.0f;
        this->reachState = 2;
    }

    f32 throwProgress = 0.0f;
    if (this->reachState == 2) {
        throwProgress = EnRr_ThrowArrive(this);
    }
    (void)mouthSegment;

    return throwProgress;
}

static bool EnRr_ThrowDone(EnRr* this) {
    return this->reachState == 2 && EnRr_ThrowArrive(this) >= 1.0f;
}

void EnRr_ThrowPlayer(EnRr* this, PlayState* play) {
    f32 throwProgress = EnRr_ThrowStep(this);

    Player* player = GET_PLAYER(play);
    player->av2.actionVar2 = 0;
    player->actor.speedXZ = 0.0f;
    player->actor.velocity.y = this->actor.velocity.y;
    this->regrabTimer = 8; 

    // Safely grab his true standing height, ignoring any crouch/roll squishing
    f32 playerHeight = player->ageProperties->unk_30; 

    // ==========================================
    // 1. THE LINEAR TRACK
    // ==========================================
    Vec3f track[5];
    track[0] = this->actor.world.pos;
    track[1] = this->bodySphPos[0];
    track[2] = this->bodySphPos[1];
    track[3] = this->bodySphPos[2];
    track[4] = this->bodySphPos[3];

    // Calculate how much of the track Link's body takes up
    f32 spineLength = 0.0f;
    for (int i = 0; i < 4; i++) {
        spineLength += Math_Vec3f_DistXYZ(&track[i], &track[i + 1]);
    }
    spineLength = CLAMP_MIN(spineLength, 10.0f); // Failsafe
    
    f32 linkTSize = (playerHeight * 0.25f) / spineLength;
    linkTSize = CLAMP_MAX(linkTSize, 1.0f);

    // Calculate the new end point (4.0 minus Link's exact segment height)
    f32 endSeg = 4.0f - (linkTSize * 4.0f);
    
    // Grab his exact depth from the grab sequence
    f32 startSeg = this->swallowOffset * 4.0f;
    

    // Smoothly push him from his current depth up to the mouth tip
    f32 exactSeg = F32_LERPIMP(startSeg, endSeg, throwProgress);
    this->stomachBulgePos = CLAMP(exactSeg / 4.0f + linkTSize, 0.08f, 1.0f);
    
    Vec3f centerPos = EnRr_SampleTrackLinear(track, exactSeg);
    
    // ==========================================
    // 2. POSITION ASSIGNMENT
    // ==========================================
    player->actor.world.pos.x = centerPos.x;
    player->actor.world.pos.z = centerPos.z;

    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) {
        player->actor.world.pos.y = centerPos.y - playerHeight;
    } else {
        player->actor.world.pos.y = centerPos.y;
    }

    // ==========================================
    // 3. DYNAMIC BEND ORIENTATION (Throw Only)
    // ==========================================
    s32 rotXSum = 0;
    for (s16 i = 1; i < this->bodySegCount; i++) {
        rotXSum += this->bodySegs[i].rot.x;
    }

    s32 insideRotX = this->storedPlayerIsFacing ? -rotXSum : rotXSum;

    player->actor.shape.rot.x = insideRotX;
    player->actor.world.rot.x = player->actor.shape.rot.x;

    s16 targetRotY = EnRr_GrabFacingYaw(this);
    Math_SmoothStepToS(&player->actor.shape.rot.y, targetRotY, 3, 6000, 100);
    player->actor.world.rot.y = player->actor.shape.rot.y;

    // ==========================================
    // 4. LIMB LOCKING
    // ==========================================
    f32 squeezeT = (1.0f - this->swallowOffset) / 0.25f;
    squeezeT = CLAMP(squeezeT, 0.0f, 1.0f);

    if (squeezeT > 0.0f) {
        // Straighten the upper legs completely
        u8 straightLimbs[] = {
            PLAYER_LIMB_L_THIGH,
            PLAYER_LIMB_R_THIGH,
        };

        for (int i = 0; i < ARRAY_COUNT(straightLimbs); i++) {
            u8 limb = straightLimbs[i];
            player->skelAnime.jointTable[limb].x -= (s16)(player->skelAnime.jointTable[limb].x * squeezeT);
            player->skelAnime.jointTable[limb].y -= (s16)(player->skelAnime.jointTable[limb].y * squeezeT);
            player->skelAnime.jointTable[limb].z -= (s16)(player->skelAnime.jointTable[limb].z * squeezeT);
        }
    }

    // ==========================================
    // 5. COMPLETION TRIGGER
    // ==========================================
    if (EnRr_ThrowDone(this)) {
        this->reachState = 0;

        if (this->pendingSteal) {
            this->pendingSteal = false;
            EnRr_StealNext(this, play);
        }
        EnRr_SetupReleasePlayer(this, play); // also starts the damage recoil if it was hit while holding

        if (this->damageRelease == 0) {
            EnRr_SetupThrowFollow(this);
        } else {
            this->damageRelease = 0;
        }
    }
}

// Same sequence as the player (EnRr_GrabSequence), without the damage, drain or struggle.
static Vec3f EnRr_RutoTrackPos(EnRr* this, f32 exactSeg, f32* outSpine) {
    Vec3f track[5];
    f32 spineLength = 0.0f;

    track[0] = this->actor.world.pos;
    track[1] = this->bodySphPos[0];
    track[2] = this->bodySphPos[1];
    track[3] = this->bodySphPos[2];
    track[4] = this->bodySphPos[3];
    for (int i = 0; i < 4; i++) {
        spineLength += Math_Vec3f_DistXYZ(&track[i], &track[i + 1]);
    }
    *outSpine = CLAMP_MIN(spineLength, 10.0f);
    return EnRr_SampleTrackLinear(track, exactSeg);
}

static void EnRr_RestoreRuto(EnRr* this, EnRu1* ruto) {
    if (ruto != NULL && ruto->actor.draw == NULL && this->rutoDraw != NULL) {
        ruto->actor.draw = this->rutoDraw;
    }
    this->rutoDraw = NULL;
    this->grabRuto = false;
    this->stomachBulgeTarget = 0.0f;
}

static void EnRr_PlaceRuto(EnRr* this, EnRu1* ruto, Vec3f* centerPos) {
    ruto->actor.world.pos.x = centerPos->x;
    ruto->actor.world.pos.z = centerPos->z;
    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) {
        ruto->actor.world.pos.y = centerPos->y - RR_RUTO_HEIGHT * 0.5f;
    } else {
        ruto->actor.world.pos.y = centerPos->y;
    }
}

void EnRr_GrabRuto(EnRr* this, PlayState* play) {
    EnRu1* ruto = (EnRu1*)this->actor.child;
    f32 spineLength;

    // Failsafe: If Ruto despawned or detached, reset the Like-Like
    if (ruto == NULL) {
        this->rutoDraw = NULL;
        this->grabRuto = false;
        this->stomachBulgeTarget = 0.0f;
        EnRr_SetupNeutral(this, play);
        return;
    }

    if (this->actionTimer > 0) {
        this->actionTimer--;
    }
    this->regrabTimer = 8;
    ruto->actor.speedXZ = 0.0f;
    ruto->actor.velocity.y = this->actor.velocity.y;

    Vec3f centerPos = EnRr_RutoTrackPos(this, this->swallowOffset * 4.0f, &spineLength);
    f32 rutoTSize = CLAMP_MAX((RR_RUTO_HEIGHT * 0.5f) / spineLength, 1.0f);
    f32 offsetTarget = EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? rutoTSize : 0.0f;

    EnRr_PlaceRuto(this, ruto, &centerPos);

    // Shrink her to 75% if this is a small Like-Like!
    // (Standard child NPC scale is 0.01f)
    if (EN_RR_GET_SIZE(this) == RR_SIZE_SMALL) {
        ruto->actor.scale.x = 0.0075f;
        ruto->actor.scale.y = 0.0075f;
        ruto->actor.scale.z = 0.0075f;
    }

    if (EnRr_GrabSequence(this, play, rutoTSize, offsetTarget)) {
        this->grabState = RR_GRAB_NONE;
        EnRr_SetupThrowRuto(this, play);
    }
}

void EnRr_ThrowRuto(EnRr* this, PlayState* play) {
    EnRu1* ruto = (EnRu1*)this->actor.child;
    f32 spineLength;

    if (ruto == NULL) {
        this->rutoDraw = NULL;
        this->grabRuto = false;
        this->stomachBulgeTarget = 0.0f;
        EnRr_SetupNeutral(this, play);
        return;
    }

    f32 throwProgress = EnRr_ThrowStep(this);

    ruto->actor.speedXZ = 0.0f;
    ruto->actor.velocity.y = this->actor.velocity.y;
    this->regrabTimer = 8;

    // Same track as the player's throw: from where she sits up to the mouth tip.
    EnRr_RutoTrackPos(this, 0.0f, &spineLength);
    f32 rutoTSize = CLAMP_MAX((RR_RUTO_HEIGHT * 0.25f) / spineLength, 1.0f);
    f32 endSeg = 4.0f - (rutoTSize * 4.0f);
    f32 startSeg = this->swallowOffset * 4.0f;
    f32 exactSeg = F32_LERPIMP(startSeg, endSeg, throwProgress);
    Vec3f centerPos = EnRr_RutoTrackPos(this, exactSeg, &spineLength);

    this->stomachBulgePos = CLAMP(exactSeg / 4.0f + rutoTSize, 0.08f, 1.0f);
    EnRr_PlaceRuto(this, ruto, &centerPos);

    // ==========================================
    // COMPLETION TRIGGER (Launch Her!)
    // ==========================================
    if (EnRr_ThrowDone(this)) {
        this->reachState = 0;
        EnRr_RestoreRuto(this, ruto);

        // Detach Ruto
        ruto->actor.parent = NULL;
        this->actor.child = NULL;
        
        // Restore her native scale just in case she was shrunk!
        ruto->actor.scale.x = 0.01f;
        ruto->actor.scale.y = 0.01f;
        ruto->actor.scale.z = 0.01f;

        // Beefy, arcade-style throw physics
        f32 launchXZ = 7.0f;
        f32 launchY = 9.0f;

        ruto->actor.world.pos.x += launchXZ * Math_SinS(this->actor.shape.rot.y);
        ruto->actor.world.pos.y += launchY + 10.0f; // Extra lift so she safely clears the floor
        ruto->actor.world.pos.z += launchXZ * Math_CosS(this->actor.shape.rot.y);
        
        // Set her momentum
        ruto->actor.velocity.y = launchY;
        ruto->actor.speedXZ = launchXZ;
        ruto->actor.world.rot.y = this->actor.shape.rot.y;

        // CRITICAL: Clear her background check so she doesn't instantly ground out
        ruto->actor.bgCheckFlags &= ~1; 

        // Force her gravity back on and restore her terminal velocity!
        ruto->actor.gravity = -((kREG(23) * 0.01f) + 1.3f);
        ruto->actor.minVelocityY = -((kREG(24) * 0.01f) + 6.8f);
        ruto->action = 28;

        // COLLATERAL DAMAGE: Turn her into an Enemy Projectile!
        ruto->collider.base.ocFlags1 |= OC1_ON;
        ruto->collider2.base.ocFlags1 |= OC1_ON;
        ruto->collider2.base.atFlags = AT_ON | AT_TYPE_ENEMY; 
        
        // Apply 1/2 Heart of damage (2) and the blunt knockdown effect (4)
        ruto->collider2.info.toucher.damage = 2; 
        ruto->collider2.info.toucher.effect = 4;
        
        Audio_StopSfxById(NA_SE_EN_OCTAROCK_BUBLE);
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_THROW, this->pitchScale);
        
        // Play her specific throw voice line
        Sfx_PlaySfxAtPos(&ruto->actor.projectedPos, NA_SE_VO_RT_THROW);
        
        EnRr_SpawnSpitRelease(this);

        // Don't snatch her straight back out of the air, and don't lunge again right away.
        this->regrabTimer = 30;
        this->reachCooldown = 0; // the step timer starts when it's upright again (EnRr_SetupNeutral)
        this->actor.colChkInfo.mass = (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) ? this->massRef : MASS_IMMOVABLE;

        // Process queued damage if the Like-Like was hit while eating her!
        if (this->damageRelease == 0) {
            EnRr_SetupThrowFollow(this);
        } else {
            this->damageRelease = 0;
            EnRr_SetupDamage(this, true);
        }
    }
}

// The recoil itself is all reactions (see EnRr_SetupDamage); this just holds still for a moment.
void EnRr_Damage(EnRr* this, PlayState* play) {
    if (this->actionTimer > 0) {
        this->actionTimer--;
    }
    if (this->actionTimer == 0) {
        EnRr_SetupApproach(this);
    }
}

extern GetItemEntry CBridge_GetItemEntryFromRG(int rgId);
extern GetItemEntry CBridge_GetItemEntryFromGI(int giId);

// OR'd into an itemsToDrop entry to mean "this is a vanilla GetItemID, not a RandomizerGet". Used for items the
// randomizer has no RG for, like the Kokiri Tunic.
#define RR_DROP_GI_FLAG 0x10000

void EnRr_DropStolenItem(PlayState* play, Vec3f* spawnPos, s32 rgId) {
    // 1. Drop the _GI suffix here! Use the silent pickup parameter.
    EnItem00* drop = (EnItem00*)Actor_Spawn(&play->actorCtx, play, ACTOR_EN_ITEM00, spawnPos->x, spawnPos->y,
                                            spawnPos->z, 0, 0, 0, ITEM00_SOH_GIVE_ITEM_ENTRY, true);

    if (drop != NULL) {
        // Fetch the struct through the bridge
        drop->itemEntry = (rgId & RR_DROP_GI_FLAG) ? CBridge_GetItemEntryFromGI(rgId & ~RR_DROP_GI_FLAG)
                                                    : CBridge_GetItemEntryFromRG(rgId);

        // Apply drop physics
        drop->actor.velocity.y = 8.0f;
        drop->actor.speedXZ = 2.0f;
        drop->actor.gravity = -0.9f;
        drop->actor.world.rot.y = Rand_CenteredFloat(65536.0f);

        drop->actor.flags |= ACTOR_FLAG_UPDATE_CULLING_DISABLED;
        drop->unk_15A = 220;
    }
}

static Vec3f sRrPoofSfxPos; // the death poof's sound position (EnRr_Death)

#define RR_DEATH_WHIP_END 34 // frames of the whip (slows and lingers near the end)
#define RR_DEATH_SHRINK 48   // start shrinking away
#define RR_DEATH_POOF 56     // death smoke
#define RR_DEATH_KILL 60     // drops + despawn

void EnRr_Death(EnRr* this, PlayState* play) {
    EnRrStruct* segment;
    s16 i;

    // Remake-style death: the mouth whips a full circle, starting away from the killing blow, slowing and
    // lingering as it comes around. Then the body suddenly drops, pools out, shrinks away and poofs.
    if (this->frameCount < RR_DEATH_WHIP_END) {
        f32 u = (f32)this->frameCount / RR_DEATH_WHIP_END;
        f32 inv = 1.0f - u;
        f32 ease = 1.0f - inv * inv * inv; // fast start, long slow finish
        f32 amp = (u < 0.12f) ? (u / 0.12f) : (1.0f - 0.2f * (u - 0.12f) / 0.88f);
        s16 dir = this->whipYaw + (s16)(s32)(this->whipSign * ease * 65535.0f);

        for (i = 1; i <= this->bodySegCount; i++) {
            f32 weight = 0.5f + (f32)i / this->bodySegCount; // more bend toward the mouth: a whip, not a lean
            f32 bend = (0x4000 / this->bodySegCount) * amp * weight; // 0x1000 per segment at 4 segments

            segment = &this->bodySegs[i];
            segment->rotTargetX = (s16)(bend * Math_CosS(dir));
            segment->rotTargetZ = (s16)(bend * Math_SinS(dir));
            segment->heightTarget = 150.0f * RR_REF_SEGS / this->bodySegCount;
        }
        this->bodySegs[this->bodySegCount].scaleTarget = 1.15f;
        return;
    }

    if (this->frameCount == RR_DEATH_WHIP_END) {
        // Drop: everything gives out at once. Fast height and bend rates, body spreads wide at the bottom.
        this->segMoveRate = 1.0f;
        this->heightRate = 260.0f;
        this->rotXRate = this->rotZRate = 0x1400;
        this->scaleRate1 = 0.09f;
        this->scaleRate2 = 0.09f;
        this->bodySegs[0].scaleTarget = 1.55f;
        for (i = 1; i <= this->bodySegCount; i++) {
            segment = &this->bodySegs[i];
            segment->rotTargetX = segment->rotTargetZ = 0;
            segment->heightTarget = -0.85f * EnRr_SegRestHeight(this, i); // squash to 15% of rest
            segment->scaleTarget = 1.75f - ((f32)i * RR_REF_SEGS / this->bodySegCount) * 0.12f;
        }
        EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 10, 2, 0.15f, 0, 0); // splat overshoot
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_EAT, this->pitchScale);
    }

    if (this->frameCount >= RR_DEATH_KILL) {
        s32 itemsToDrop[6]; // Max possible stolen items at once
        u8 dropCount = 0;

        // Swords
        switch (this->eatenSword) {
            case 1:
                itemsToDrop[dropCount++] = RG_KOKIRI_SWORD;
                break;
            case 2:
                itemsToDrop[dropCount++] = RG_MASTER_SWORD;
                break;
            case 3:
                itemsToDrop[dropCount++] = RG_BIGGORON_SWORD;
                break;        
        }   

        // Shields
        switch (this->eatenShield) {
            case 1:
                itemsToDrop[dropCount++] = RG_DEKU_SHIELD;
                break;
            case 2:
                itemsToDrop[dropCount++] = RG_HYLIAN_SHIELD;
                break;
            case 3:
                itemsToDrop[dropCount++] = RG_MIRROR_SHIELD;
                break;        
        }

        // Tunics
        switch (this->eatenTunic) {
            case 1:
                itemsToDrop[dropCount++] = RR_DROP_GI_FLAG | GI_TUNIC_KOKIRI; // No RG for the Kokiri Tunic
                break;
            case 2:
                itemsToDrop[dropCount++] = RG_GORON_TUNIC;
                break;
            case 3:
                itemsToDrop[dropCount++] = RG_ZORA_TUNIC;
                break;        
        }   

        // Boots
        switch (this->eatenBoots) {
            case 1:
                //itemsToDrop[dropCount++] = RG_KOKIRI_BOOTS;
                break;
            case 2:
                itemsToDrop[dropCount++] = RG_IRON_BOOTS;
                break;
            case 3:
                itemsToDrop[dropCount++] = RG_HOVER_BOOTS;
                break;        
        }   

        // Bottles
        switch (this->eatenBottle) {
            case 20:
                itemsToDrop[dropCount++] = RG_EMPTY_BOTTLE;
                break;
            case 21:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_RED_POTION;
                break;
            case 22:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_GREEN_POTION;
                break;
            case 23:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_BLUE_POTION;
                break;
            case 24:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_FAIRY;
                break;
            case 25:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_FISH;
                break;
            case 26:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_MILK;
                break;
            case 29:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_BUGS;
                break;
            case 32:
                itemsToDrop[dropCount++] = RG_BOTTLE_WITH_POE;
                break;
        }

        // Equipment/Items
        switch (this->eatenItem) {
            case 10:
                itemsToDrop[dropCount++] = RG_HOOKSHOT;
                break;
            case 11:
                itemsToDrop[dropCount++] = RG_LONGSHOT;
                break;
            case 14:
                itemsToDrop[dropCount++] = RG_BOOMERANG;
                break;
            case 15:
                itemsToDrop[dropCount++] = RG_LENS_OF_TRUTH;
                break;
            case 17:
                itemsToDrop[dropCount++] = RG_MEGATON_HAMMER;
                break;
        }

        for (int j = 0; j < dropCount; j++) {
            Vec3f spawnPos = this->actor.world.pos;

            if (dropCount > 1) {
                s16 angle = (s16)(j * (65536.0f / dropCount));
                spawnPos.x += Math_SinS(angle) * 15.0f;
                spawnPos.z += Math_CosS(angle) * 15.0f;
            }

            EnRr_DropStolenItem(play, &spawnPos, itemsToDrop[j]);
        }

        switch (EN_RR_GET_SIZE(this)) {
            case RR_SIZE_NORMAL:
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                break;
            case RR_SIZE_SMALL:
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                break;
            case RR_SIZE_GIANT:
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_BLUE);
                Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_RED);
                break;
        }

        if (EN_RR_GET_BASE_TYPE(this) == RR_BASE_DRAIN) {
            switch (EN_RR_GET_DRAIN_SUBTYPE(this)) {
                case RR_DRAIN_RUPEE:
                    Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_RED);
                    Item_DropCollectible(play, &this->actor.world.pos, ITEM00_RUPEE_RED);
                    break;
                case RR_DRAIN_LIFE:
                    Item_DropCollectible(play, &this->actor.world.pos, ITEM00_HEART);
                    break;
                case RR_DRAIN_MAGIC:
                    Item_DropCollectible(play, &this->actor.world.pos, ITEM00_MAGIC_SMALL);
                    break;
            }
        }

        Actor_Kill(&this->actor);
        return;
    }

    if (this->frameCount == RR_DEATH_POOF) {
        Vec3f pos;
        Vec3f vel = { 0.0f, 0.0f, 0.0f };
        Vec3f accel = { 0.0f, 0.0f, 0.0f };

        pos.x = this->actor.world.pos.x;
        pos.y = this->actor.world.pos.y + 20.0f;
        pos.z = this->actor.world.pos.z;

        EffectSsDeadDb_Spawn(play, &pos, &vel, &accel, 100, 0, 255, 255, 255, 255, 255, 0, 0, 1, 9, true);
        // Pitched like its other sounds. From a copy of its screen position: the actor is gone in a few frames, and
        // a sound playing from the actor's own position would be cut off with it.
        sRrPoofSfxPos = this->actor.projectedPos;
        Audio_PlaySoundTransposed(&sRrPoofSfxPos, NA_SE_EN_EXTINCT, this->pitchScale);
    } else if (this->frameCount >= RR_DEATH_SHRINK) {
        this->actor.scale.x *= 0.82f;
        this->actor.scale.z = this->actor.scale.x;
        this->actor.scale.y *= 0.82f;
    }
}

// ==========================================
// SWALLOW ITEM (was Retreat)
// ==========================================
// After stealing something (remake reference: one gulp). The mouth clamps shut and the body bunches down a little,
// then a single gulp wave runs from the neck to the base: the rings spread apart around the swallowed item's bulge,
// so the body visibly lengthens as it passes. It snaps back to the bunched shape, then springs lightly back to normal
// and goes back to approaching. Health boost logic is unchanged.
#define RR_SWALLOW_REACH_CYCLES 4      // wave crossings after the swallow before it may reach (same as after a throw)
#define RR_SWALLOW_PULSE 0.25f         // pulse wave size while swallowing (default 0.15; was 0.2)
#define RR_SWALLOW_COMPRESS 0.9f       // body height while clamped, as a share of rest height (bunched rings)
#define RR_SWALLOW_MOUTH 0.35f         // mouth scale while swallowing
#define RR_SWALLOW_SPRING 0.06f        // overshoot (share of rest height) when it springs back
#define RR_SWALLOW_CLAMP_FRAMES 5      // mouth clamps, body bunches
#define RR_SWALLOW_CLAMP_HOLD 4        // beat before the gulp
#define RR_SWALLOW_GULP_FRAMES 16      // the gulp wave, neck to base
#define RR_SWALLOW_GULP_STRETCH 0.3f   // how far the rings spread as it passes (share of segment rest height)
#define RR_SWALLOW_GULP_BULGE 0.14f    // the item's bulge riding the wave
#define RR_SWALLOW_GULP_WIDTH 0.16f
#define RR_SWALLOW_SPRING_FRAMES 5
#define RR_SWALLOW_SETTLE_FRAMES 6
#define RR_SWALLOW_GULP_START (RR_TF(RR_SWALLOW_CLAMP_FRAMES) + RR_TF(RR_SWALLOW_CLAMP_HOLD))
#define RR_SWALLOW_TOTAL_FRAMES                                                                       \
    (RR_SWALLOW_GULP_START + RR_TF(RR_SWALLOW_GULP_FRAMES) + RR_TF(RR_SWALLOW_SPRING_FRAMES) + RR_TF(RR_SWALLOW_SETTLE_FRAMES) + 1)

// Heights are per segment offsets; the rest length is 4500 over the 4 reference segments (1125 each).
#define RR_SWALLOW_ITEM_ANIM(F) {                                                                                   \
    { F(RR_SWALLOW_CLAMP_FRAMES), F(RR_SWALLOW_CLAMP_HOLD) + F(RR_SWALLOW_GULP_FRAMES),                             \
      RR_ANIM_HEIGHT | RR_ANIM_MOUTH_SCALE | RR_ANIM_PULSE | RR_ANIM_PHASE_VEL | RR_ANIM_NO_RAMP,                   \
      -(1.0f - RR_SWALLOW_COMPRESS) * 1125.0f * RR_SEG_SCALE, 0, 0, 0.0f, 0.0f, RR_SWALLOW_MOUTH, 900,              \
      RR_SWALLOW_PULSE, 0.0f, 0.0f, 0, 0 },                                                                         \
    { F(RR_SWALLOW_SPRING_FRAMES), 0, RR_ANIM_HEIGHT | RR_ANIM_BODY_SCALE | RR_ANIM_MOUTH_SCALE | RR_ANIM_NO_RAMP,  \
      RR_SWALLOW_SPRING * 1125.0f * RR_SEG_SCALE, 0, 0, 1.02f, RR_NEUTRAL_TAPER, 0.9f, 0, 0.0f, 0.0f, 0.0f, 0, 0 }, \
    { F(RR_SWALLOW_SETTLE_FRAMES), 0,                                                                               \
      RR_ANIM_HEIGHT | RR_ANIM_BODY_SCALE | RR_ANIM_MOUTH_SCALE | RR_ANIM_PULSE | RR_ANIM_PHASE_VEL, 0.0f, 0, 0,    \
      1.0f, RR_NEUTRAL_TAPER, 0.85f, SEG_PHASE_VEL_DEFAULT, PULSE_SIZE_DEFAULT, 0.0f, 0.0f, 0, 0 },                 \
}
// Frame counts for the small size, as constants so the table can stay static (same rounding as EnRr_TempoFrames)
#define RR_TF_NORMAL(n) (n)
#define RR_TF_SMALL(n) ((s16)((n) / RR_SMALL_TEMPO + 0.5f))
static const EnRrAnimKey sRrSwallowItemAnim[] = RR_SWALLOW_ITEM_ANIM(RR_TF_NORMAL);
static const EnRrAnimKey sRrSwallowItemAnimSmall[] = RR_SWALLOW_ITEM_ANIM(RR_TF_SMALL);
#define RR_TF_GIANT(n) ((s16)((n) / RR_GIANT_TEMPO + 0.5f))
static const EnRrAnimKey sRrSwallowItemAnimGiant[] = RR_SWALLOW_ITEM_ANIM(RR_TF_GIANT);

void EnRr_SetupSwallowItem(EnRr* this) {
    this->actor.speedXZ = 0.0f;
    // Stand straight while swallowing: the slow swallow pulse let the side-to-side wobble hold a lean the whole
    // time. It eases out here and back in when the swallow ends.
    this->wobbleSizeTarget = 0.0f;
    this->wobbleSizeRate = CLAMP_MIN(this->wobbleSize / 6.0f, 1.0f);
    this->actionTimer = RR_SWALLOW_TOTAL_FRAMES;
    if (EN_RR_IS_SMALL(this)) {
        EnRr_SegAnimPlay(this, sRrSwallowItemAnimSmall, ARRAY_COUNT(sRrSwallowItemAnimSmall));
    } else if (EN_RR_IS_GIANT(this)) {
        EnRr_SegAnimPlay(this, sRrSwallowItemAnimGiant, ARRAY_COUNT(sRrSwallowItemAnimGiant));
    } else {
        EnRr_SegAnimPlay(this, sRrSwallowItemAnim, ARRAY_COUNT(sRrSwallowItemAnim));
    }
    this->actionFunc = EnRr_SwallowItem;
}

void EnRr_SwallowItem(EnRr* this, PlayState* play) {
    s16 elapsed;

    if (this->actionTimer > 0) {
        this->actionTimer--;
    }
    elapsed = RR_SWALLOW_TOTAL_FRAMES - this->actionTimer;

    if (elapsed == 2) {
        EnRr_SpawnDribble(this, 2, RR_FX_DRIBBLE_SIZE, 12); // mouth clamps shut on it and a little squeezes out
    }
    if (elapsed == RR_SWALLOW_GULP_START) {
        // The gulp: one wave from the neck to the base, the rings spreading as it passes.
        s32 idx = EnRr_ReactBulge(this, 0.95f, 0.05f, RR_SWALLOW_GULP_WIDTH, RR_SWALLOW_GULP_BULGE,
                                  RR_TF(RR_SWALLOW_GULP_FRAMES));

        this->reactions[idx].flags |= RR_REACT_F_STRETCH;
        this->reactions[idx].freq = RR_SWALLOW_GULP_STRETCH;
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_DRINK, this->pitchScale);
    }
    if (elapsed == RR_SWALLOW_GULP_START + RR_TF(RR_SWALLOW_GULP_FRAMES)) {
        // Gulp reaches the base: snaps back bunched, with a small kick, then springs back up.
        EnRr_ReactStart(this, RR_REACT_SCALE_PULSE, 8, 2, 0.05f, 0, 0);
    }
    if (this->actionTimer == 0) {
        this->retreat = false;
        this->segPhaseVelTarget = SEG_PHASE_VEL_DEFAULT;
        u8 healthBoost = this->heldItem == 1 ? 2 : 1;
        this->heldItem = -1;
        this->maximumHealth += healthBoost;
        CLAMP_MAX(this->maximumHealth, 12);
        this->actor.colChkInfo.health += healthBoost; // Gains health after swallowing
        CLAMP_MAX(this->actor.colChkInfo.health, this->maximumHealth);
        if (this->eatenBottle >= ITEM_POTION_RED && this->eatenBottle <= ITEM_POE) {
            this->actor.colChkInfo.health = this->maximumHealth;
            this->eatenBottle = ITEM_BOTTLE;
            Actor_SetColorFilter(&this->actor, 0x4000, 176, 0, 20);
        }
        EnRr_SegAnimStop(this, true);
        // SetupNeutral left a long wait (14 phase crossings, ~8 s) for the retreat; the swallow was the retreat,
        // so it gets the normal post-throw wait instead (SetupNeutral's 6 crossings) before it may reach again.
        this->phaseCycleCount = RR_SWALLOW_REACH_CYCLES;
        this->reachCooldown = 0;
        this->wobbleSizeTarget = WOBBLE_SIZE_DEFAULT;
        this->wobbleSizeRate = WOBBLE_SIZE_DEFAULT / 20.0f;
        this->actionFunc = EnRr_Approach;
        Audio_PlaySoundTransposed(&this->actor.projectedPos, NA_SE_EN_LIKE_EAT, this->pitchScale);
    }
}

void EnRr_Stunned(EnRr* this, PlayState* play) {
    DECR(this->stunTimer);
    if (this->stunTimer == 0) {
        EnRr_ReactRelease(this, RR_REACT_NONE); // let the held stun jolt ease back out
        EnRr_SetupApproach(this);
        this->actionFunc = EnRr_Approach;
    } else if ((this->actor.colChkInfo.health == 0) && (this->stunTimer == 77)) {
        EnRr_SetupDeath(this);
    }
}

void EnRr_GenerateWaterEffects(EnRr* this, PlayState* play) {
    Vec3f pos;

    if ((this->actor.yDistToWater < this->heightRef) && (this->actor.yDistToWater > 1.0f) &&
        ((play->gameplayFrames % 9) == 0)) {
        pos.x = this->actor.world.pos.x;
        pos.y = this->actor.world.pos.y + this->actor.yDistToWater;
        pos.z = this->actor.world.pos.z;
        EffectSsGRipple_Spawn(play, &pos, this->actor.scale.x * 34210.527f, this->actor.scale.x * 60526.316f, 0);
    }

    bool bubbleCondition =
        (this->actionFunc == EnRr_UnderwaterVacuum || ((this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_GrabRuto) && this->grabState == RR_GRAB_CHEW && this->stealMode &&
                                                       (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR)));
    if (this->actor.yDistToWater > this->heightRef) {
        if (this->frameCount % 5 == 0 && (!bubbleCondition)) {
            EffectSsBubble_Spawn(play, &this->actor.world.pos, this->heightRef * 0.8f, 0.0f,
                                 this->cylinder.dim.radius * 0.75f, 0.13f);
        } else if (this->frameCount % 3 == 0 && bubbleCondition) {
            f32 bubbleYOffset = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR)
                                    ? this->heightRef * 0.8f
                                    : this->actor.floorHeight - this->actor.world.pos.y;
            EffectSsBubble_Spawn(play, &this->actor.world.pos, bubbleYOffset, 0.0f, this->cylinder.dim.radius * 0.75f,
                                 0.24f);
        }
    }
}

// Starts the strike tween from the current pose to the targets just set (heightTarget, rotTargetX).
static void EnRr_StrikeStart(EnRr* this, s16 frames) {
    s16 n = this->bodySegCount;

    for (s16 i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];

        this->strikeRotFrom[i - 1] = seg->rot.x;
        this->strikeRotTo[i - 1] = seg->rotTargetX;
        this->strikeHFrom[i - 1] = seg->height;
        this->strikeHTo[i - 1] = seg->heightTarget;
    }
    this->strikeFrames = MAX(frames, 1);
    this->strikeStagger = (n > 1) ? RR_TFF(RR_STRIKE_STAGGER) / (n - 1) : 0.0f;
    this->strikeOvershoot = RR_STRIKE_OVERSHOOT;
    this->strikeEase = RR_TWEEN_EASE_IN;
    this->strikeTimer = 0;
    this->strikeActive = true;
}

// Same tween, smoothstep, all segments together, no overshoot: eases from the current pose to the targets.
static void EnRr_TweenSmoothStart(EnRr* this, s16 frames) {
    EnRr_StrikeStart(this, frames);
    this->strikeStagger = 0.0f;
    this->strikeOvershoot = 0.0f;
    this->strikeEase = RR_TWEEN_SMOOTH;
}

// Frames from the strike starting to the mouth arriving.
static s16 EnRr_StrikeArriveFrames(EnRr* this, s16 frames) {
    return frames + (s16)(RR_STRIKE_STAGGER + 0.5f);
}

static void EnRr_StrikeStop(EnRr* this) {
    this->strikeActive = false;
}

// One frame of the strike tween. Runs while the lunge (or the follow-through after a catch) is going.
static void EnRr_StrikeStep(EnRr* this) {
    s16 n = this->bodySegCount;
    s16 t;
    bool done = true;

    if (!(this->actionFunc == EnRr_Reach && this->reachState == RR_REACH_LUNGE) &&
        !(this->actionFunc == EnRr_ThrowPlayer || this->actionFunc == EnRr_ThrowRuto ||
          this->actionFunc == EnRr_ThrowFollow) &&
        !(this->actionFunc == EnRr_GrabPlayer &&
          (this->grabState == RR_GRAB_FOLLOW || this->grabState == RR_GRAB_REEL))) {
        this->strikeActive = false; // interrupted (hit, stunned into another action, ...)
        return;
    }
    t = ++this->strikeTimer;
    for (s16 i = 1; i <= n; i++) {
        EnRrStruct* seg = &this->bodySegs[i];
        f32 delay = (i - 1) * this->strikeStagger;
        f32 u = CLAMP((t - delay) / this->strikeFrames, 0.0f, 1.0f);
        f32 e = (this->strikeEase == RR_TWEEN_SMOOTH)     ? u * u * (3.0f - 2.0f * u)
                : (this->strikeEase == RR_TWEEN_EASE_OUT) ? 1.0f - (1.0f - u) * (1.0f - u)
                                                          : powf(u, RR_STRIKE_EASE_POW);
        f32 rotTo = this->strikeRotTo[i - 1];
        f32 rot;

        if (i == n) {
            // The mouth swings past its bend on arrival, then settles back.
            f32 over = rotTo - this->strikeRotFrom[i - 1];
            f32 after = t - (delay + this->strikeFrames);

            if (after < 0.0f) {
                rot = this->strikeRotFrom[i - 1] + (over * (1.0f + this->strikeOvershoot)) * e;
            } else {
                f32 s = CLAMP(after / RR_TF(RR_STRIKE_SETTLE), 0.0f, 1.0f);

                rot = rotTo + over * this->strikeOvershoot * (1.0f - s) * (1.0f - s);
                if (s < 1.0f) {
                    done = false;
                }
            }
        } else {
            rot = this->strikeRotFrom[i - 1] + (rotTo - this->strikeRotFrom[i - 1]) * e;
        }
        if (u < 1.0f) {
            done = false;
        }
        seg->rot.x = (s16)CLAMP(rot, -0x7FFF, 0x7FFF);
        seg->height = this->strikeHFrom[i - 1] + (this->strikeHTo[i - 1] - this->strikeHFrom[i - 1]) * e;
    }
    if (done) {
        this->strikeActive = false;
    }
}

void EnRr_UpdateStepToTargets(EnRr* this, PlayState* play) {
    EnRrStruct* bodySegment;
    EnRrStruct* mouthSegment = &this->bodySegs[this->bodySegCount];
    s16 i;
    Math_ScaledStepToS(&this->segPhaseVel, this->segPhaseVelTarget, this->segPhaseVelRate);
    Math_StepToF(&this->segWobblePhaseDiffX, this->segWobbleXTarget, this->segWobbleXRate);
    Math_StepToF(&this->segWobblePhaseDiffZ, this->segWobbleZTarget, this->segWobbleZRate);
    Math_StepToF(&this->pulseSize, this->pulseSizeTarget, this->pulseSizeRate);
    Math_StepToF(&this->wobbleSize, this->wobbleSizeTarget, this->wobbleSizeRate);
    Math_StepToF(&this->segScaleModY, this->segScaleModYTarget,
                 (this->segScaleModYRate > 0.0f) ? this->segScaleModYRate : 0.00125f);

    if (this->strikeActive) {
        EnRr_StrikeStep(this);
    }
    for (i = 1; i <= this->bodySegCount; i++) {
        bodySegment = &this->bodySegs[i];
        if (!this->strikeActive) { // the strike tween drives these itself
            Math_SmoothStepToS(&bodySegment->rot.x, bodySegment->rotTargetX, 5, this->segMoveRate * this->rotXRate, 0);
            Math_StepToF(&bodySegment->height, bodySegment->heightTarget, this->segMoveRate * this->heightRate);
        }
        Math_SmoothStepToS(&bodySegment->rot.z, bodySegment->rotTargetZ, 5, this->segMoveRate * this->rotZRate, 0);
        Math_SmoothStepToS(&bodySegment->rot.y, bodySegment->rotTargetY, 12, this->segMoveRate * this->rotXRate * 2, 0);
    }

    for (i = 0; i <= this->bodySegCount - 1; i++) {
        bodySegment = &this->bodySegs[i];
        Math_StepToF(&bodySegment->scale, bodySegment->scaleTarget, this->segMoveRate * this->scaleRate1);
    }
    Math_StepToF(&mouthSegment->scale, mouthSegment->scaleTarget, this->segMoveRate * this->scaleRate2);
    Math_StepToF(&this->segMoveRate, 1.0f, 0.2f);
}

// Lays the mouth plane across the top of the mouth, facing along the neck-to-mouth direction.
static void EnRr_UpdateMouthPlane(EnRr* this, f32 halfSize) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    Vec3f ref = { 1.0f, 0.0f, 0.0f };
    Vec3f center = this->bodySphPos[3];
    Vec3f c[4];
    f32 len;
    s32 k;

    n.x = center.x - this->bodySphPos[2].x;
    n.y = center.y - this->bodySphPos[2].y;
    n.z = center.z - this->bodySphPos[2].z;
    len = sqrtf(SQ(n.x) + SQ(n.y) + SQ(n.z));
    if (len < 0.001f) {
        n.x = 0.0f;
        n.y = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? -1.0f : 1.0f;
        n.z = 0.0f;
    } else {
        n.x /= len;
        n.y /= len;
        n.z /= len;
    }
    if (fabsf(n.x) > 0.9f) {
        ref.x = 0.0f;
        ref.y = 1.0f;
    }

    // Sit a little way down inside the mouth.
    center.x -= n.x * halfSize * RR_MOUTH_PLANE_RECESS;
    center.y -= n.y * halfSize * RR_MOUTH_PLANE_RECESS;
    center.z -= n.z * halfSize * RR_MOUTH_PLANE_RECESS;
    this->mouthPlanePrev = this->mouthPlaneCenter;
    this->mouthPlaneCenter = center;

    // u = normalize(ref x n), v = n x u
    u.x = ref.y * n.z - ref.z * n.y;
    u.y = ref.z * n.x - ref.x * n.z;
    u.z = ref.x * n.y - ref.y * n.x;
    len = sqrtf(SQ(u.x) + SQ(u.y) + SQ(u.z));
    u.x /= len;
    u.y /= len;
    u.z /= len;
    v.x = n.y * u.z - n.z * u.y;
    v.y = n.z * u.x - n.x * u.z;
    v.z = n.x * u.y - n.y * u.x;

    for (k = 0; k < 4; k++) {
        f32 su = (k == 1 || k == 2) ? halfSize : -halfSize;
        f32 sv = (k >= 2) ? halfSize : -halfSize;

        c[k].x = center.x + u.x * su + v.x * sv;
        c[k].y = center.y + u.y * su + v.y * sv;
        c[k].z = center.z + u.z * su + v.z * sv;
    }
    Collider_SetTrisVertices(&this->mouthTris, 0, &c[0], &c[1], &c[2]);
    Collider_SetTrisVertices(&this->mouthTris, 1, &c[0], &c[2], &c[3]);
}

// The body's push. The OC cylinder only covers the base, and the body spheres are OC1_NO_PUSH (they'd shove the
// Like-Like around by its own neck), so a player could walk into the body anywhere above or beyond the base: through a
// lean, the bulges, the reach. Here the spheres push the player only, straight out sideways, every frame. Not while
// anything holds him, in the grace frames after a release (ocPlayerTimer), or when it's dead; the neck sphere sits
// out the reach so the mouth can get to him.
#define RR_BODY_PUSH_MAX 12.0f // most it moves him in one frame (units)
static void EnRr_PushPlayerFromBody(EnRr* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f* p = &player->actor.world.pos;
    f32 pr = player->cylinder.dim.radius;
    f32 ph = player->cylinder.dim.height;
    s32 count = (this->actionFunc == EnRr_Reach) ? 2 : 3;

    if (player->swallowed || player->actor.parent != NULL || (player->stateFlags2 & PLAYER_STATE2_GRABBED_BY_ENEMY) ||
        this->ocPlayerTimer > 0 || this->actionFunc == EnRr_Death || !(this->cylinder.base.ocFlags1 & OC1_TYPE_PLAYER)) {
        return;
    }
    for (s32 i = 0; i < count; i++) {
        ColliderJntSphElement* el = &this->bodySph.elements[i];
        Vec3f c = { el->dim.worldSphere.center.x, el->dim.worldSphere.center.y, el->dim.worldSphere.center.z };
        f32 r = el->dim.worldSphere.radius;
        f32 nearY = CLAMP(c.y, p->y, p->y + ph); // the point of his body nearest the centre, height-wise
        f32 dy = c.y - nearY;
        f32 dx;
        f32 dz;
        f32 d;
        f32 reach;

        if (r <= 0.0f || fabsf(dy) >= r) {
            continue;
        }
        reach = sqrtf(SQ(r) - SQ(dy)) + pr; // the sphere's width at that height, plus his radius
        dx = p->x - c.x;
        dz = p->z - c.z;
        d = sqrtf(SQ(dx) + SQ(dz));
        if (d >= reach) {
            continue;
        }
        if (d < 0.01f) {
            // Dead centre: out the way he's facing back from.
            dx = -Math_SinS(player->actor.shape.rot.y);
            dz = -Math_CosS(player->actor.shape.rot.y);
            d = 1.0f;
        } else {
            dx /= d;
            dz /= d;
        }
        {
            f32 push = CLAMP_MAX(reach - d, RR_BODY_PUSH_MAX);

            p->x += dx * push;
            p->z += dz * push;
        }
    }
}

void EnRr_UpdateColliderHandler(EnRr* this, PlayState* play) {
    EnRrStruct* segment;
    s16 i;
    ColliderCylinder* bodyCyl = &this->cylinder;
    ColliderJntSphElement* bodySph0 = &this->bodySph.elements[0];
    ColliderJntSphElement* bodySph1 = &this->bodySph.elements[1];
    ColliderJntSphElement* neckSph = &this->bodySph.elements[2];
    Vec3f mouthPos = this->bodySphPos[3];

    // No mouth sphere any more: the mouth plane takes the hits and the underwater vacuum and early-lunge checks use this range.
    this->mouthRadius = this->mouthRadiusRef * CLAMP_MAX(this->bodySegs[this->bodySegCount].scale, 1.0f);
    if (this->actionFunc == EnRr_Reach && this->reachState == RR_REACH_LUNGE) {
        this->mouthRadius = this->mouthRadiusRef; // full size all through the strike, bite included
    }
    segment = &this->bodySegs[this->bodySegCount];
    f32 mouthBias = 0.575f; 
    
    this->mouthGrabPos.x = F32_LERPIMP(this->bodySphPos[2].x, mouthPos.x, mouthBias);
    this->mouthGrabPos.y = F32_LERPIMP(this->bodySphPos[2].y, mouthPos.y, mouthBias);
    this->mouthGrabPos.z = F32_LERPIMP(this->bodySphPos[2].z, mouthPos.z, mouthBias);
    EnRr_UpdateMouthPlane(this, this->mouthRadius * RR_MOUTH_PLANE_SIZE);

    bodySph0->dim.worldSphere.center.x = this->bodySphPos[0].x;
    bodySph0->dim.worldSphere.center.y = this->bodySphPos[0].y;
    bodySph0->dim.worldSphere.center.z = this->bodySphPos[0].z;
    bodySph1->dim.worldSphere.center.x = this->bodySphPos[1].x;
    bodySph1->dim.worldSphere.center.y = this->bodySphPos[1].y;
    bodySph1->dim.worldSphere.center.z = this->bodySphPos[1].z;
    neckSph->dim.worldSphere.center.x = this->bodySphPos[2].x;
    neckSph->dim.worldSphere.center.y = this->bodySphPos[2].y;
    neckSph->dim.worldSphere.center.z = this->bodySphPos[2].z;

    bodySph0->dim.worldSphere.radius =
        this->bodyRadiusRef * (1.0f + this->bodySegs[EnRr_RefSeg(this, 1)].scaleMod) * this->bodySegs[EnRr_RefSeg(this, 1)].scale;
    bodySph1->dim.worldSphere.radius =
        this->bodyRadiusRef * (1.0f + this->bodySegs[EnRr_RefSeg(this, 2)].scaleMod) * this->bodySegs[EnRr_RefSeg(this, 2)].scale;
    neckSph->dim.worldSphere.radius =
        this->bodyRadiusRef * (1.0f + this->bodySegs[EnRr_RefSeg(this, 3)].scaleMod) * this->bodySegs[EnRr_RefSeg(this, 3)].scale;
}

// ==========================================
// SLIME PARTICLES (Phase 6)
// ==========================================
// Same pattern as Barinade's effects: a fixed list (here one per Like-Like), spawned into free slots, moved by
// velocity and acceleration every frame, and drawn as billboards with one material setup. Two kinds, and no ground
// splats (a drop that reaches the floor just disappears):
//   SPIT    - droplets flung out of the mouth: the catch, each chew impact, the bite, and the release.
//   DRIBBLE - drops that cling to the lip for a moment, swell and stretch, then fall: the gulp, chews, swallowing an
//             item, and the odd drip of drool while it approaches.

static f32 EnRr_FxSize(EnRr* this) {
    return this->actor.scale.y / BASE_SCALE_Y;
}

// Radius of the mouth opening as drawn (body ring radius times the mouth segment's scale).
static f32 EnRr_MouthRimRadius(EnRr* this) {
    return 1842.1053f * this->actor.scale.x * CLAMP_MIN(this->bodySegs[this->bodySegCount].scale, 0.2f);
}

// n = neck-to-mouth direction (out of the mouth); u and v span the mouth opening.
static void EnRr_MouthBasis(EnRr* this, Vec3f* n, Vec3f* u, Vec3f* v) {
    Vec3f ref = { 1.0f, 0.0f, 0.0f };
    f32 len;

    n->x = this->bodySphPos[3].x - this->bodySphPos[2].x;
    n->y = this->bodySphPos[3].y - this->bodySphPos[2].y;
    n->z = this->bodySphPos[3].z - this->bodySphPos[2].z;
    len = sqrtf(SQ(n->x) + SQ(n->y) + SQ(n->z));
    if (len < 0.001f) {
        n->x = 0.0f;
        n->y = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? -1.0f : 1.0f;
        n->z = 0.0f;
    } else {
        n->x /= len;
        n->y /= len;
        n->z /= len;
    }
    if (fabsf(n->x) > 0.9f) {
        ref.x = 0.0f;
        ref.y = 1.0f;
    }
    u->x = ref.y * n->z - ref.z * n->y;
    u->y = ref.z * n->x - ref.x * n->z;
    u->z = ref.x * n->y - ref.y * n->x;
    len = CLAMP_MIN(sqrtf(SQ(u->x) + SQ(u->y) + SQ(u->z)), 0.001f);
    u->x /= len;
    u->y /= len;
    u->z /= len;
    v->x = n->y * u->z - n->z * u->y;
    v->y = n->z * u->x - n->x * u->z;
    v->z = n->x * u->y - n->y * u->x;
}

// Under water the bubbles take over.
static bool EnRr_FxCanSpawn(EnRr* this) {
    return !((this->actor.bgCheckFlags & 0x20) &&
             (this->bodySphPos[3].y < this->actor.world.pos.y + this->actor.yDistToWater));
}

static EnRrFx* EnRr_FxAlloc(EnRr* this) {
    static const EnRrFx sZeroFx = { 0 };
    s32 i;

    for (i = 0; i < EN_RR_FX_COUNT; i++) {
        EnRrFx* fx = &this->fx[i];

        if (fx->type == RR_FX_NONE) {
            u32 epoch = fx->epoch + 1;

            *fx = sZeroFx;
            fx->epoch = epoch;
            fx->stretch = 1.0f;
            fx->alpha = RR_FX_ALPHA;
            return fx;
        }
    }
    return NULL;
}

// Droplets leave from random points across the mouth, along dir (a unit vector) with some spread outward.
static void EnRr_SpawnSpit(EnRr* this, Vec3f* dir, s32 count, f32 speed, f32 spread, f32 size) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    f32 k = EnRr_FxSize(this);
    f32 rim = EnRr_MouthRimRadius(this);
    s32 i;

    if (!EnRr_FxCanSpawn(this)) {
        return;
    }
    count *= RR_FX_COUNT_MULT;
    EnRr_MouthBasis(this, &n, &u, &v);

    for (i = 0; i < count; i++) {
        EnRrFx* fx = EnRr_FxAlloc(this);
        f32 a;
        f32 rf;
        f32 sp;
        f32 out;
        Vec3f radial;

        if (fx == NULL) {
            break;
        }
        a = Rand_ZeroOne() * 2.0f * (f32)M_PI;
        rf = 0.3f + Rand_ZeroOne() * 0.6f;
        radial.x = u.x * cosf(a) + v.x * sinf(a);
        radial.y = u.y * cosf(a) + v.y * sinf(a);
        radial.z = u.z * cosf(a) + v.z * sinf(a);

        fx->type = RR_FX_SPIT;
        fx->pos.x = this->bodySphPos[3].x + radial.x * rim * rf;
        fx->pos.y = this->bodySphPos[3].y + radial.y * rim * rf;
        fx->pos.z = this->bodySphPos[3].z + radial.z * rim * rf;

        sp = speed * k * (0.6f + Rand_ZeroOne() * 0.7f);
        out = spread * k * (0.3f + Rand_ZeroOne() * 0.7f);
        fx->vel.x = dir->x * sp + radial.x * out + Rand_CenteredFloat(0.4f) * k;
        fx->vel.y = dir->y * sp + radial.y * out + Rand_CenteredFloat(0.4f) * k;
        fx->vel.z = dir->z * sp + radial.z * out + Rand_CenteredFloat(0.4f) * k;
        fx->accel.y = -RR_FX_GRAVITY * k;
        fx->timer = 14 + (s16)Rand_ZeroFloat(10.0f);
        fx->scale = size * k * (0.6f + Rand_ZeroOne() * 0.7f);
    }
}

// Straight out of the mouth (the way it's facing).
static void EnRr_SpawnSpitUp(EnRr* this, s32 count, f32 speed, f32 spread, f32 size) {
    Vec3f n;
    Vec3f u;
    Vec3f v;

    EnRr_MouthBasis(this, &n, &u, &v);
    EnRr_SpawnSpit(this, &n, count, speed, spread, size);
}

// Spitting someone out: a big spray forward and up, and a few drips left hanging on the lip.
static void EnRr_SpawnSpitRelease(EnRr* this) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    Vec3f d;
    f32 len;

    EnRr_MouthBasis(this, &n, &u, &v);
    d.x = n.x + Math_SinS(this->actor.shape.rot.y) * 0.5f;
    d.y = n.y + 0.35f;
    d.z = n.z + Math_CosS(this->actor.shape.rot.y) * 0.5f;
    len = CLAMP_MIN(sqrtf(SQ(d.x) + SQ(d.y) + SQ(d.z)), 0.001f);
    d.x /= len;
    d.y /= len;
    d.z /= len;
    EnRr_SpawnSpit(this, &d, RR_FX_RELEASE_COUNT, 5.0f, 1.6f, RR_FX_SPIT_SIZE * 1.1f);
    EnRr_SpawnDribble(this, 3, RR_FX_DRIBBLE_SIZE, 16);
}

// Drops cling to the lip for 3 to 3 + hangMax frames. Each picks the lowest of a few spots on the rim, so a bent
// mouth drips from its low side.
static void EnRr_SpawnDribbleExact(EnRr* this, s32 count, f32 size, s16 hangMax);

static void EnRr_SpawnDribble(EnRr* this, s32 count, f32 size, s16 hangMax) {
    EnRr_SpawnDribbleExact(this, count * RR_FX_COUNT_MULT, size, hangMax);
}

// As asked, without RR_FX_COUNT_MULT (the ceiling drip's single drops).
static void EnRr_SpawnDribbleExact(EnRr* this, s32 count, f32 size, s16 hangMax) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    f32 k = EnRr_FxSize(this);
    f32 rim = EnRr_MouthRimRadius(this);
    s32 i;
    s32 j;

    if (!EnRr_FxCanSpawn(this)) {
        return;
    }
    EnRr_MouthBasis(this, &n, &u, &v);

    for (i = 0; i < count; i++) {
        EnRrFx* fx = EnRr_FxAlloc(this);
        f32 bestA = 0.0f;
        f32 bestY = 1.0e9f;
        f32 rf = 0.75f + Rand_ZeroOne() * 0.2f;
        f32 down = -Rand_ZeroOne() * 0.3f; // a little way down the outside of the lip

        if (fx == NULL) {
            break;
        }
        for (j = 0; j < 3; j++) {
            f32 a = Rand_ZeroOne() * 2.0f * (f32)M_PI;
            f32 y = u.y * cosf(a) + v.y * sinf(a);

            if (y < bestY) {
                bestY = y;
                bestA = a;
            }
        }

        fx->type = RR_FX_DRIBBLE;
        fx->ofs.x = cosf(bestA) * rf;
        fx->ofs.y = sinf(bestA) * rf;
        fx->ofs.z = down;
        fx->pos.x = this->bodySphPos[3].x + (u.x * fx->ofs.x + v.x * fx->ofs.y + n.x * fx->ofs.z) * rim;
        fx->pos.y = this->bodySphPos[3].y + (u.y * fx->ofs.x + v.y * fx->ofs.y + n.y * fx->ofs.z) * rim;
        fx->pos.z = this->bodySphPos[3].z + (u.z * fx->ofs.x + v.z * fx->ofs.y + n.z * fx->ofs.z) * rim;
        fx->stick = 3 + (u8)Rand_ZeroFloat(CLAMP_MIN(hangMax, 0));
        fx->accel.y = -RR_FX_GRAVITY * k * 0.8f;
        fx->timer = fx->stick + 22;
        fx->scale = size * k * (0.7f + Rand_ZeroOne() * 0.5f) * 0.65f; // swells while it clings
    }
}

static void EnRr_UpdateFx(EnRr* this, PlayState* play) {
    Vec3f n;
    Vec3f u;
    Vec3f v;
    bool haveBasis = false;
    f32 rim = EnRr_MouthRimRadius(this);
    f32 floorY = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR) ? this->actor.floorHeight : -32000.0f;
    s32 i;

    for (i = 0; i < EN_RR_FX_COUNT; i++) {
        EnRrFx* fx = &this->fx[i];

        if (fx->type == RR_FX_NONE) {
            continue;
        }

        if (fx->stick > 0) {
            // Clinging: ride along with the lip, swell and start to sag.
            if (!haveBasis) {
                EnRr_MouthBasis(this, &n, &u, &v);
                haveBasis = true;
            }
            fx->stick--;
            fx->pos.x = this->bodySphPos[3].x + (u.x * fx->ofs.x + v.x * fx->ofs.y + n.x * fx->ofs.z) * rim;
            fx->pos.y = this->bodySphPos[3].y + (u.y * fx->ofs.x + v.y * fx->ofs.y + n.y * fx->ofs.z) * rim;
            fx->pos.z = this->bodySphPos[3].z + (u.z * fx->ofs.x + v.z * fx->ofs.y + n.z * fx->ofs.z) * rim;
            fx->scale *= 1.03f;
            Math_StepToF(&fx->stretch, 1.5f, 0.04f);
            if (fx->stick == 0) {
                // Lets go: a slight push off the lip.
                fx->vel.x = (u.x * fx->ofs.x + v.x * fx->ofs.y) * 0.4f;
                fx->vel.y = -0.3f;
                fx->vel.z = (u.z * fx->ofs.x + v.z * fx->ofs.y) * 0.4f;
            }
        } else {
            fx->pos.x += fx->vel.x;
            fx->pos.y += fx->vel.y;
            fx->pos.z += fx->vel.z;
            fx->vel.x += fx->accel.x;
            fx->vel.y += fx->accel.y;
            fx->vel.z += fx->accel.z;
            fx->vel.x *= 0.97f;
            fx->vel.z *= 0.97f;

            if (fx->type == RR_FX_DRIBBLE) {
                // Streaks out as it falls.
                Math_StepToF(&fx->stretch, 1.3f + CLAMP(-fx->vel.y * 0.12f, 0.0f, 1.0f), 0.1f);
            } else {
                fx->stretch = 1.0f + CLAMP(fabsf(fx->vel.y) * 0.06f, 0.0f, 0.6f);
            }

            if (fx->pos.y < floorY) {
                fx->type = RR_FX_NONE; // no splats
                continue;
            }
        }

        fx->timer--;
        if (fx->timer < 8) {
            fx->alpha = (u8)(RR_FX_ALPHA * CLAMP_MIN(fx->timer, 0) / 8);
        }
        if (fx->timer <= 0) {
            fx->type = RR_FX_NONE;
        }
    }
}

static void EnRr_DrawFx(EnRr* this, PlayState* play) {
    GraphicsContext* gfxCtx = play->state.gfxCtx;
    bool setup = false;
    s32 i;

    OPEN_DISPS(gfxCtx);
    Matrix_Push();

    for (i = 0; i < EN_RR_FX_COUNT; i++) {
        EnRrFx* fx = &this->fx[i];

        if (fx->type == RR_FX_NONE) {
            continue;
        }

        FrameInterpolation_RecordOpenChild(fx, fx->epoch);
        if (!setup) {
            Gfx_SetupDL_25Xlu2(gfxCtx);
            gSPSegment(POLY_XLU_DISP++, 0x08, SEGMENTED_TO_VIRTUAL(gEffBubble1Tex));
            setup = true;
        }
        gDPPipeSync(POLY_XLU_DISP++);
        gDPSetPrimColor(POLY_XLU_DISP++, 0, 0, RR_FX_PRIM_R, RR_FX_PRIM_G, RR_FX_PRIM_B, fx->alpha);
        gDPSetEnvColor(POLY_XLU_DISP++, RR_FX_ENV_R, RR_FX_ENV_G, RR_FX_ENV_B, fx->alpha);

        // gEffBubbleDL billboards itself, so this vertical stretch is in world space (drops hang and streak down).
        Matrix_Translate(fx->pos.x, fx->pos.y, fx->pos.z, MTXMODE_NEW);
        Matrix_Scale(fx->scale, fx->scale * fx->stretch, fx->scale, MTXMODE_APPLY);
        gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_XLU_DISP++, SEGMENTED_TO_VIRTUAL(gEffBubbleDL));
        FrameInterpolation_RecordCloseChild();
    }

    Matrix_Pop();
    CLOSE_DISPS(gfxCtx);
}

void EnRr_Update(Actor* thisx, PlayState* play) {
    EnRr* this = THIS;
    s16 i;

    this->frameCount++;

    this->prevScrollControl = this->scrollControl;
    if ((this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_GrabRuto) && this->grabState == RR_GRAB_CHEW) {
        // While chewing, the skin scrolls with the chew itself: fast through the squash, easing off at the peak.
        this->scrollControl += RR_CHEW_SCROLL_BASE + this->chewMotion * RR_CHEW_SCROLL_GAIN;
    } else if (this->stunTimer == 0) {
        // Dyanmic texture scroll based on phase velocity with an added sine element for more organic scroll.
        f32 scrollIncrement = Math_SinF(this->segMovePhase);
        f32 yIncrement = (f32)this->segPhaseVel / 896.0f;
        this->scrollControl += (1.0f + yIncrement + (scrollIncrement * yIncrement) / 4.5f) / 4.0f; // Convert for Draw.
    }

    s16 oldPhase = (s16)this->prevSegMovePhase;
    s16 currentPhase = (s16)this->segMovePhase;
    bool phaseCrossed = (this->stunTimer == 0) && ((oldPhase ^ currentPhase) < 0);

    if (phaseCrossed) {
        DECR(this->phaseCycleCount);
    }

    f32 range = (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL ? 500.0f : 350.0f) + this->actor.scale.y * 5000.0f;
    Player* player = GET_PLAYER(play);
    bool canApproach =
        (((this->actor.xyzDistToPlayerSq < SQ(range)) || (this->actor.isTargeted)) && !(player->swallowed));
    if ((this->actionFunc == EnRr_Approach && canApproach) && EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING &&
        this->actor.speedXZ == 0.0f) {
        EnRr_SetSpeed(this, RR_APPROACH_SPEED);
    }

    DECR(this->regrabTimer);
    DECR(this->reachCooldown);
    DECR(this->invincibilityTimer);

    f32 focus = this->bodySphPos[2].y - this->actor.world.pos.y;
    Actor_SetFocus(&this->actor, focus);

    EnRr_UpdateBodySegments(this, play);

    if (!EnRr_CollisionCheck(this, play)) {
        EnRr_PlayerCollisionCheck(this, play);
    }

    EnRr_DebugTestHook(this);
    EnRr_DebugTestTick(this);

    this->actionFunc(this, play);
    EnRr_UpdateMouthRatio(this);
    EnRr_SegAnimUpdate(this);
    EnRr_ReactionsUpdate(this);
    // Ceiling types drip now and then while idle or moving (on top of the approach drool).
    if ((EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) &&
        ((this->actionFunc == EnRr_Idle) || (this->actionFunc == EnRr_Approach)) &&
        (Rand_ZeroOne() < RR_FX_CEIL_DRIP_CHANCE)) {
        EnRr_SpawnDribbleExact(this, 1, RR_FX_DRIBBLE_SIZE * (0.7f + Rand_ZeroOne() * 0.3f), 18);
    }
    EnRr_UpdateFx(this, play);

    Math_StepToF(&this->stomachBulgeAmp, this->stomachBulgeTarget, 0.05f);
    if (this->hidePlayer) {
        // Player runs before enemies each frame, so setting this here holds through the draw.
        GET_PLAYER(play)->stateFlags2 |= PLAYER_STATE2_DISABLE_DRAW;
        EnRr_HidePlayerShadow(this, GET_PLAYER(play)); // in case something put it back
        // Undrawn, Player never updates his focus (it's set from his head in the draw), so it stays wherever he was
        // last drawn while the camera's lock-on keeps aiming from it. Keep it on him: head height over where he is.
        {
            Player* held = GET_PLAYER(play);

            held->actor.focus.pos = held->actor.world.pos;
            held->actor.focus.pos.y += held->ageProperties->unk_30 *
                                       ((EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL) ? 0.5f : 0.9f);
        }
    }

    f32 friction;
    if (this->actionFunc == EnRr_Approach) {
        // SYNCHRONIZED FRICTION:
        // Calculates exactly how many frames are in the current full-cycle wave. Both at this size's tempo, as
        // EnRr_AdvancePhase and EnRr_SetSpeed use them, so each step stops right as the next one starts.
        f32 fullCycleFrames = 65536.0f / (f32)MAX((s16)(this->segPhaseVel * RR_TEMPO(this)), 1);
        f32 startSpeed = RR_APPROACH_SPEED * RR_TEMPO(this);
        friction = startSpeed / fullCycleFrames;
    } else {
        friction = 0.15f;
    }

    Math_StepToF(&this->actor.speedXZ, 0.0f, friction);

    // ==========================================
    // CEILING TYPE EDGE DETECTION
    // ==========================================
    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_CEIL && this->actor.speedXZ != 0.0f) {
        Vec3f probeStart = this->actor.world.pos;
        Vec3f probeEnd;
        Vec3f probeHitPos;
        CollisionPoly* probePoly;
        s32 probeBgId;

        // Project a probe 30 units ahead
        f32 probeDist = 30.0f; 
        probeStart.x += Math_SinS(this->actor.world.rot.y) * probeDist;
        probeStart.z += Math_CosS(this->actor.world.rot.y) * probeDist;
        
        // FIX: Pull the origin down so it casts UP into the ceiling!
        probeStart.y -= 20.0f; 
        
        probeEnd = probeStart;
        probeEnd.y += 80.0f; // Extend the end point slightly to compensate

        // If the probe MISSES the ceiling, kill momentum!
        if (!BgCheck_EntityLineTest1(&play->colCtx, &probeStart, &probeEnd, &probeHitPos, &probePoly, false, false, true, true, &probeBgId)) {
            this->actor.speedXZ = 0.0f; 
        }
    }

    Actor_MoveXZGravity(&this->actor);

    EnRr_UpdateColliderHandler(this, play);
    EnRr_PushPlayerFromBody(this, play);

    if (this->actionFunc != EnRr_Death) {
        CollisionCheck_SetOC(play, &play->colChkCtx, &this->cylinder.base);
        CollisionCheck_SetAC(play, &play->colChkCtx, &this->mouthTris.base);
        CollisionCheck_SetAC(play, &play->colChkCtx, &this->bodySph.base);
        CollisionCheck_SetOC(play, &play->colChkCtx, &this->bodySph.base);
    } else {
        this->mouthTris.base.acFlags &= ~AC_HIT;
        this->cylinder.base.ocFlags1 &= ~OC1_HIT;
        this->bodySph.base.ocFlags1 &= ~OC1_HIT;
        this->cylinder.base.acFlags &= ~AC_HIT;
        this->bodySph.base.acFlags &= ~AC_HIT;
    }

    Collider_UpdateCylinder(&this->actor, &this->cylinder);

    if (EN_RR_GET_ORIENTATION(this) == RR_ORIENT_FLOOR) {
        Actor_UpdateBgCheckInfo(play, &this->actor, 15.0f, this->cylinder.dim.radius, this->heightRef,
                                0x1 | 0x4 | 0x8 | 0x10 | 0x40);
    } else {
        // Check if inverted Like Like is not touching a ceiling. If timer expires, switch params to normal.
        Actor_UpdateBgCheckInfo(play, &this->actor, -30.0f, this->cylinder.dim.radius, 2.5f,
                                0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x40);

        Vec3f rayStart = this->actor.world.pos;
        
        rayStart.y -= 20.0f; 
        
        Vec3f rayEnd = rayStart;
        rayEnd.y += 80.0f; 
        
        Vec3f hitPos;
        CollisionPoly* poly;
        s32 bgId;

        if (this->fallTimer <= 5 && BgCheck_EntityLineTest1(&play->colCtx, &rayStart, &rayEnd, &hitPos, &poly, false, false, true, true, &bgId)) {
            
            if (this->frameCount < 5) {
                this->actor.world.pos.y = hitPos.y;
                this->actor.velocity.y = 0.0f;
            } else {
                if (this->actor.world.pos.y >= hitPos.y) {
                    this->actor.world.pos.y = hitPos.y; 
                    this->actor.velocity.y = 0.0f;      
                }
            }
            this->fallTimer = 0;
        } else {
            this->fallTimer++;
        }
        if (this->fallTimer > 10) {
            Math_SmoothStepToS(&this->actor.world.rot.z, 0x0, 8, 0x800, 0x200);
            this->actor.shape.rot.z = this->actor.world.rot.z;
            this->actor.shape.yOffset = this->heightRef;
            if (this->actor.velocity.y > 0.0f) {
                this->actor.velocity.y -= 0.25f;
            }
            this->actor.gravity = -0.4f;
            if (this->actor.world.rot.z == 0) {
                this->actor.shape.shadowDraw = NULL;
                this->actor.params &= ~(1 << 6); // Change orientation to floor type
            }
        }
    }

    EnRr_GenerateWaterEffects(this, play);

    if (this->ocPlayerTimer > 0) {
        Player* player = GET_PLAYER(play);

        if (!(player->swallowed)) {
            this->ocPlayerTimer--;
            if (this->ocPlayerTimer == 0) {
                this->cylinder.base.ocFlags1 |= OC1_TYPE_PLAYER;
                this->bodySph.base.ocFlags1 |= OC1_TYPE_PLAYER;
            }
        }
    }

    if (this->stunTimer == 0) {
        EnRr_UpdateStepToTargets(this, play);
    }
    EnRr_GrabPlaceHeadFirst(this, play);
}

// ==========================================
// RENDER FOUNDATION
// ==========================================
// Design rule: ring geometry is built once into static arrays and shared by every Like Like.
// All animation (sway, squash, reach, bulges, etc.) must go through the per-ring matrices (segMtx).
// Only data that depends on per-frame state (mouth decal UVs, stomach radius) is built per frame.
//
// Vertex cache: libultraship's interpreter holds 64 vertices (MAX_VERTICES in libultraship
// include/fast/interpreter.h) and does NOT bounds-check G_VTX. The rolling ring buffer below uses
// slots 0-49 (two blocks of RR_RING_VTX). Never load past slot 63.

// Rings per segment, chosen so the total ring count stays ~33 whatever the segment count (8 at 4 segments).
#define RR_RINGS_PER_GAP ((32 / (EN_RR_BODY_SEG_COUNT - 1)) < 2 ? 2 : (32 / (EN_RR_BODY_SEG_COUNT - 1)))
#define RR_MAX_VISUAL_RINGS ((EN_RR_BODY_SEG_COUNT - 1) * RR_RINGS_PER_GAP + 1)
#define RR_RING_SIDES 24
#define RR_RING_VTX (RR_RING_SIDES + 1) // +1 duplicates vertex 0 with wrapped UVs
#define RR_LIP_SIDES 48
#define RR_LIP_VTX (RR_LIP_SIDES + 1)
#define RR_CAP_VTX (1 + RR_RING_VTX)
#define RR_MOUTH_RING_VTX 49
#define RR_MOUTH_VTX (3 * RR_MOUTH_RING_VTX) // void (0-48), mid lips (49-97), outer lips (98-146)
#define RR_SLOT_BLOCK_A 0
#define RR_SLOT_BLOCK_B RR_RING_VTX
#define RR_BASE_RADIUS 2142.857143f
#define RR_THROAT_Y -325.0f
// ---- Mouth model ----
// The original lips (six lobes, the outer ring) with the petal valleys removed. The opening is a six-pointed
// star whose points line up with the lobes, and its size is a ratio of the lip radius that depends on the action
// (measured from the remake), lerped by how open the mouth segment's scale is. Inside, a short dark wall runs down
// into the throat, which is the stomach tube.
#define RR_MOUTH_SHUT_SCALE 0.5f    // mouth scale at or below which the opening is at its action's minimum
#define RR_MOUTH_WIDE_SCALE 1.9f    // mouth scale for the action's widest opening (the prep)
// Opening ratio = star point radius / lip radius at a lobe. {min, max} per action:
#define RR_MOUTH_RATIO_REST_MIN 0.0f    // idle / approach: shut, barely parted
#define RR_MOUTH_RATIO_REST_MAX 0.12f
#define RR_MOUTH_RATIO_STRIKE_MIN 0.0f  // reach + lunge: wide star, points ~2/3 of the way out
#define RR_MOUTH_RATIO_STRIKE_MAX 0.51f  // was 0.68: -25%, the widest opening clipped during the lunge
#define RR_MOUTH_RATIO_GRAB_MIN 0.04f   // holding: a pinhole while chewing, a small gap on the bounces/spit
#define RR_MOUTH_RATIO_GRAB_MAX 0.25f
#define RR_MOUTH_RATIO_THROW_MIN 0.0f   // spitting out: as wide as the strike
#define RR_MOUTH_RATIO_THROW_MAX 0.453f  // was 0.68: keeps the throw's opening where it was after the gain went up
#define RR_MOUTH_RATIO_DEATH_MIN 0.1f
#define RR_MOUTH_RATIO_DEATH_MAX 0.5f
#define RR_MOUTH_RATIO_STEP 0.06f       // per frame, when the action changes
#define RR_MOUTH_OPEN_GAIN 1.6875f      // all of the ratios above, x this (was 1.125; +50%)
#define RR_MOUTH_EDGE_MAX 0.9f          // the star's points never go past this share of the lip radius at a lobe
#define RR_MOUTH_EDGE_UNIT 1000.0f      // the edge ring is built at this point radius and scaled by its matrix
#define RR_GULLET_FOLLOW 0.85f          // gullet top radius, x the opening's average radius
#define RR_GULLET_MIN_R 0.06f           // gullet top radius when shut, x RR_BASE_RADIUS
#define RR_GULLET_MAX_R 0.75f
#define RR_GULLET_EDGE_R 130            // colour at the opening's edge (darkish red)...
#define RR_GULLET_EDGE_G 30
#define RR_GULLET_EDGE_B 28
#define RR_GULLET_TOP_R 100             // ...where the inner wall joins the gullet...
#define RR_GULLET_TOP_G 22
#define RR_GULLET_TOP_B 22
#define RR_GULLET_FADE_POW 1.0f         // ...fading to black at the bottom (>1 keeps more of the red up high)
#define RR_GULLET_JOIN_RINGS 3          // the inner wall joins the gullet this many visual rings below the mouth
#define RR_MOUTH_UV_DENSITY 0.73f       // texture units per local unit on the lips and inner wall: matches the
                                        // lips' around-the-mouth mapping (6144 over the lip ring), so texels stay square
#define RR_MOUTH_LIP_R 0.75f            // lip (outer ring) radius at a lobe, x RR_BASE_RADIUS
#define RR_MOUTH_STAR_INNER 0.4f        // star radius in the seams, x its point radius (was 0.5)
#define RR_MOUTH_STAR_ROT 0.0f          // star rotation, degrees (0 = points on the lobes; 30 = points in the seams)
#define RR_MOUTH_EDGE_DROP 220.0f       // the opening edge rolls this far down as it opens
#define RR_MOUTH_THROAT_R 0.2f          // throat radius where the inner wall meets the stomach, x RR_BASE_RADIUS
#define RR_LIP_BANDS 4                  // rings across the lips, opening edge to outer lips (was 1 band)
#define RR_LIP_ROLL 70.0f               // the lips' middle rises this far above a straight line: a rolled lip
#define RR_WALL_BANDS 3                 // rings down the inner wall, opening edge to gullet (was 1 band)
#define RR_WALL_DEPTH 0.7f              // the inner rings go down this share of the way to the gullet join...
#define RR_WALL_EASE 2.0f               // ...narrowing quickly below the edge, then running into the throat
#define RR_MOUTH_XF_RINGS ((RR_LIP_BANDS - 1) + (RR_WALL_BANDS - 1))

static Vtx sRrBodyVtx[(RR_MAX_VISUAL_RINGS - 1) * RR_RING_VTX]; // 24-vert rings 0 .. numVisualRings-2

// The jiggle state in the header has to cover every visual ring.
typedef char EnRrJiggleRingsCheck[(RR_MAX_VISUAL_RINGS <= EN_RR_JIGGLE_RINGS) ? 1 : -1];

// ---- Per-ring jiggle ----
// Each visual ring chases its posed rotation, height and scale through its own spring, so motion ripples up the
// body, lags a touch and overshoots when it stops. Stiffer at the base, looser toward the mouth.
// AMT is how much of the spring's offset is shown (0 = off, 1 = full); rotation is kept partial so a fast
// lunge still lands where it is aimed.
#define RR_JIGGLE_K_BASE 0.55f
#define RR_JIGGLE_K_TOP 0.28f
#define RR_JIGGLE_DAMP 0.70f
#define RR_JIGGLE_ROT_AMT 0.3f
#define RR_JIGGLE_HEIGHT_AMT 0.3f
#define RR_JIGGLE_SCALE_AMT 0.5f

// ---- Skin stretch ----
// The texture's V follows the body's real length instead of the ring index, so the skin pattern stretches
// over a bulge and bunches in a squash. 0 = old mapping, 1 = full. Off: both patterns share the vertex UVs, so
// this stretches pattern 1 too (a pattern-2-only version needed a second body pass and was reverted).
#define RR_SKIN_STRETCH_AMT 0.0f
static Vtx sRrLipVtx[RR_LIP_VTX];                                // 48-vert top lip ring
static Vtx sRrCapVtx[RR_CAP_VTX];                                // bottom cap: tip + perimeter
static Vtx sRrMouthBaseVtx[RR_MOUTH_VTX];                        // mouth recess base rings
// Triangle strips between two loaded rings. A: lower ring in block A, upper in block B. B: the reverse.
static Gfx sRrStripAB[RR_RING_SIDES + 1];
static Gfx sRrStripBA[RR_RING_SIDES + 1];
static s32 sRrStaticNumRings = 0; // numVisualRings the static data was built for (0 = not built)

static void EnRr_BuildStrip(Gfx* dl, s32 lo, s32 hi) {
    s32 v;

    // Same winding as the original chunked loops: (lo, hi, lo+1), (lo+1, hi, hi+1)
    for (v = 0; v < RR_RING_SIDES; v++) {
        gSP2Triangles(dl++, lo + v, hi + v, lo + v + 1, 0, lo + v + 1, hi + v, hi + v + 1, 0);
    }
    gSPEndDisplayList(dl++);
}

static void EnRr_BuildStaticGeometry(s32 numVisualRings) {
    const float baseRadius = RR_BASE_RADIUS;
    const float throatY = RR_THROAT_Y;
    s32 ringsPerGap = RR_RINGS_PER_GAP;
    s32 seg;
    s32 v;

    if (numVisualRings > RR_MAX_VISUAL_RINGS) {
        numVisualRings = RR_MAX_VISUAL_RINGS;
    }

    // ==========================================
    // BOTTOM CAP (tip + perimeter ring)
    // ==========================================
    sRrCapVtx[0].n.ob[0] = 0;
    sRrCapVtx[0].n.ob[1] = 200;
    sRrCapVtx[0].n.ob[2] = 0;
    sRrCapVtx[0].n.flag = 0;
    sRrCapVtx[0].n.tc[0] = 384;
    sRrCapVtx[0].n.tc[1] = 0;
    sRrCapVtx[0].n.n[0] = 0;
    sRrCapVtx[0].n.n[1] = -127; // Center points straight down
    sRrCapVtx[0].n.n[2] = 0;
    sRrCapVtx[0].n.a = 255;

    for (v = 0; v <= RR_RING_SIDES; v++) {
        float angle = ((float)v / RR_RING_SIDES) * (2.0f * (float)M_PI);
        float x = cosf(angle) * baseRadius;
        float z = sinf(angle) * baseRadius;
        float repProgress = (angle / (2.0f * (float)M_PI)) * 6.0f;
        float waveUV = fabsf(fmodf(repProgress, 1.0f) - 0.5f) * 2.0f;
        float normalY = 15.0f;
        float fullLen = sqrtf(x * x + normalY * normalY + z * z);
        Vtx* vtx = &sRrCapVtx[1 + v];

        vtx->n.ob[0] = (s16)x;
        vtx->n.ob[1] = 0;
        vtx->n.ob[2] = (s16)z;
        vtx->n.flag = 0;
        vtx->n.tc[0] = (s16)(256.0f + (waveUV * 256.0f));
        vtx->n.tc[1] = 256;
        // Push normals outward so the light rolls over the edge smoothly
        vtx->n.n[0] = (s8)((x / fullLen) * 127.0f);
        vtx->n.n[1] = (s8)((normalY / fullLen) * 127.0f);
        vtx->n.n[2] = (s8)((z / fullLen) * 127.0f);
        vtx->n.a = 255;
    }

    // ==========================================
    // BODY: 24-vertex rings
    // ==========================================
    {
        s32 finalSegmentStart = (numVisualRings - 1) - ringsPerGap;

        for (seg = 0; seg < numVisualRings - 1; seg++) {
            s32 offset = seg * RR_RING_VTX;
            float progress = (float)seg / (numVisualRings - 1);
            float morphIntensity = powf(progress, 4.0f);
            float minPinchFactor = 1.0f - (0.5f * morphIntensity);
            float maxLobeFactor = 1.0f - (0.25f * morphIntensity);
            float r_min = baseRadius * minPinchFactor;
            float r_max = baseRadius * maxLobeFactor;

            for (v = 0; v <= RR_RING_SIDES; v++) {
                Vtx* vtx = &sRrBodyVtx[offset + v];
                float angle = ((float)v / RR_RING_SIDES) * (2.0f * (float)M_PI);
                float rawWave = cosf(6.0f * angle);
                float sign = (rawWave > 0.0f) ? 1.0f : -1.0f;
                float wave = sign * powf(fabsf(rawWave), 1.5f);
                float radius = 0.5f * (r_min + r_max) + 0.5f * (r_max - r_min) * wave;
                float yOffset = 0.0f;
                float x;
                float z;
                float normalY;
                float fullLen;

                if (seg >= finalSegmentStart) {
                    float lipProgress = (float)(seg - finalSegmentStart) / ringsPerGap;
                    float lipEase = lipProgress * lipProgress * (3.0f - 2.0f * lipProgress);
                    float heightMod = (wave + 1.0f) * 0.5f;

                    yOffset = lipEase * heightMod * 375.0f;
                }

                x = cosf(angle) * radius;
                z = sinf(angle) * radius;
                normalY = 15.0f + (morphIntensity * 65.0f);
                fullLen = sqrtf(x * x + normalY * normalY + z * z);

                vtx->n.ob[0] = (s16)x;
                vtx->n.ob[1] = (s16)yOffset;
                vtx->n.ob[2] = (s16)z;
                vtx->n.flag = 0;
                vtx->n.tc[0] = (s16)(((float)v / RR_RING_SIDES) * 6144.0f + 512.0f);
                vtx->n.tc[1] = (s16) - (progress * 2048.0f);
                vtx->n.n[0] = (s8)((x / fullLen) * 127.0f);
                vtx->n.n[1] = (s8)((normalY / fullLen) * 127.0f);
                vtx->n.n[2] = (s8)((z / fullLen) * 127.0f);
                vtx->n.a = 255;
            }
        }
    }

    // ==========================================
    // BODY: 48-vertex top lip
    // ==========================================
    {
        float r_min = baseRadius * 0.5f;
        float r_max = baseRadius * 0.75f;

        for (v = 0; v <= RR_LIP_SIDES; v++) {
            Vtx* vtx = &sRrLipVtx[v];
            float angle = ((float)v / RR_LIP_SIDES) * (2.0f * (float)M_PI);
            float rawWave = cosf(6.0f * angle);
            float sign = (rawWave > 0.0f) ? 1.0f : -1.0f;
            float wave = sign * powf(fabsf(rawWave), 1.5f);
            float radius = 0.5f * (r_min + r_max) + 0.5f * (r_max - r_min) * wave;
            float heightMod = (wave + 1.0f) * 0.5f;
            float yOffset = heightMod * 375.0f;
            float x = cosf(angle) * radius;
            float z = sinf(angle) * radius;
            float normalY = 80.0f;
            float fullLen = sqrtf(x * x + normalY * normalY + z * z);

            vtx->n.ob[0] = (s16)x;
            vtx->n.ob[1] = (s16)yOffset;
            vtx->n.ob[2] = (s16)z;
            vtx->n.flag = 0;
            vtx->n.tc[0] = (s16)(((float)v / RR_LIP_SIDES) * 6144.0f + 512.0f);
            vtx->n.tc[1] = -2048;
            vtx->n.n[0] = (s8)((x / fullLen) * 127.0f);
            vtx->n.n[1] = (s8)((normalY / fullLen) * 127.0f);
            vtx->n.n[2] = (s8)((z / fullLen) * 127.0f);
            vtx->n.a = 255;
        }
    }

    // ==========================================
    // MOUTH RECESS: base rings (void, mid lips, outer lips)
    // ==========================================
    for (v = 0; v < RR_MOUTH_RING_VTX; v++) {
        float angle = ((float)v / 48.0f) * (2.0f * (float)M_PI);
        float sCoord = ((angle / (2.0f * (float)M_PI)) * 6144.0f) + 512.0f;
        float dirX = cosf(angle);
        float dirZ = sinf(angle);

        // THE WRINKLE GENERATOR
        float rawWave = cosf(6.0f * angle);
        float waveSign = (rawWave > 0.0f) ? 1.0f : -1.0f;
        float bodyWave = waveSign * powf(fabsf(rawWave), 1.5f);
        float heightMod = (bodyWave + 1.0f) * 0.5f;

        // RING 2: OUTER LIPS (The Feathered Edge)
        {
            float r_min_out = baseRadius * 0.5f;
            float r_max_out = baseRadius * 0.75f;
            float radius_out = 0.5f * (r_min_out + r_max_out) + 0.5f * (r_max_out - r_min_out) * bodyWave;
            float yOffset_out = heightMod * 375.0f;
            // Normal: Pointing Up and Outward
            float nx = dirX * 0.7f;
            float ny = 1.0f;
            float nz = dirZ * 0.7f;
            float len = sqrtf(nx * nx + ny * ny + nz * nz);
            Vtx* vtx = &sRrMouthBaseVtx[2 * RR_MOUTH_RING_VTX + v];

            vtx->n.ob[0] = (s16)(dirX * radius_out);
            vtx->n.ob[1] = (s16)yOffset_out;
            vtx->n.ob[2] = (s16)(dirZ * radius_out);
            vtx->n.flag = 0;
            vtx->n.tc[0] = (s16)sCoord;
            vtx->n.tc[1] = 0;
            vtx->n.n[0] = (s8)((nx / len) * 127.0f);
            vtx->n.n[1] = (s8)((ny / len) * 127.0f);
            vtx->n.n[2] = (s8)((nz / len) * 127.0f);
            vtx->n.a = 255;
        }

        // RING 1: MID LIPS (The Sharpened Trough)
        {
            float repProgress = (angle / (2.0f * (float)M_PI)) * 6.0f;
            float phase = fmodf(repProgress, 1.0f);
            float rawPulse = fabsf(phase - 0.5f) * 2.0f;
            float starPulse = powf(rawPulse, 0.35f);
            float incircleRadius = baseRadius * 0.05f;
            float starPeakRadius = baseRadius * 0.25f;
            float r_mid = incircleRadius + (starPulse * (starPeakRadius - incircleRadius));
            float starPeakY = 0.0f;
            float incircleY = throatY + 25.0f;
            float yOffset_mid = incircleY + (starPulse * (starPeakY - incircleY));
            // Normal: Pointing Up and slightly Inward into the trough
            float nx = -dirX * 0.3f;
            float ny = 1.0f;
            float nz = -dirZ * 0.3f;
            float len = sqrtf(nx * nx + ny * ny + nz * nz);
            Vtx* vtx = &sRrMouthBaseVtx[1 * RR_MOUTH_RING_VTX + v];

            vtx->n.ob[0] = (s16)(dirX * r_mid);
            vtx->n.ob[1] = (s16)yOffset_mid;
            vtx->n.ob[2] = (s16)(dirZ * r_mid);
            vtx->n.flag = 0;
            vtx->n.tc[0] = (s16)sCoord;
            vtx->n.tc[1] = 256;
            vtx->n.n[0] = (s8)((nx / len) * 127.0f);
            vtx->n.n[1] = (s8)((ny / len) * 127.0f);
            vtx->n.n[2] = (s8)((nz / len) * 127.0f);
            vtx->n.a = 255;
        }

        // RING 0: THE DARK VOID (The Steep Drop-Off)
        {
            float voidRadius = 1.0f;
            // Normal: Pointing strongly Inward and slightly Up (the steep drop)
            float nx = -dirX * 1.5f;
            float ny = 1.0f;
            float nz = -dirZ * 1.5f;
            float len = sqrtf(nx * nx + ny * ny + nz * nz);
            Vtx* vtx = &sRrMouthBaseVtx[v];

            vtx->n.ob[0] = (s16)(dirX * voidRadius);
            vtx->n.ob[1] = (s16)throatY;
            vtx->n.ob[2] = (s16)(dirZ * voidRadius);
            vtx->n.flag = 0;
            vtx->n.tc[0] = (s16)sCoord;
            vtx->n.tc[1] = 1280;
            vtx->n.n[0] = (s8)((nx / len) * 127.0f);
            vtx->n.n[1] = (s8)((ny / len) * 127.0f);
            vtx->n.n[2] = (s8)((nz / len) * 127.0f);
            vtx->n.a = 255;
        }
    }

    // ==========================================
    // TRIANGLE STRIPS
    // ==========================================
    EnRr_BuildStrip(sRrStripAB, RR_SLOT_BLOCK_A, RR_SLOT_BLOCK_B);
    EnRr_BuildStrip(sRrStripBA, RR_SLOT_BLOCK_B, RR_SLOT_BLOCK_A);

    sRrStaticNumRings = numVisualRings;
}

// The strip between ring r-1 and ring r, given which slot block ring r was just loaded into.
#define RR_STRIP_FOR(curBlock) (((curBlock) == RR_SLOT_BLOCK_B) ? sRrStripAB : sRrStripBA)

// Scroll step (in tile-size units) since the last game frame, for the interpolated scroll path
// (Gfx_TexScrollEx / Gfx_TwoTexScrollEx). div matches any divisor applied to the scroll value.
// Clamped so a sudden jump in scrollControl can't smear across the interpolated frames.
static s32 EnRr_ScrollStep(EnRr* this, u32 div) {
    s32 cur = (s32)((u32)(this->scrollControl * 4.0f) / div);
    s32 prev = (s32)((u32)(this->prevScrollControl * 4.0f) / div);
    s32 step = cur - prev;
    return CLAMP(step, -32, 32);
}

static f32 EnRr_JiggleAxis(EnRrRingJiggle* jig, s32 axis, f32 target, f32 k, f32 amt, bool reset, bool step) {
    if (reset) {
        jig->pos[axis] = target;
        jig->vel[axis] = 0.0f;
    } else if (step) {
        jig->vel[axis] = jig->vel[axis] * RR_JIGGLE_DAMP + (target - jig->pos[axis]) * k;
        jig->pos[axis] += jig->vel[axis];
    }
    return target + amt * (jig->pos[axis] - target);
}

// This frame's copy of the body rings: the static ring profile, with V coordinates that follow the skin's stretch. ringScale/ringH are each visual ring's scale and height
// (ring 0 is the base).
static Vtx* EnRr_BuildBodyVtx(EnRr* this, PlayState* play, s32 numVisualRings, const f32* ringScale,
                              const f32* ringH) {
    s32 numBodyRings = numVisualRings - 1;
    s32 lastRing = numVisualRings - 1;
    Vtx* out = Graph_Alloc(play->state.gfxCtx, numBodyRings * RR_RING_VTX * sizeof(Vtx));
    f32 rho[RR_MAX_VISUAL_RINGS];
    f32 arc[RR_MAX_VISUAL_RINGS];
    s32 r;
    s32 v;

    // Mean radius of each ring (the same taper EnRr_BuildStaticGeometry uses), and running length up the side.
    for (r = 0; r < numVisualRings; r++) {
        f32 progress = (f32)r / lastRing;

        rho[r] = RR_BASE_RADIUS * (1.0f - 0.375f * SQ(SQ(progress))) * ringScale[r];
    }
    arc[0] = 0.0f;
    for (r = 1; r < numVisualRings; r++) {
        arc[r] = arc[r - 1] + sqrtf(SQ(ringH[r] - ringH[r - 1]) + SQ(rho[r] - rho[r - 1]));
    }

    for (r = 0; r < numBodyRings; r++) {
        f32 progress = (f32)r / lastRing;
        f32 skinV = progress;

        if (arc[lastRing] > 1.0f) {
            skinV += RR_SKIN_STRETCH_AMT * (arc[r] / arc[lastRing] - progress);
        }
        for (v = 0; v < RR_RING_VTX; v++) {
            Vtx* dst = &out[r * RR_RING_VTX + v];

            *dst = sRrBodyVtx[r * RR_RING_VTX + v]; // static normals, unshaded
            dst->n.tc[1] = (s16)(-(skinV * 2048.0f));
        }
    }

    return out;
}

// Shared skin material for the bottom cap, body and mouth base (all on POLY_OPA).
static void EnRr_SetupSkinMaterial(EnRr* this, PlayState* play, u32 scrollFactor) {
    OPEN_DISPS(play->state.gfxCtx);

    Gfx_SetupDL_25Opa(play->state.gfxCtx);

    gSPClearGeometryMode(POLY_OPA_DISP++, G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR);
    gSPSetGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_SHADING_SMOOTH);
    gSPTexture(POLY_OPA_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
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
                   Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 0, 0, 16, 16, 1, 0, (-scrollFactor) & 0x7F, 16, 16, 0,
                                      0, 0, -EnRr_ScrollStep(this, 1)));

    CLOSE_DISPS(play->state.gfxCtx);
}

// Requires: EnRr_SetupSkinMaterial. Leaves back-face culling on (from setup DL 25).
void EnRr_DrawBottomCap(EnRr* this, PlayState* play, Mtx* segMtx) {
    s32 v;

    OPEN_DISPS(play->state.gfxCtx);

    gSPMatrix(POLY_OPA_DISP++, &segMtx[0], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPVertex(POLY_OPA_DISP++, sRrCapVtx, RR_CAP_VTX, 0);
    for (v = 0; v < RR_RING_SIDES; v += 2) {
        gSP2Triangles(POLY_OPA_DISP++, 0, v + 1, v + 2, 0, 0, v + 2, v + 3, 0);
    }

    CLOSE_DISPS(play->state.gfxCtx);
}

// Requires: EnRr_SetupSkinMaterial.
// Rolling vertex buffer: each ring is transformed once, alternating between slot blocks A and B.
void EnRr_DrawBody(EnRr* this, PlayState* play, Mtx* segMtx, s32 numVisualRings, Vtx* bodyVtx) {
    s32 numBodyRings = numVisualRings - 1; // rings 0 .. numVisualRings-2 use the 24-vert profile
    s32 r;
    s32 v;
    s32 h;
    s32 lastBlock = RR_SLOT_BLOCK_A;
    s32 freeBlock;

    OPEN_DISPS(play->state.gfxCtx);

    if (this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_ThrowPlayer ||
        this->actionFunc == EnRr_GrabRuto || this->actionFunc == EnRr_ThrowRuto) {
        gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    } else {
        gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    }

    // ==========================================
    // STANDARD 24-TO-24 RINGS
    // ==========================================
    for (r = 0; r < numBodyRings; r++) {
        s32 curBlock = (r & 1) ? RR_SLOT_BLOCK_B : RR_SLOT_BLOCK_A;

        gSPMatrix(POLY_OPA_DISP++, &segMtx[r], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(POLY_OPA_DISP++, &bodyVtx[r * RR_RING_VTX], RR_RING_VTX, curBlock);
        if (r > 0) {
            gSPDisplayList(POLY_OPA_DISP++, RR_STRIP_FOR(curBlock));
        }
        lastBlock = curBlock;
    }

    // ==========================================
    // 24-TO-48 LOD ZIPPER
    // ==========================================
    // The last 24-vert ring stays loaded in lastBlock. The 48-vert lip is loaded in two overlapping
    // 25-vert halves (lip verts 0-24, then 24-48) into the other block.
    // Pattern per bottom quad: 1 bottom edge connects to 3 top vertices.
    freeBlock = (lastBlock == RR_SLOT_BLOCK_A) ? RR_SLOT_BLOCK_B : RR_SLOT_BLOCK_A;
    gSPMatrix(POLY_OPA_DISP++, &segMtx[numVisualRings - 1], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);

    for (h = 0; h < 2; h++) {
        gSPVertex(POLY_OPA_DISP++, &sRrLipVtx[h * (RR_LIP_SIDES / 2)], RR_LIP_SIDES / 2 + 1, freeBlock);

        for (v = h * (RR_RING_SIDES / 2); v < (h + 1) * (RR_RING_SIDES / 2); v++) {
            s32 b_curr = lastBlock + v;
            s32 b_next = lastBlock + v + 1;
            s32 t_local = (v * 2) - (h * (RR_LIP_SIDES / 2));
            s32 t_curr = freeBlock + t_local;
            s32 t_mid = freeBlock + t_local + 1;
            s32 t_next = freeBlock + t_local + 2;

            gSP1Triangle(POLY_OPA_DISP++, b_curr, t_curr, t_mid, 0);
            gSP2Triangles(POLY_OPA_DISP++, b_curr, t_mid, b_next, 0, b_next, t_mid, t_next, 0);
        }
    }

    CLOSE_DISPS(play->state.gfxCtx);
}

// How open the mouth segment's scale is, 0 (shut) .. 1 (widest).
static f32 EnRr_MouthOpen(EnRr* this) {
    f32 hole = this->bodySegs[this->bodySegCount].scale + this->bodySegs[this->bodySegCount].scaleOfs;

    return CLAMP((hole - RR_MOUTH_SHUT_SCALE) / (RR_MOUTH_WIDE_SCALE - RR_MOUTH_SHUT_SCALE), 0.0f, 1.0f);
}

// Opening ratio (star point radius / lip radius) for the current action and mouth scale.
static f32 EnRr_MouthRatio(EnRr* this) {
    return (this->mouthRatioMin + (this->mouthRatioMax - this->mouthRatioMin) * EnRr_MouthOpen(this)) *
           RR_MOUTH_OPEN_GAIN;
}

// Widest the ratio gets (the strike), for normalising.
// Kept at the old strike max (0.68) so the edge's drop and the other actions' openings look as they did.
#define RR_MOUTH_RATIO_WIDEST (0.68f * RR_MOUTH_OPEN_GAIN)

// Throat radius where the inner wall meets the stomach (shared with EnRr_DrawStomach).
// It follows the opening: about its average radius (the star averages ~0.78 of its point radius).
// Holding adult Link in a small one (EnRr_GrabPlaceHeadFirst): the opening's average radius is RR_SMALL_ADULT_MOUTH
// of his collider radius. The star averages ~0.73 of its point radius. In mouth space (the mouth ring's scale).
static bool EnRr_SmallAdultOpen(EnRr* this) {
    return EN_RR_SMALL_ADULT(this) && (this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_ThrowPlayer) &&
           GET_PLAYER(gPlayState)->actor.parent == &this->actor;
}

#define RR_STAR_AVG (RR_MOUTH_STAR_INNER + (1.0f - RR_MOUTH_STAR_INNER) * 0.55f)

static f32 EnRr_SmallAdultPointR(EnRr* this) {
    Player* player = GET_PLAYER(gPlayState);
    EnRrStruct* mouth = &this->bodySegs[this->bodySegCount];
    f32 ringScale = CLAMP_MIN((mouth->scale + mouth->scaleOfs) * (1.0f + mouth->scaleMod), 0.05f);

    return (player->cylinder.dim.radius * RR_SMALL_ADULT_MOUTH / RR_STAR_AVG) /
           (CLAMP_MIN(this->actor.scale.x, 0.0001f) * ringScale);
}

// The mouth ring's smallest scale that fits that opening inside the lips (points at RR_MOUTH_EDGE_MAX of them).
static f32 EnRr_SmallAdultMouthScale(EnRr* this, Player* player) {
    f32 pointWorld = player->cylinder.dim.radius * RR_SMALL_ADULT_MOUTH / RR_STAR_AVG;

    return pointWorld / (RR_BASE_RADIUS * RR_MOUTH_LIP_R * RR_MOUTH_EDGE_MAX * CLAMP_MIN(this->actor.scale.x, 0.0001f));
}

static f32 EnRr_MouthThroatR(EnRr* this) {
    f32 pointR = EnRr_SmallAdultOpen(this) ? EnRr_SmallAdultPointR(this)
                                           : EnRr_MouthRatio(this) * RR_BASE_RADIUS * RR_MOUTH_LIP_R;
    f32 avgR = pointR * (RR_MOUTH_STAR_INNER + (1.0f - RR_MOUTH_STAR_INNER) * 0.55f);

    return CLAMP(avgR * RR_GULLET_FOLLOW, RR_BASE_RADIUS * RR_GULLET_MIN_R, RR_BASE_RADIUS * RR_GULLET_MAX_R);
}

// The opening's point radius and how far its edge has dropped, in mouth space. Used to build the edge's matrix
// (EnRr_Draw), so size and drop are interpolated like the rest of the body.
static void EnRr_MouthEdgeParams(EnRr* this, f32* outPointR, f32* outEdgeY) {
    f32 ratio = EnRr_MouthRatio(this);
    f32 drop = CLAMP(ratio / RR_MOUTH_RATIO_WIDEST, 0.0f, 1.0f);
    // Capped at the lobes, where the points sit; the rest of the star stays well inside the lips there.
    f32 maxR = RR_BASE_RADIUS * RR_MOUTH_LIP_R * RR_MOUTH_EDGE_MAX;

    drop = drop * drop * (3.0f - 2.0f * drop);
    *outPointR = CLAMP(ratio * RR_BASE_RADIUS * RR_MOUTH_LIP_R, 1.0f, maxR);
    if (EnRr_SmallAdultOpen(this)) {
        *outPointR = CLAMP(EnRr_SmallAdultPointR(this), 1.0f, maxR);
        drop = 1.0f;
    }
    *outEdgeY = -RR_MOUTH_EDGE_DROP * drop;
}

// Height (mouth space) of the inner wall at u (0 = opening edge, 1 = gullet join). The join itself is the gullet's
// ring, wherever the body puts it; the rings in between stop short of it so they can't fold past it.
static f32 EnRr_MouthWallY(EnRr* this, s32 numVisualRings, f32 u, f32 openY) {
    f32 bottom = -(f32)RR_GULLET_JOIN_RINGS * EnRr_BodyRestLength(this) / (numVisualRings - 1) * RR_WALL_DEPTH;

    bottom = MIN(bottom, openY - 50.0f);
    return openY + (bottom - openY) * u;
}

// How far in (0 = star edge, 1 = throat) the inner wall is at u.
static f32 EnRr_MouthWallIn(f32 u) {
    return 1.0f - powf(1.0f - u, RR_WALL_EASE);
}

// The in-between mouth rings each get their own matrix (mouth ring . T(0, y) . S(scale)), made with the body's in
// EnRr_Draw, so they move smoothly between game frames like the edge does. Their vertices are this frame's true
// positions with that drop and scale taken out, so on a game frame they land exactly.
// idx 0 .. RR_LIP_BANDS-2: lip rings 1 .. RR_LIP_BANDS-1. Then wall rings 1 .. RR_WALL_BANDS-1.
static void EnRr_MouthRingXform(EnRr* this, s32 numVisualRings, s32 idx, f32* outY, f32* outScale) {
    f32 openR;
    f32 openY;
    f32 k;

    EnRr_MouthEdgeParams(this, &openR, &openY);
    k = openR / RR_MOUTH_EDGE_UNIT;
    if (idx < RR_LIP_BANDS - 1) {
        f32 t = (f32)(idx + 1) / RR_LIP_BANDS;

        *outY = (1.0f - t) * openY;
        *outScale = (1.0f - t) * k + t;
    } else {
        f32 u = (f32)(idx - (RR_LIP_BANDS - 1) + 1) / RR_WALL_BANDS;
        f32 in = EnRr_MouthWallIn(u);

        *outY = EnRr_MouthWallY(this, numVisualRings, u, openY);
        *outScale = (1.0f - in) * k + in * (EnRr_MouthThroatR(this) / RR_MOUTH_EDGE_UNIT);
    }
}

// Per frame: the action's opening range, eased so a change of action doesn't pop.
static void EnRr_UpdateMouthRatio(EnRr* this) {
    f32 lo = RR_MOUTH_RATIO_REST_MIN;
    f32 hi = RR_MOUTH_RATIO_REST_MAX;

    if (this->actionFunc == EnRr_Reach) {
        lo = RR_MOUTH_RATIO_STRIKE_MIN;
        hi = RR_MOUTH_RATIO_STRIKE_MAX;
    } else if (this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_GrabRuto) {
        if (this->grabState == RR_GRAB_FOLLOW) {
            lo = RR_MOUTH_RATIO_STRIKE_MIN; // still finishing the strike
            hi = RR_MOUTH_RATIO_STRIKE_MAX;
        } else {
            lo = RR_MOUTH_RATIO_GRAB_MIN;
            hi = RR_MOUTH_RATIO_GRAB_MAX;
        }
    } else if (this->actionFunc == EnRr_ThrowPlayer || this->actionFunc == EnRr_ThrowRuto ||
               this->actionFunc == EnRr_ThrowFollow) {
        lo = RR_MOUTH_RATIO_THROW_MIN;
        hi = RR_MOUTH_RATIO_THROW_MAX;
    } else if (this->actionFunc == EnRr_Death) {
        lo = RR_MOUTH_RATIO_DEATH_MIN;
        hi = RR_MOUTH_RATIO_DEATH_MAX;
    }
    Math_StepToF(&this->mouthRatioMin, lo, RR_MOUTH_RATIO_STEP);
    Math_StepToF(&this->mouthRatioMax, hi, RR_MOUTH_RATIO_STEP);
}

// Per frame: the original lips (outer ring, static) down to the star opening's edge, then (when open) a dark inner
// wall from the edge down into the throat. Same matrix as the rim, so the whole mouth still scales with holeSize.
// Requires: EnRr_SetupSkinMaterial (textures already loaded); only the combiner and scroll change here.
static Vtx* sRrMouthEdgeVtx = NULL; // this frame's opening edge (NULL when shut), for the inner wall
static Mtx* sRrMouthEdgeMtx = NULL; // the edge ring's matrix: mouth ring, dropped by edgeY, scaled to the opening
static Mtx* sRrMouthRingMtx[RR_MOUTH_XF_RINGS]; // the in-between lip and wall rings' matrices (EnRr_MouthRingXform)

// Loads two 49-vertex rings (each under its own matrix) 12 quads at a time and stitches them.
static Gfx* EnRr_StitchMouthRings(Gfx* gfx, Vtx* inner, Mtx* innerMtx, Vtx* outer, Mtx* outerMtx) {
    for (s32 chunk = 0; chunk < 4; chunk++) {
        s32 start = chunk * 12;

        gSPMatrix(gfx++, innerMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(gfx++, &inner[start], 13, 0);
        gSPMatrix(gfx++, outerMtx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(gfx++, &outer[start], 13, 13);
        for (s32 v = 0; v < 12; v++) {
            gSP2Triangles(gfx++, v, v + 13, v + 1, 0, v + 1, v + 13, v + 14, 0);
        }
    }
    return gfx;
}

void EnRr_DrawMouthRecess(EnRr* this, PlayState* play, Mtx* segMtx, s32 numVisualRings, u32 scrollFactor) {
    // Ring 0 is the opening's edge, rings 1 .. RR_LIP_BANDS-1 the lips between it and the outer lips (the static
    // ring 2 of sRrMouthBaseVtx, which the body's lip ring matches).
    Vtx* lips = Graph_Alloc(play->state.gfxCtx, RR_LIP_BANDS * RR_MOUTH_RING_VTX * sizeof(Vtx));
    Vtx* outer = &sRrMouthBaseVtx[2 * RR_MOUTH_RING_VTX];
    Mtx* mouthMtx = &segMtx[numVisualRings - 1];
    Mtx* ringMtx[RR_LIP_BANDS + 1];
    // This frame's true positions in mouth space, for the normals and the texture's V.
    f32 px[RR_LIP_BANDS + 1][RR_MOUTH_RING_VTX];
    f32 py[RR_LIP_BANDS + 1][RR_MOUTH_RING_VTX];
    f32 pz[RR_LIP_BANDS + 1][RR_MOUTH_RING_VTX];
    f32 ringY[RR_LIP_BANDS + 1];
    f32 ringS[RR_LIP_BANDS + 1];
    f32 accV[RR_MOUTH_RING_VTX];
    f32 rot = RR_MOUTH_STAR_ROT * ((f32)M_PI / 180.0f);
    f32 openR;
    f32 openY;
    f32 k;
    s32 j;
    s32 v;

    OPEN_DISPS(play->state.gfxCtx);

    EnRr_MouthEdgeParams(this, &openR, &openY);
    k = openR / RR_MOUTH_EDGE_UNIT;
    ringMtx[0] = (sRrMouthEdgeMtx != NULL) ? sRrMouthEdgeMtx : mouthMtx;
    ringY[0] = openY;
    ringS[0] = k;
    for (j = 1; j < RR_LIP_BANDS; j++) {
        EnRr_MouthRingXform(this, numVisualRings, j - 1, &ringY[j], &ringS[j]);
        ringMtx[j] = (sRrMouthRingMtx[j - 1] != NULL) ? sRrMouthRingMtx[j - 1] : mouthMtx;
    }
    ringMtx[RR_LIP_BANDS] = mouthMtx;
    ringY[RR_LIP_BANDS] = 0.0f;
    ringS[RR_LIP_BANDS] = 1.0f;

    // Positions. The edge is a true six-pointed star, points on the lobes: each side is a straight line from a point
    // (on a lobe, where the outer lips push out and up) to a valley (in a seam). phi is the angle from the nearest
    // point, 0..30 degrees, and starR is where this vertex's ray meets that line. The lip rings run from it to the
    // outer lips, rising RR_LIP_ROLL in the middle so the lip rolls over into the opening.
    for (v = 0; v < RR_MOUTH_RING_VTX; v++) {
        f32 angle = ((f32)v / RR_LIP_SIDES) * (2.0f * (f32)M_PI);
        f32 dirX = cosf(angle);
        f32 dirZ = sinf(angle);
        f32 half = (f32)M_PI / 6.0f;
        f32 seg = (angle - rot) / (2.0f * half);
        f32 phi = fabsf(seg - floorf(seg + 0.5f)) * (2.0f * half);
        f32 pointR = RR_MOUTH_EDGE_UNIT;
        f32 valleyR = pointR * RR_MOUTH_STAR_INNER;
        f32 starR = (pointR * valleyR * sinf(half)) /
                    CLAMP_MIN(pointR * sinf(phi) + valleyR * sinf(half - phi), 0.001f);
        f32 ex = dirX * starR * k;
        f32 ez = dirZ * starR * k;

        for (j = 0; j <= RR_LIP_BANDS; j++) {
            f32 t = (f32)j / RR_LIP_BANDS;

            px[j][v] = ex + ((f32)outer[v].n.ob[0] - ex) * t;
            pz[j][v] = ez + ((f32)outer[v].n.ob[2] - ez) * t;
            py[j][v] = openY + ((f32)outer[v].n.ob[1] - openY) * t + RR_LIP_ROLL * sinf((f32)M_PI * t);
        }
        px[RR_LIP_BANDS][v] = outer[v].n.ob[0];
        py[RR_LIP_BANDS][v] = outer[v].n.ob[1];
        pz[RR_LIP_BANDS][v] = outer[v].n.ob[2];
        accV[v] = outer[v].n.tc[1];
    }

    // Vertices, from the outer lips in so V is the real distance travelled (square texels: RR_MOUTH_UV_DENSITY).
    for (j = RR_LIP_BANDS - 1; j >= 0; j--) {
        for (v = 0; v < RR_MOUTH_RING_VTX; v++) {
            s32 prev = (v == 0) ? RR_LIP_SIDES - 1 : v - 1;
            s32 next = (v == RR_LIP_SIDES) ? 1 : v + 1;
            s32 jIn = (j > 0) ? j - 1 : 0;
            // Around the mouth and across the lip; the normal is their cross product, turned to face up.
            f32 ax = px[j][next] - px[j][prev];
            f32 ay = py[j][next] - py[j][prev];
            f32 az = pz[j][next] - pz[j][prev];
            f32 rx = px[j + 1][v] - px[jIn][v];
            f32 ry = py[j + 1][v] - py[jIn][v];
            f32 rz = pz[j + 1][v] - pz[jIn][v];
            f32 nx = ry * az - rz * ay;
            f32 ny = rz * ax - rx * az;
            f32 nz = rx * ay - ry * ax;
            f32 len = sqrtf(SQ(nx) + SQ(ny) + SQ(nz));
            Vtx* p = &lips[j * RR_MOUTH_RING_VTX + v];

            accV[v] += sqrtf(SQ(px[j + 1][v] - px[j][v]) + SQ(py[j + 1][v] - py[j][v]) + SQ(pz[j + 1][v] - pz[j][v])) *
                       RR_MOUTH_UV_DENSITY;
            if (len < 0.001f) {
                nx = 0.0f;
                ny = 1.0f;
                nz = 0.0f;
                len = 1.0f;
            } else if (ny < 0.0f) {
                len = -len;
            }
            *p = sRrMouthBaseVtx[RR_MOUTH_RING_VTX + v]; // U around the mouth as before
            p->n.ob[0] = (s16)CLAMP(px[j][v] / ringS[j], -32000.0f, 32000.0f);
            p->n.ob[1] = (s16)CLAMP((py[j][v] - ringY[j]) / ringS[j], -32000.0f, 32000.0f);
            p->n.ob[2] = (s16)CLAMP(pz[j][v] / ringS[j], -32000.0f, 32000.0f);
            p->n.tc[1] = (s16)CLAMP(accV[v], -32000.0f, 32000.0f);
            p->n.n[0] = (s8)((nx / len) * 127.0f);
            p->n.n[1] = (s8)((ny / len) * 127.0f);
            p->n.n[2] = (s8)((nz / len) * 127.0f);
            p->n.a = 255;
        }
    }

    // ==========================================
    // LIPS (OPA, lit): opening edge up to the outer lips, RR_LIP_BANDS bands. Same material as before.
    // ==========================================
    gDPSetCombineLERP(POLY_OPA_DISP++, TEXEL0, TEXEL1, ENV_ALPHA, TEXEL1, 0, 0, 0, 1, COMBINED, 0, SHADE, ENVIRONMENT, 0,
                      0, 0, COMBINED);
    gSPDisplayList(POLY_OPA_DISP++,
                   Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, 0, 0, 16, 16, 1, 0, (scrollFactor) & 0x7F, 16, 16, 0,
                                      0, 0, EnRr_ScrollStep(this, 1)));
    gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    for (j = 0; j < RR_LIP_BANDS; j++) {
        Vtx* nextRing = (j + 1 < RR_LIP_BANDS) ? &lips[(j + 1) * RR_MOUTH_RING_VTX] : outer;

        POLY_OPA_DISP =
            EnRr_StitchMouthRings(POLY_OPA_DISP, &lips[j * RR_MOUTH_RING_VTX], ringMtx[j], nextRing, ringMtx[j + 1]);
    }

    // The inner wall (edge -> gullet) is drawn with the gullet, stitched to its top ring (EnRr_DrawStomach).
    sRrMouthEdgeVtx = (openR > 2.0f) ? lips : NULL;

    gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);
    CLOSE_DISPS(play->state.gfxCtx);
}

// Per frame: the stomach radius tracks the player's collider. Uses the same rolling buffer + strips.
void EnRr_DrawStomach(EnRr* this, PlayState* play, Mtx* segMtx, s32 numVisualRings, u32 scrollFactor) {
    const float baseRadius = RR_BASE_RADIUS;
    Vtx* stomachVtx = Graph_Alloc(play->state.gfxCtx, numVisualRings * RR_RING_VTX * sizeof(Vtx));
    Player* player = GET_PLAYER(play);
    // Holding someone: the player's radius plus 5%, in local units. Otherwise a narrower throat/gullet.
    bool holding = this->actionFunc == EnRr_GrabPlayer || this->actionFunc == EnRr_ThrowPlayer ||
                   this->actionFunc == EnRr_GrabRuto || this->actionFunc == EnRr_ThrowRuto;
    float innerRadiusBase = holding ? (player->cylinder.dim.radius * 1.05f) / this->actor.scale.x
                                    : baseRadius * RR_MOUTH_THROAT_R * 1.6f;
    // The gullet stops RR_GULLET_JOIN_RINGS below the mouth, where the mouth's inner wall joins its top ring.
    // A 3-ring shoulder rounds it in from the tube to the join, with no vertical offsets so it can't fold.
    s32 joinRing = (numVisualRings - 1) - RR_GULLET_JOIN_RINGS;
    s32 finalRings = 3;
    s32 finalSegmentStart = joinRing - finalRings;
    float throatRadius;
    s32 seg;
    s32 v;
    s32 r;

    OPEN_DISPS(play->state.gfxCtx);

    // Failsafe: Ensure the stomach never clips through the exterior skin
    if (innerRadiusBase > baseRadius * 0.85f) {
        innerRadiusBase = baseRadius * 0.85f;
    }
    // The top ring is shared exactly with the bottom of the mouth's inner wall.
    throatRadius = EnRr_MouthThroatR(this);

    // ==========================================
    // INWARD ANNULI GENERATION
    // ==========================================
    for (seg = 0; seg <= joinRing; seg++) {
        s32 offset = seg * RR_RING_VTX;
        float progress = (float)seg / joinRing;
        float r_base;
        float yOffset = 0.0f;
        float waveFade = 1.0f;
        float morphIntensity;
        float r_min;
        float r_max;
        float rawWave;
        float sign;
        float wave;
        float radius;
        f32 shade;

        // 1. MACROSCOPIC SHAPE: Bottom Bowl, Middle Tube, or Top Shoulder
        if (seg >= finalSegmentStart) {
            // TOP SHOULDER: Quarter-circle curve up and inward
            float lipProgress = (float)(seg - finalSegmentStart) / (float)finalRings;
            float angle = lipProgress * (float)M_PI * 0.5f;

            r_base = throatRadius + (innerRadiusBase - throatRadius) * cosf(angle);
            // Fade the internal ribs out so the throat hole is perfectly round
            waveFade = 1.0f - lipProgress;
        } else if (seg < 2) {
            // BOTTOM BOWL: Smoothly round off the base of the stomach
            float bowlProgress = (float)seg / 2.0f;

            r_base = innerRadiusBase * sinf(bowlProgress * (float)M_PI * 0.5f);
            yOffset = (1.0f - bowlProgress) * 200.0f;
        } else {
            // MIDDLE TUBE: Full width
            r_base = innerRadiusBase;
        }

        morphIntensity = powf(progress, 4.0f);
        r_min = r_base * (1.0f - (0.5f * morphIntensity));
        r_max = r_base * (1.0f - (0.25f * morphIntensity));

        // 2. STANDARD WAVE: 6 folds matching the exterior; HOURGLASS PINCH creates the ) ( inner cavity
        rawWave = cosf(6.0f * progress * 2.0f * (float)M_PI);
        sign = (rawWave > 0.0f) ? 1.0f : -1.0f;
        wave = sign * powf(fabsf(rawWave), 1.5f);
        radius = 0.5f * (r_min + r_max) + 0.5f * (r_max - r_min) * (wave * waveFade);
        if (seg == joinRing) {
            radius = throatRadius; // exact, so the wall's bottom ring lands on it
        }

        // Darkish red at the top (where it meets the mouth's inner wall) fading to black at the bottom.
        shade = powf(progress, RR_GULLET_FADE_POW);

        for (v = 0; v <= RR_RING_SIDES; v++) {
            Vtx* vtx = &stomachVtx[offset + v];
            float angle = ((float)v / RR_RING_SIDES) * (2.0f * (float)M_PI);

            vtx->v.ob[0] = (s16)(cosf(angle) * radius);
            vtx->v.ob[1] = (s16)yOffset;
            vtx->v.ob[2] = (s16)(sinf(angle) * radius);
            vtx->v.flag = 0;
            vtx->v.tc[0] = (s16)(((float)v / RR_RING_SIDES) * 6144.0f + 512.0f);
            // INVERTED TEXTURE MAPPING: Keeps the reverse scroll working perfectly
            vtx->v.tc[1] = (s16)((1.0f - progress) * 2048.0f);
            vtx->v.cn[0] = (u8)(RR_GULLET_TOP_R * shade);
            vtx->v.cn[1] = (u8)(RR_GULLET_TOP_G * shade);
            vtx->v.cn[2] = (u8)(RR_GULLET_TOP_B * shade);
            vtx->v.cn[3] = 255;
        }
    }

    // ==========================================
    // TEXTURE & MATERIAL SETUP
    // ==========================================
    gSPClearGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_CULL_BACK);
    gSPSetGeometryMode(POLY_OPA_DISP++, G_SHADING_SMOOTH | G_CULL_FRONT);
    gSPTexture(POLY_OPA_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
    // Switch to a fast 1-Cycle pipeline
    gDPSetCycleType(POLY_OPA_DISP++, G_CYC_1CYCLE);
    gDPSetRenderMode(POLY_OPA_DISP++, G_RM_FOG_SHADE_A, G_RM_AA_ZB_OPA_SURF2);
    // Simply multiply the single texture by our Red Vertex Color (SHADE)
    gDPSetCombineLERP(POLY_OPA_DISP++, TEXEL0, 0, SHADE, 0, 0, 0, 0, 1, TEXEL0, 0, SHADE, 0, 0, 0, 0, 1);
    gDPLoadTextureBlock(POLY_OPA_DISP++, gLikeLikeBodyPattern2Tex, G_IM_FMT_RGBA, G_IM_SIZ_16b, 16, 16, 0,
                        G_TX_MIRROR | G_TX_WRAP, G_TX_NOMIRROR | G_TX_WRAP, 4, 4, G_TX_NOLOD, G_TX_NOLOD);
    // SLOW SCROLL: Divide the scrollFactor by 3 so it moves like a slow ooze
    gSPDisplayList(POLY_OPA_DISP++, Gfx_TexScrollEx(play->state.gfxCtx, 0, (scrollFactor / 3) & 0x7F, 16, 16, 0,
                                                    EnRr_ScrollStep(this, 3)));

    // ==========================================
    // DRAW LOOP (rolling buffer, G_CULL_FRONT shows the inside)
    // ==========================================
    for (r = 0; r <= joinRing; r++) {
        s32 curBlock = (r & 1) ? RR_SLOT_BLOCK_B : RR_SLOT_BLOCK_A;

        gSPMatrix(POLY_OPA_DISP++, &segMtx[r], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPVertex(POLY_OPA_DISP++, &stomachVtx[r * RR_RING_VTX], RR_RING_VTX, curBlock);
        if (r > 0) {
            gSPDisplayList(POLY_OPA_DISP++, RR_STRIP_FOR(curBlock));
        }
    }

    // ==========================================
    // INNER WALL: the opening's edge (mouth space) down to the gullet's top ring (join ring space), same material.
    // Its bottom ring reuses the gullet's top vertices (the in-between ones sit on the gullet's edges), so the two
    // are one surface. Drawn double-sided.
    // ==========================================
    if (sRrMouthEdgeVtx != NULL) {
        // Ring 0 is the opening's edge, 1 .. RR_WALL_BANDS-1 in between (EnRr_MouthRingXform), and the last the
        // gullet's top ring (the in-between vertices on the gullet's edges).
        Vtx* wall = Graph_Alloc(play->state.gfxCtx, (RR_WALL_BANDS + 1) * RR_MOUTH_RING_VTX * sizeof(Vtx));
        Vtx* join = &stomachVtx[joinRing * RR_RING_VTX];
        Mtx* wallMtx[RR_WALL_BANDS + 1];
        f32 ringV[RR_WALL_BANDS + 1];
        f32 openR;
        f32 openY;
        f32 k;
        s32 w;

        EnRr_MouthEdgeParams(this, &openR, &openY);
        k = openR / RR_MOUTH_EDGE_UNIT;
        wallMtx[0] = (sRrMouthEdgeMtx != NULL) ? sRrMouthEdgeMtx : &segMtx[numVisualRings - 1];
        wallMtx[RR_WALL_BANDS] = &segMtx[joinRing];
        for (w = 1; w < RR_WALL_BANDS; w++) {
            Mtx* m = sRrMouthRingMtx[(RR_LIP_BANDS - 1) + (w - 1)];

            wallMtx[w] = (m != NULL) ? m : &segMtx[numVisualRings - 1];
        }

        // V: the wall's length from each ring down to the join (about its average radius; the last stretch to the
        // join ring's rest depth), negative going up as before so the gullet's scroll carries on into it.
        ringV[RR_WALL_BANDS] = 0.0f;
        for (w = RR_WALL_BANDS - 1; w >= 0; w--) {
            f32 u0 = (f32)w / RR_WALL_BANDS;
            f32 u1 = (f32)(w + 1) / RR_WALL_BANDS;
            f32 r0 = openR * 0.7f + (throatRadius - openR * 0.7f) * EnRr_MouthWallIn(u0);
            f32 r1 = openR * 0.7f + (throatRadius - openR * 0.7f) * EnRr_MouthWallIn(u1);
            f32 y0 = EnRr_MouthWallY(this, numVisualRings, u0, openY);
            f32 y1 = (w + 1 == RR_WALL_BANDS)
                         ? -(f32)RR_GULLET_JOIN_RINGS * EnRr_BodyRestLength(this) / (numVisualRings - 1)
                         : EnRr_MouthWallY(this, numVisualRings, u1, openY);

            ringV[w] = ringV[w + 1] - sqrtf(SQ(r1 - r0) + SQ(y1 - y0)) * RR_MOUTH_UV_DENSITY;
        }

        for (v = 0; v < RR_MOUTH_RING_VTX; v++) {
            s32 kj = v / 2;
            s16 tcU = (s16)(((f32)v / RR_LIP_SIDES) * 6144.0f + 512.0f);
            const Vtx* e = &sRrMouthEdgeVtx[v];
            // The edge's true position in mouth space (its ring is built at RR_MOUTH_EDGE_UNIT, scaled by k).
            f32 ex = e->n.ob[0] * k;
            f32 ez = e->n.ob[2] * k;
            f32 ang = ((f32)v / RR_LIP_SIDES) * (2.0f * (f32)M_PI);
            Vtx* bot = &wall[RR_WALL_BANDS * RR_MOUTH_RING_VTX + v];

            for (w = 0; w < RR_WALL_BANDS; w++) {
                Vtx* p = &wall[w * RR_MOUTH_RING_VTX + v];
                f32 u = (f32)w / RR_WALL_BANDS;
                f32 c = u; // colour: the edge's red into the gullet's top red

                *p = *e;
                if (w > 0) {
                    f32 in = EnRr_MouthWallIn(u);
                    f32 ry;
                    f32 rs;

                    EnRr_MouthRingXform(this, numVisualRings, (RR_LIP_BANDS - 1) + (w - 1), &ry, &rs);
                    // From the star in to a round throat.
                    p->v.ob[0] = (s16)CLAMP((ex + (cosf(ang) * throatRadius - ex) * in) / rs, -32000.0f, 32000.0f);
                    p->v.ob[1] = 0;
                    p->v.ob[2] = (s16)CLAMP((ez + (sinf(ang) * throatRadius - ez) * in) / rs, -32000.0f, 32000.0f);
                }
                p->v.flag = 0;
                p->v.tc[0] = tcU;
                p->v.tc[1] = (s16)CLAMP(ringV[w], -32000.0f, 32000.0f);
                p->v.cn[0] = (u8)(RR_GULLET_EDGE_R + (RR_GULLET_TOP_R - RR_GULLET_EDGE_R) * c);
                p->v.cn[1] = (u8)(RR_GULLET_EDGE_G + (RR_GULLET_TOP_G - RR_GULLET_EDGE_G) * c);
                p->v.cn[2] = (u8)(RR_GULLET_EDGE_B + (RR_GULLET_TOP_B - RR_GULLET_EDGE_B) * c);
                p->v.cn[3] = 255;
            }
            *bot = join[kj];
            if (v & 1) {
                Vtx* nextJ = &join[kj + 1];

                bot->v.ob[0] = (s16)((join[kj].v.ob[0] + nextJ->v.ob[0]) / 2);
                bot->v.ob[1] = (s16)((join[kj].v.ob[1] + nextJ->v.ob[1]) / 2);
                bot->v.ob[2] = (s16)((join[kj].v.ob[2] + nextJ->v.ob[2]) / 2);
            }
            bot->v.tc[0] = tcU;
        }
        gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_BOTH);
        for (w = 0; w < RR_WALL_BANDS; w++) {
            POLY_OPA_DISP = EnRr_StitchMouthRings(POLY_OPA_DISP, &wall[w * RR_MOUTH_RING_VTX], wallMtx[w],
                                                  &wall[(w + 1) * RR_MOUTH_RING_VTX], wallMtx[w + 1]);
        }
        sRrMouthEdgeVtx = NULL;
    }

    // Restore standard exterior culling so it doesn't break other models
    gSPClearGeometryMode(POLY_OPA_DISP++, G_CULL_FRONT);
    gSPSetGeometryMode(POLY_OPA_DISP++, G_CULL_BACK);

    CLOSE_DISPS(play->state.gfxCtx);
}

static inline f32 EnRr_CatmullRom1D(f32 p0, f32 p1, f32 p2, f32 p3, f32 t) {
    f32 t2 = t * t;
    f32 t3 = t2 * t;
    return 0.5f * (
        (2.0f * p1) +
        (-p0 + p2) * t +
        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3
    );
}


// The body's pose: builds the rings from the segments (spline, ribs, bulges, jiggle) on top of the current matrix
// (the actor's), and updates the anchor points (effectPos, bodySphPos, mouthPartPos). With segMtx, also writes the
// ring and mouth matrices for drawing; without (NULL), it only refreshes the anchors (EnRr_PoseNow).
static void EnRr_PoseRings(EnRr* this, PlayState* play, Mtx* segMtx, s32 numVisualRings, f32* ringScale, f32* ringH) {
    int ringsPerGap = RR_RINGS_PER_GAP;
    Vec3f zeroVec = { 0.0f, 0.0f, 0.0f };

    float absRotX_ctrl[EN_RR_BODY_SEG_COUNT];
    float absRotY_ctrl[EN_RR_BODY_SEG_COUNT];
    float absRotZ_ctrl[EN_RR_BODY_SEG_COUNT];
    float scale_ctrl[EN_RR_BODY_SEG_COUNT];
    float absHeight_ctrl[EN_RR_BODY_SEG_COUNT];

    float baseScaleMod = (EN_RR_GET_MOVEMENT(this) == RR_MOVE_ROAMING) ? this->bodySegs[0].scaleMod : 0.0f;

    absRotX_ctrl[0] = 0.0f;
    absRotY_ctrl[0] = 0.0f;
    absRotZ_ctrl[0] = 0.0f;
    scale_ctrl[0] = this->bodySegs[0].scale + this->bodySegs[0].scaleOfs;
    absHeight_ctrl[0] = 0.0f;

    for (int i = 1; i <= this->bodySegCount; i++) {
        // Reaction offsets (rotOfs/scaleOfs/heightOfs) are layered on top here, draw-side only.
        absRotX_ctrl[i] = absRotX_ctrl[i - 1] + this->bodySegs[i].rot.x + this->bodySegs[i].rotOfs.x;
        absRotY_ctrl[i] = absRotY_ctrl[i - 1] + this->bodySegs[i].rot.y + this->bodySegs[i].rotOfs.y;
        absRotZ_ctrl[i] = absRotZ_ctrl[i - 1] + this->bodySegs[i].rot.z + this->bodySegs[i].rotOfs.z;
        scale_ctrl[i] = (this->bodySegs[i].scale + this->bodySegs[i].scaleOfs) * (1.0f + this->bodySegs[i].scaleMod);

        float baseSegHeight = EnRr_SegRestHeight(this, i);
        float localHeight = this->bodySegs[i].height + this->bodySegs[i].heightOfs + baseSegHeight * (1.0f + this->bodySegs[i].ySquishMod);
        absHeight_ctrl[i] = absHeight_ctrl[i - 1] + localHeight;
    }

    Matrix_Push();
    float finalBaseScale = scale_ctrl[0] * 0.85f; // Deep starting crease
    Matrix_Scale(finalBaseScale, 1.0f, finalBaseScale, MTXMODE_APPLY);
    if (segMtx != NULL) {
        MATRIX_TOMTX(&segMtx[0]);
    }
    Matrix_Pop();

    // Ring scale and height for the shading pass (ring 0 is the base).
    ringScale[0] = finalBaseScale;
    ringH[0] = 0.0f;

    // Jiggle springs step once per game frame; after a gap (culled, just spawned) they snap to the pose.
    u32 frames = play->gameplayFrames;
    bool jiggleStep = (frames != this->ringJiggleFrame);
    bool jiggleReset = jiggleStep && (frames != this->ringJiggleFrame + 1);
    this->ringJiggleFrame = frames;

    float prevRotX = 0.0f;
    float prevRotY = 0.0f;
    float prevRotZ = 0.0f;
    float prevHeight = 0.0f;

    for (int i = 1; i < numVisualRings; i++) {
        float preciseT = (float)i / ringsPerGap;
        int segIdx = (int)preciseT;

        if (segIdx >= this->bodySegCount) {
            segIdx = this->bodySegCount - 1;
        }

        float localT = preciseT - (float)segIdx;

        // ==========================================
        // CATMULL-ROM SPLINE
        // ==========================================
        // Grab the 4 surrounding control points needed to calculate momentum.
        // Clamping ensures we don't read out of bounds at the head or tail!
        int i0 = CLAMP_MIN(segIdx - 1, 0);
        int i1 = segIdx;
        int i2 = CLAMP_MAX(segIdx + 1, this->bodySegCount);
        int i3 = CLAMP_MAX(segIdx + 2, this->bodySegCount);

        // Catmull-Rom preserves the velocity through the joint, eliminating the clumping jitter!
        float targetAbsRotX = EnRr_CatmullRom1D(absRotX_ctrl[i0], absRotX_ctrl[i1], absRotX_ctrl[i2], absRotX_ctrl[i3], localT);
        float targetAbsRotY = EnRr_CatmullRom1D(absRotY_ctrl[i0], absRotY_ctrl[i1], absRotY_ctrl[i2], absRotY_ctrl[i3], localT);
        float targetAbsRotZ = EnRr_CatmullRom1D(absRotZ_ctrl[i0], absRotZ_ctrl[i1], absRotZ_ctrl[i2], absRotZ_ctrl[i3], localT);

        float targetAbsHeight = EnRr_CatmullRom1D(absHeight_ctrl[i0], absHeight_ctrl[i1], absHeight_ctrl[i2], absHeight_ctrl[i3], localT);
        float interpScale = EnRr_CatmullRom1D(scale_ctrl[i0], scale_ctrl[i1], scale_ctrl[i2], scale_ctrl[i3], localT);

        // Per-ring jiggle (see RR_JIGGLE_*).
        EnRrRingJiggle* jig = &this->ringJiggle[i];
        float jigT = (float)i / (numVisualRings - 1);
        float jigK = RR_JIGGLE_K_BASE + (RR_JIGGLE_K_TOP - RR_JIGGLE_K_BASE) * jigT;
        // bouncier small size, except while it's holding someone (it chews like the normal size)
        float jigB = (!EN_RR_IS_SMALL(this) || EN_RR_HOLDING(this)) ? 1.0f : RR_SMALL_BOUNCE;
        targetAbsRotX = EnRr_JiggleAxis(jig, RR_JIG_ROT_X, targetAbsRotX, jigK, RR_JIGGLE_ROT_AMT * jigB, jiggleReset, jiggleStep);
        targetAbsRotZ = EnRr_JiggleAxis(jig, RR_JIG_ROT_Z, targetAbsRotZ, jigK, RR_JIGGLE_ROT_AMT * jigB, jiggleReset, jiggleStep);
        targetAbsHeight = EnRr_JiggleAxis(jig, RR_JIG_HEIGHT, targetAbsHeight, jigK, RR_JIGGLE_HEIGHT_AMT * jigB, jiggleReset, jiggleStep);

        float deltaRotX = targetAbsRotX - prevRotX;
        float deltaRotY = targetAbsRotY - prevRotY;
        float deltaRotZ = targetAbsRotZ - prevRotZ;

        float deltaHeight = targetAbsHeight - prevHeight;

        prevRotX = targetAbsRotX;
        prevRotY = targetAbsRotY;
        prevRotZ = targetAbsRotZ;
        prevHeight = targetAbsHeight;

        // ==========================================
        // THE ANNULI EFFECT (Fade out valley at the mouth!)
        // ==========================================
        // Ribs follow the original 4 segments, however finely the body is subdivided.
        float refU = ((float)i / (numVisualRings - 1)) * RR_REF_SEGS;
        int refIdx = CLAMP_MAX((int)refU, RR_REF_SEGS - 1);
        float refLocal = refU - (float)refIdx;

        if (i == numVisualRings - 1) {
            refLocal = 1.0f;
        }

        float safeSine;
        float valleyDepth = 0.075f;

        if (refIdx == RR_REF_SEGS - 1) {
            // The top segment is 1.5x taller, so map refLocal (0.0 -> 1.0) to (0.0 -> 1.5)
            float mappedT = refLocal * 1.5f;

            if (mappedT <= 1.0f) {
                // The first 1000 units: Standard annuli bulge
                safeSine = fabsf(sinf(mappedT * (float)M_PI));
            } else {
                // The final 500 units: Flat taper to the mouth
                safeSine = 0.0f; 
                
                // Smoothly fade out the pinched valley depth over this final stretch
                float mouthTaperProgress = (mappedT - 1.0f) / 0.5f; 
                valleyDepth = 0.075f * (1.0f - mouthTaperProgress);
            }
        } else {
            // Lower segments: Standard annuli bulge
            safeSine = fabsf(sinf(refLocal * (float)M_PI));
        }

        float seamDip = powf(safeSine, 0.75f);
        float ribPinch = (1.0f - valleyDepth) + (valleyDepth * seamDip);
        float finalScale = interpScale * ribPinch * EnRr_BulgeFactor(this, (float)i / (numVisualRings - 1));
        finalScale = EnRr_JiggleAxis(jig, RR_JIG_SCALE, finalScale, jigK, RR_JIGGLE_SCALE_AMT * jigB, jiggleReset, jiggleStep);
        ringScale[i] = finalScale;
        ringH[i] = targetAbsHeight;

        // ==========================================
        // MATRIX APPLICATION
        // ==========================================
        Matrix_Translate(0.0f, deltaHeight, 0.0f, MTXMODE_APPLY);
        Matrix_RotateZYX((s16)deltaRotX, (s16)deltaRotY, (s16)deltaRotZ, MTXMODE_APPLY);

        Matrix_Push();
        Matrix_Scale(finalScale, finalScale, finalScale, MTXMODE_APPLY);
        if (segMtx != NULL) {
            MATRIX_TOMTX(&segMtx[i]);
        }
        if (segMtx != NULL && i == numVisualRings - 1) {
            // The mouth opening's edge: dropped and scaled from the mouth ring. A uniform scale keeps its lighting
            // right; its vertices sit at y = 0.
            f32 openR;
            f32 openY;
            f32 k;

            EnRr_MouthEdgeParams(this, &openR, &openY);
            k = openR / RR_MOUTH_EDGE_UNIT;
            // m = -1 is the edge; then the in-between lip and wall rings (EnRr_MouthRingXform).
            for (s32 m = -1; m < RR_MOUTH_XF_RINGS; m++) {
                f32 mY = openY;
                f32 mS = k;
                Mtx* mtx = Graph_Alloc(play->state.gfxCtx, sizeof(Mtx));

                if (m >= 0) {
                    EnRr_MouthRingXform(this, numVisualRings, m, &mY, &mS);
                }
                Matrix_Push();
                Matrix_Translate(0.0f, mY, 0.0f, MTXMODE_APPLY);
                Matrix_Scale(mS, mS, mS, MTXMODE_APPLY);
                MATRIX_TOMTX(mtx);
                Matrix_Pop();
                if (m < 0) {
                    sRrMouthEdgeMtx = mtx;
                } else {
                    sRrMouthRingMtx[m] = mtx;
                }
            }
        }
        Matrix_Pop();

        // Anchors at the original 4-segment boundaries (effectPos[0] is the base, set below).
        for (int k = 1; k < RR_REF_SEGS; k++) {
            if (i == (k * (numVisualRings - 1) + RR_REF_SEGS / 2) / RR_REF_SEGS) {
                Matrix_MultVec3f(&zeroVec, &this->effectPos[k]);
                Matrix_MultVec3f(&zeroVec, &this->bodySphPos[k - 1]);
            }
        }
        if (i == numVisualRings - 1) {
            Matrix_MultVec3f(&zeroVec, &this->effectPos[RR_REF_SEGS]);
            Matrix_MultVec3f(&zeroVec, &this->bodySphPos[3]);
            Matrix_MultVec3f(&zeroVec, &this->mouthPartPos);
        }
    }

}

// The pose as it will be drawn this frame, from Update: refreshes the anchor points (bodySphPos ...) after the body
// has moved, so whatever follows the mouth (the caught player) lines up with it. Same base matrix as Actor_Draw.
static void EnRr_PoseNow(EnRr* this, PlayState* play) {
    s32 numVisualRings = MIN((this->bodySegCount * RR_RINGS_PER_GAP) + 1, RR_MAX_VISUAL_RINGS);
    f32 ringScale[RR_MAX_VISUAL_RINGS];
    f32 ringH[RR_MAX_VISUAL_RINGS];

    Matrix_Push();
    Matrix_SetTranslateRotateYXZ(this->actor.world.pos.x,
                                 this->actor.world.pos.y + (this->actor.shape.yOffset * this->actor.scale.y),
                                 this->actor.world.pos.z, &this->actor.shape.rot);
    Matrix_Scale(this->actor.scale.x, this->actor.scale.y, this->actor.scale.z, MTXMODE_APPLY);
    EnRr_PoseRings(this, play, NULL, numVisualRings, ringScale, ringH);
    Matrix_Pop();
}

void EnRr_Draw(Actor* thisx, PlayState* play) {
    EnRr* this = (EnRr*)thisx;
    s32 i;
    u32 scrollControl_fixed = (u32)(this->scrollControl * 4.0f);

    // ==========================================
    // PIECEWISE SPLINE MATRIX GENERATOR
    // ==========================================
    int ringsPerGap = RR_RINGS_PER_GAP; // Keeps the dense vertices at the crease!
    int numVisualRings = (this->bodySegCount * ringsPerGap) + 1;

    if (numVisualRings > RR_MAX_VISUAL_RINGS) {
        numVisualRings = RR_MAX_VISUAL_RINGS;
    }
    if (sRrStaticNumRings != numVisualRings) {
        EnRr_BuildStaticGeometry(numVisualRings);
    }

    Mtx* segMtx = Graph_Alloc(play->state.gfxCtx, numVisualRings * sizeof(Mtx));
    // Ring scale and height for the shading pass (ring 0 is the base).
    f32 ringScale[RR_MAX_VISUAL_RINGS];
    f32 ringH[RR_MAX_VISUAL_RINGS];

    EnRr_PoseRings(this, play, segMtx, numVisualRings, ringScale, ringH);

    this->effectPos[0] = this->actor.world.pos;

    // ==========================================
    // DRAW CALLS
    // ==========================================
    // Order matters: the cap, body and mouth base share the skin material set up once here.
    EnRr_SetupSkinMaterial(this, play, scrollControl_fixed);
    EnRr_DrawBottomCap(this, play, segMtx);
    EnRr_DrawBody(this, play, segMtx, numVisualRings, EnRr_BuildBodyVtx(this, play, numVisualRings, ringScale, ringH));
    EnRr_DrawMouthRecess(this, play, segMtx, numVisualRings, scrollControl_fixed);

    // The stomach doubles as the throat seen through the opening, so it's drawn all the time.
    EnRr_DrawStomach(this, play, segMtx, numVisualRings, scrollControl_fixed);

    EnRr_DrawFx(this, play);

    // ==========================================
    // VANILLA PARTICLE EFFECTS
    // ==========================================
    // Note: nothing currently sets effectTimer, so this only runs once damage hooks it back up.
    if (this->effectTimer != 0) {
        Vec3f effectPos;
        s16 effectTimer = this->effectTimer - 1;

        this->actor.colorFilterTimer++;
        if ((effectTimer & 1) == 0) {
            s32 segIndex = CLAMP(4 - (effectTimer >> 2), 0, ARRAY_COUNT(this->effectPos) - 1);

            effectPos.x = this->effectPos[segIndex].x + Rand_CenteredFloat(10.0f);
            effectPos.y = this->effectPos[segIndex].y + Rand_CenteredFloat(10.0f);
            effectPos.z = this->effectPos[segIndex].z + Rand_CenteredFloat(10.0f);

            if (this->actor.colorFilterParams & 0x4000) {
                EffectSsEnFire_SpawnVec3f(play, &this->actor, &effectPos, 100, 0, 0, -1);
            } else {
                EffectSsEnIce_SpawnFlyingVec3f(play, &this->actor, &effectPos, 150, 150, 150, 250, 235, 245, 255, 3.0f);
            }
        }
    }
}

// Rupee-Like (z_en_rr_rupee.c), compiled as part of this file so adding it needed no CMake re-configure.
#define EN_RR_INCLUDE_RUPEE
#include "z_en_rr_rupee.c"
