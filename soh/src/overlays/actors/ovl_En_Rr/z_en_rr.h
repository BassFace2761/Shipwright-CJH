#ifndef Z_EN_RR_H
#define Z_EN_RR_H

#include <libultraship/libultra.h>
#include "global.h"

struct EnRr;

// Number of body control segments, including the base (index 0) and the mouth (last index).
// bodySegCount = EN_RR_BODY_SEG_COUNT - 1. Raising this raises the visual ring count
// ((count - 1) * RR_RINGS_PER_GAP + 1) and the static ring arrays in z_en_rr.c automatically.
#define EN_RR_BODY_SEG_COUNT 5

typedef void (*EnRrActionFunc)(struct EnRr*, PlayState*);

typedef enum {
    RR_BASE_STEAL, // 0
    RR_BASE_DRAIN  // 1
} EnRrBaseType;

typedef enum {
    RR_DRAIN_RUPEE, // 0
    RR_DRAIN_LIFE,  // 1
    RR_DRAIN_MAGIC  // 2
} EnRrDrainSubtype;

typedef enum {
    RR_SIZE_NORMAL, // 0
    RR_SIZE_SMALL,  // 1
    RR_SIZE_GIANT   // 2
} EnRrSize;

typedef enum {
    RR_ORIENT_FLOOR, // 0
    RR_ORIENT_CEIL   // 1
} EnRrOrientation;

typedef enum {
    RR_MOVE_ROAMING, // 0
    RR_MOVE_STAT     // 1
} EnRrMovement;


// ==========================================
// ANIMATION LAYER (Phase 3)
// ==========================================

// How segMovePhase advances each frame (see EnRr_SetPhaseMode).
typedef enum {
    RR_PHASE_CONSTANT, // phase += segPhaseVel (default, vanilla-style traveling wave up the body)
    RR_PHASE_REVERSE,  // phase -= segPhaseVel (wave travels the other way)
    RR_PHASE_SINE,     // phase swings back and forth around a center: center + sin(t) * amp; center drifts by vel
    RR_PHASE_HOLD      // phase frozen
} EnRrPhaseMode;

// Fields an EnRrAnimKey sets. Anything not flagged is left alone.
#define RR_ANIM_HEIGHT (1 << 0)       // height target per body segment
#define RR_ANIM_HEIGHT_STACK (1 << 1) // with RR_ANIM_HEIGHT: segment i gets height * i (like Reach) instead of height
#define RR_ANIM_ROT (1 << 2)          // per-segment bend (rotX, rotZ); takes rot over from the idle wobble
#define RR_ANIM_BODY_SCALE (1 << 3)   // body segments 1..N-1: bodyScale - i * bodyTaper
#define RR_ANIM_MOUTH_SCALE (1 << 4)  // mouth segment
#define RR_ANIM_PHASE_VEL (1 << 5)
#define RR_ANIM_PULSE (1 << 6)
#define RR_ANIM_WOBBLE (1 << 7)
#define RR_ANIM_SCALE_MOD_Y (1 << 8)
#define RR_ANIM_PHASE_MODE (1 << 9)
#define RR_ANIM_NO_RAMP (1 << 10)     // skip the segMoveRate ease-in (snappier start)
#define RR_ANIM_RELEASE_ROT (1 << 11) // when this key ends, hand rot back to the idle wobble

// One key of a segment animation. Targets are reached in about `frames` frames, then held for `hold` frames.
typedef struct EnRrAnimKey {
    s16 frames;
    s16 hold;
    u16 fields;      // RR_ANIM_* flags
    f32 height;      // local units per segment (BASE_SEG_HEIGHT is 1000)
    s16 rotX;        // bend per segment, forward/back
    s16 rotZ;        // bend per segment, sideways
    f32 bodyScale;
    f32 bodyTaper;   // subtracted per segment index (neutral pose uses 0.0375)
    f32 mouthScale;
    u16 phaseVel;
    f32 pulseSize;
    f32 wobbleSize;
    f32 scaleModY;
    u8 phaseMode;    // EnRrPhaseMode, with RR_ANIM_PHASE_MODE
    u16 sfx;         // played when the key starts (0 = none)
} EnRrAnimKey;

