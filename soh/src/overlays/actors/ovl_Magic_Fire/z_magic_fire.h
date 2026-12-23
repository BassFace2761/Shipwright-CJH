#ifndef Z_MAGIC_FIRE_H
#define Z_MAGIC_FIRE_H

#include <libultraship/libultra.h>
#include "global.h"

struct MagicFire;

// Faster Din's Fire: spawned as FAST when the cast starts (shows the charging spark at Link's hands), and switched to
// FAST_RELEASE by Player when the slam lands.
#define MAGIC_FIRE_PARAM_FAST 1
#define MAGIC_FIRE_PARAM_FAST_RELEASE 2

typedef struct MagicFire {
    /* 0x0000 */ Actor actor;
    /* 0x014C */ ColliderCylinder collider;
    /* 0x0198 */ f32 alphaMultiplier;
    /* 0x019C */ f32 screenTintIntensity;
    /* 0x01A0 */ f32 scalingSpeed;
    /* 0x01A4 */ s16 action;
    /* 0x01A6 */ s16 screenTintBehaviour;
    /* 0x01A8 */ s16 actionTimer;
    /* 0x01AA */ s16 screenTintBehaviourTimer;
                 // Faster Din's Fire charging spark (same look and behavior as the Farore's Wind point)
                 LightNode* sparkLightNode;
                 LightInfo sparkLightInfo;
                 Vec3f sparkPos;
                 s16 sparkTimer;     // frames spent charging
                 s16 sparkFadeTimer; // frames since release (spark bursts and fades)
} MagicFire; // size = 0x01AC

#endif
