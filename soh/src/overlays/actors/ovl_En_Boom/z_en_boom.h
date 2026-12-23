#ifndef Z_EN_BOOM_H
#define Z_EN_BOOM_H

#include <libultraship/libultra.h>
#include "global.h"

struct EnBoom;

typedef void (*EnBoomActionFunc)(struct EnBoom*, PlayState*);

typedef struct EnBoom {
    /* 0x0000 */ Actor actor;
    /* 0x014C */ ColliderQuad collider;
    /* 0x01CC */ Actor* moveTo; // actor boomerang moves toward
    /* 0x01D0 */ Actor* grabbed; // actor grabbed by the boomerang
    /* 0x01D4 */ u8 returnTimer; // returns to Link when 0
    /* 0x01D5 */ u8 activeTimer; // increments once every update
    /* 0x01D8 */ s32 effectIndex1;
                 s32 effectIndex2;
    /* 0x01DC */ WeaponInfo boomerangInfo;
    /* 0x01F8 */ EnBoomActionFunc actionFunc;
                 f32 speed;
                 Actor* targetActors[5];
                 u8 targetCount;
                 u8 currentTargetIndex;
                 Actor* grabbedActors[5];
                 u8 grabCount;
                 // Wind Waker (d_a_boomerang) flight state
                 u8 launched;     // first flight frame has set the launch heading
                 u8 justHit;      // hit a target last frame: swerve off the next one (mJustHit)
                 u8 freeFlyOut;   // thrown with no targets: fly out to freeFlyPos, then come back (mFreeFlyOut)
                 u8 thirdPerson;  // thrown at a Z-target: home in hard instead of curving (mThirdPerson)
                 u8 firstLeg;     // still on the way to the first target: steer like vanilla OoT
                 Vec3f freeFlyPos; // end of the throw line for a free throw (mTargetPos)
} EnBoom; // size = 0x01FC

#endif