// Reactions are short additive motions layered on top of whatever the current action is doing.
typedef enum {
    RR_REACT_NONE,
    RR_REACT_JOLT,        // bend toward dirYaw, ease in over `attack` frames, decay over the rest
    RR_REACT_SHUDDER,     // fast, irregular side-to-side shake that decays (damage spasm, struggle)
    RR_REACT_BULGE,       // a swelling that travels along the body from `from` to `to` (0 = base, 1 = mouth)
    RR_REACT_SCALE_PULSE, // whole body swells (amp > 0) or compresses (amp < 0), then settles
    RR_REACT_SPRING       // follow-through: damped swing toward dirYaw (amp, period 2pi/freq), weighted to the top
} EnRrReactType;

#define RR_REACT_F_HOLD (1 << 0)       // stay at peak until EnRr_ReactRelease (stun freeze)
#define RR_REACT_F_RELEASED (1 << 1)   // internal
#define RR_REACT_F_MOUTH_ONLY (1 << 2) // JOLT/SHUDDER: only the top segment moves (mouth recoil)
#define RR_REACT_F_TWIST (1 << 3)      // JOLT: twist around the body's own axis (rot.y) instead of bending
#define RR_REACT_F_STRETCH (1 << 4)    // BULGE: the rings around it also spread apart (freq = extra length, as a share
                                       // of each segment's rest height), like a gulp travelling down
#define RR_REACT_F_UNDER_LIPS (1 << 6) // BULGE: fades out over the top rings so the lips stay tight (EnRr_BulgeFactor)
#define RR_REACT_F_FADE_LONG (1 << 5)  // BULGE: shrinks over everything after the attack instead of the last fifth

#define EN_RR_MAX_REACTIONS 10 // was 6; struggle presses overlap with the chew's jolts

typedef struct {
    u8 type;      // EnRrReactType
    u8 flags;     // RR_REACT_F_*
    s16 timer;    // frames elapsed
    s16 duration; // total frames
    s16 attack;   // frames to reach peak
    s16 dirYaw;   // JOLT: direction relative to the body (0 = forward, 0x4000 = its left)
    f32 amp;      // JOLT/SHUDDER: total bend in binangs; BULGE/SCALE_PULSE: scale fraction (0.3 = +30%)
    f32 from;     // BULGE: start position along the body (0..1)
    f32 to;       // BULGE: end position
    f32 width;    // BULGE: half-width along the body (0..1), ~0.12 is a fist-sized bulge
    f32 freq;     // SHUDDER: radians per frame
    f32 curPos;   // computed each frame
    f32 curAmp;   // computed each frame
} EnRrReaction;

typedef struct {
    /* 0x00 */ f32 height;
    /* 0x04 */ f32 heightTarget;
    /* 0x08 */ f32 scale;
    /* 0x0C */ f32 scaleTarget;
    /* 0x10 */ f32 scaleMod;
               f32 ySquishMod;
    /* 0x14 */ s16 rotTargetX;
    /* 0x16 */ s16 rotTargetY;
    /* 0x18 */ s16 rotTargetZ;
    /* 0x1A */ Vec3s rot;
    // Animation layer
    s16 rotBaseX;   // SegAnim bend target; the idle wobble is added on top while animOwnsRot
    s16 rotBaseZ;
    Vec3s rotOfs;   // additive reaction offsets, applied at draw time only
    f32 scaleOfs;
    f32 heightOfs;
} EnRrStruct;

// Slime particles (Phase 6): spit and dribble, drawn as billboards. See EnRr_UpdateFx.
#define EN_RR_FX_COUNT 144 // 3x (RR_FX_COUNT_MULT)

typedef struct EnRrFx {
    Vec3f pos;
    Vec3f vel;
    Vec3f accel;
    Vec3f ofs;   // DRIBBLE: where it clings on the lip, in mouth space (u, v, along the mouth normal)
    u8 type;     // EnRrFxType
    u8 stick;    // DRIBBLE: frames left clinging to the lip
    s16 timer;
    f32 scale;
    f32 stretch; // vertical stretch (drops hang and streak)
    u8 alpha;
    u32 epoch;   // frame interpolation
} EnRrFx;

// Per visual ring spring state for the jiggle (see EnRr_Draw). Must hold RR_MAX_VISUAL_RINGS (checked in z_en_rr.c).
#define EN_RR_JIGGLE_RINGS 40
typedef enum {
    RR_JIG_ROT_X,
    RR_JIG_ROT_Z,
    RR_JIG_HEIGHT,
    RR_JIG_SCALE,
    RR_JIG_AXES
} EnRrJiggleAxis;

typedef struct {
    f32 pos[RR_JIG_AXES];
    f32 vel[RR_JIG_AXES];
} EnRrRingJiggle;

// Rupee-Like (base DRAIN, subtype RUPEE). It shares the EnRr actor (spawn params, colliders, damage table) but has
// its own body, update and draw in z_en_rr_rupee.c; EnRr_Init hands it over at the end of init.
typedef struct EnRrRupeeLike {
    u8 state;            // EnRrRupeeState (z_en_rr_rupee.c)
    u8 recCycles;        // RECOVER: phase cycles left
    u8 suckCycles;       // phase cycles before it can suck again (the Like-Like's phaseCycleCount)
    u8 grabCycles;       // after a throw: phase cycles, once the recovery is over, before the grab plane is live
    bool postThrow;      // the grab plane is off: recovering from a throw, then grabCycles
    bool holding;        // the player is inside
    bool physInit;       // stalk tip and lure have a position
    bool posed;          // rimMtx is set
    u8 chewCount;        // chews this hold (the drain takes its cut every so many)
    s16 timer;           // per-state countdown
    s16 aimTimer;        // SUCK: frames to the next re-aim
    s16 chewTimer;       // HOLD: frames left in this chew (the Like-Like's actionTimer in RR_GRAB_CHEW)
    s16 ocTimer;         // frames until the body pushes the player again
    s16 stunTimer;
    s16 invincTimer;
    s16 lureSpin;
    u16 rupeesEaten;     // what it took (rupees, health units or magic units), given back on death
    f32 size;            // always 1 for now
    f32 leanX, leanXVel, leanXTarget; // radians, top tips forward (+) / back
    f32 leanZ, leanZVel, leanZTarget; // radians, top tips to its left (+x) / right
    f32 nod, nodVel, nodTarget;       // extra forward pitch on the top ring only
    f32 squash, squashVel, squashTarget; // body height scale
    f32 mouth, mouthVel, mouthTarget;    // opening scale
    f32 recFrom[3];      // RECOVER: lean, nod and mouth targets it eases back from
    f32 suckRamp;        // 0..1, pull strength ramp
    f32 throwOut;        // THROW: how far the snap has pushed him out (0..1)
    f32 deathScale;
    MtxF rimMtx;         // world: the drawn top ring's frame at the top of the rim (local units), from the last pose
    f32 rimScale;     // the drawn top ring's scale (welds the stalk to the rim)
    Vec3f mouthPos;      // world: middle of the opening (grab plane centre)
    Vec3f mouthUp;       // world: the opening's normal
    Vec3f stalkTip;      // world, lags its rest spot
    Vec3f stalkTipVel;
    Vec3f lurePos;       // world, pendulum on the stalk tip
    Vec3f lurePrev;
    Vec3s armPose[PLAYER_LIMB_BUF_COUNT]; // idle frame the held player's arms are copied from (tied down)
} EnRrRupeeLike;

typedef struct EnRr {
    Actor actor;
    EnRrActionFunc actionFunc;
    ColliderCylinder collider1; // unused here; kept for the enemy randomizer, which references it
    ColliderCylinder collider2;
    ColliderCylinder cylinder; // Used mainly for scene collision.
    ColliderJntSph bodySph;
    ColliderJntSphElement bodySphItems[3];
    ColliderTris mouthTris;              // flat plane over the mouth: takes hits (white flash) but never damages
    ColliderTrisElement mouthTrisItems[2];
    s16 frameCount;
    u8 maximumHealth;
    s8 pitchScale;
    f32 reachHeight;
    s16 reachAngle;
    bool reachUp;        // Returns true if the player is in a certain range above this actor.
    u8 reachState;
    bool vacuumCooldown;
    u8 grabState;        // Like reachState, moves through grabStates with unique functionality.
    bool storedPlayerIsFacing; // Determines player-to-Like Like facing direction at SetupGrab for use in ThrowPlayer.
    u8 throwStrength;    // Increases throw strength depending on length of grab.
    bool stealTrigger;   // Determines if steal/drain types can start draining.
    u8 damageRelease;  // True if damage while grabbing player. Forces throw and then damage function after.
    u8 eatenSword;
    u8 eatenShield;
    u8 eatenTunic;
    u8 eatenBoots;
    u8 eatenItem;
    u8 eatenBottle;
    s8 msgEaten;    
    u8 heldItem;         // Used to determine health boost at end of retreat.
    s16 phaseRupeeTimer;
    u8 stolenLife;
    u16 slimeCounter; 
    bool retreat;
    u8 phaseCycleCount;
    f32 scrollControl;   // Dynamically controls texture scroll speed based on segPhaseVel.
    f32 prevScrollControl; // scrollControl from the previous game frame; gives the scroll step for interpolation.
    f32 chewHeightPrev;    // last chew height target (EnRr_ChewShape), to measure chew motion
    f32 chewMotion;        // how far the chew moved the body this frame; drives the texture scroll while chewing
    s8 chewRockSign;       // which way the next chew leans (alternates)
    u8 soundEatCounter;  // Used for throwStrength and slimeCounter.
    s16 struggleCounter; // Actor-specific counter correlating to player->av2.actionvar2. Determines breakfree.
    u8 invincibilityTimer;
    u8 stunTimer;
    u8 regrabTimer;      // Strictly governs if player can be grabbed again, regardless of ocflags1.
    u8 ocPlayerTimer;    // When 0, resets OC_TYPE_PLAYER flag. 
    u8 fallTimer;        // Used by inverted Like Likes, increments when not touching a ceiling.
    u8 effectTimer;
    s16 segMovePhase;
    u16 segPhaseVel;
    u16 segPhaseVelTarget;
    f32 segWobblePhaseDiffX;
    f32 segWobbleXTarget;
    f32 segWobblePhaseDiffZ;
    f32 segWobbleZTarget;
    f32 pulseSize;
    f32 pulseSizeTarget;
    f32 wobbleSize;
    f32 wobbleSizeTarget;
    f32 segScaleModY;    // Handles body "springiness".
    f32 segScaleModYTarget;
    f32 segMoveRate;
    f32 swallowOffset;
    u8 massRef;
    s16 bodyRadiusRef;
    s16 heightRef;
    s16 mouthRadiusRef;
    f32 transitionRate;  // Rate in frames how quickly body motion changes between actions.
    f32 heightRate;
    f32 scaleRate1;
    f32 scaleRate2;      // Determines scale rate for mouth segment.
    u16 rotXRate;
    u16 rotZRate;
    u16 segPhaseVelRate;
    f32 segWobbleXRate;
    f32 segWobbleZRate;
    f32 pulseSizeRate;
    f32 wobbleSizeRate;
    Vec3f mouthPartPos;
    Vec3f bodySphPos[4];
    Vec3f effectPos[5];
    EnRrStruct bodySegs[EN_RR_BODY_SEG_COUNT];
    u8 bodySegCount;
    // Animation layer (Phase 3)
    s16 prevSegMovePhase;   // segMovePhase before this frame's advance (for wave crossing checks)
    u8 phaseMode;           // EnRrPhaseMode
    u8 phaseModeAfter;      // mode to return to when phaseModeTimer runs out
    s16 phaseModeTimer;     // 0 = no timeout
    f32 phaseWaveT;         // RR_PHASE_SINE: oscillator time (radians)
    f32 phaseWaveRate;      // RR_PHASE_SINE: radians per frame
    f32 phaseWaveAmp;       // RR_PHASE_SINE: swing in binangs
    s16 phaseWaveCenter;    // RR_PHASE_SINE: center of the swing
    f32 segScaleModYRate;   // 0 = default step (0.00125)
    bool animOwnsRot;       // SegAnim controls the bend; the wobble is added on top
    const EnRrAnimKey* animKeys;
    u8 animKeyCount;
    u8 animKeyIndex;
    s16 animKeyTimer;
    bool animPlaying;
    EnRrReaction reactions[EN_RR_MAX_REACTIONS];
    s32 debugTestLast;
    // Actions (Phase 4)
    s16 actionTimer;        // general per-action countdown
    s16 lastHitYaw;         // world yaw from the Like Like toward whatever hit it last
    s16 whipYaw;            // Death: body-relative direction the whip starts from
    s8 whipSign;            // Death: +1 / -1, which way the whip swings around
    u8 reachCooldown;       // frames before it may try another reach
    bool catchMode;         // Reach: catching a player falling from above
    // Grab (Phase 4c)
    f32 grabStartHeight;    // mouth height when the grab landed (reel -> swallow at half)
    u8 chewsLeft;
    bool stealMode;         // this grab ends in a steal (16 chews, wiggling must be continuous)
    bool hidePlayer;        // keep the player hidden while swallowed
    u8 grabSlideFrames;     // frames the caught player has been sliding in, still visible (EnRr_GrabHeadFirst)
    u8 grabHeldItem;        // item the player had in hand when grabbed (steal priority 2)
    u8 struggleIdle;        // frames since the last wiggle (steal mode reset)
    f32 stomachBulgeAmp;    // drawn bulge where the player is inside the body
    f32 stomachBulgeTarget;
    f32 stomachBulgePos;    // 0 = base, 1 = mouth
    f32 grabTSize;          // the held player's half-height as a share of the body (0..1); sizes the struggle presses
    bool pendingSteal;      // steal when the player is spat out
    // Notes 12/12
    f32 mouthRadius;        // grab/lunge range at the mouth (was the mouth sphere's radius)
    Vec3f mouthGrabPos;     // center of that range (was the mouth sphere's center)
    bool grabRuto;          // the grab/throw sequence is holding Ruto, not the player
    ActorFunc rutoDraw;     // Ruto's draw function, saved while she is hidden inside
    EnRrFx fx[EN_RR_FX_COUNT];
    Vec3f mouthPlaneCenter; // where the mouth plane sits this frame
    Vec3f mouthPlanePrev;   // and last frame (pads the grab test so a fast lunge can't skip past the player)
    bool knifeBroke;        // bit through the Giant's Knife; tell the player on release
    // Strike tween (EnRr_StrikeStep): drives each segment's bend and length directly during the lunge, staggered
    // base to mouth with an ease-in, instead of the usual step-to-target.
    bool strikeActive;
    s16 strikeTimer;
    s16 strikeFrames;       // each segment's travel time
    f32 strikeStagger;      // frames between one segment starting and the next
    f32 strikeOvershoot;    // extra bend on the mouth segment as it arrives, settled out after
    u8 strikeEase;          // RR_TWEEN_EASE_IN (strike), RR_TWEEN_SMOOTH (catch recoil) or RR_TWEEN_EASE_OUT
    f32 chewRamp;           // 1 once the first chew has started (gates the wave sync)
    f32 chewMouthStart;     // mouth scale when the settle ended (RR_GRAB_TO_CHEW blends from it)
    f32 chewHeightStart;    // body height (4-segment value) when the settle ended
    u8 rutoHitDamage;       // damage taken while holding Ruto (RR_RUTO_SPIT_DAMAGE spits her out)
    u8 stealGrabTimer;      // stealing Link from another enemy: frames until the grab (see PlayerCollisionCheck)
    f32 mouthRatioMin;      // opening ratio range for the current action (eased)
    f32 mouthRatioMax;
    s32 throwBend;          // total bend of the throw's snap (the follow-through scales it)
    u8 throwPhase;          // EnRr_ThrowFollow: 0 dip, 1 recoil, 2 settle
    f32 strikeRotFrom[EN_RR_BODY_SEG_COUNT];
    f32 strikeRotTo[EN_RR_BODY_SEG_COUNT];
    f32 strikeHFrom[EN_RR_BODY_SEG_COUNT];
    f32 strikeHTo[EN_RR_BODY_SEG_COUNT];
    ActorShadowFunc playerShadowDraw; // the player's shadow, saved while they are inside
    EnRrRingJiggle ringJiggle[EN_RR_JIGGLE_RINGS];
    s32 lungeLean;          // the lunge's base-weighted bend (for the rubberband after it)
    f32 lungeLength;        // and its extra spine length, local units
    s32 castHook;           // the cast's ? curl, settled into during the wait and partly kept through the prep
    s32 castLean;
    u32 ringJiggleFrame;    // gameplayFrames of the last jiggle step (steps once per game frame, resets after a gap)
    EnRrRupeeLike rl;       // Rupee-Like only (z_en_rr_rupee.c)
} EnRr;

void EnRrRupee_Init(EnRr* rr, PlayState* play); // no "this": C++ files (enemyrandomizer.cpp) include this header

#endif