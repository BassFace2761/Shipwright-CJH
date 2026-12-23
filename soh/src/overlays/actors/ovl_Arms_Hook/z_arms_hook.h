#ifndef Z_ARMS_HOOK_H
#define Z_ARMS_HOOK_H

#include <libultraship/libultra.h>
#include "global.h"

struct ArmsHook;

#define ARMSHOOK_CHAIN_NODES 13

typedef void (*ArmsHookActionFunc)(struct ArmsHook*, PlayState*);

typedef struct ArmsHook {
    /* 0x0000 */ Actor actor;
    /* 0x014C */ ColliderQuad collider;
    /* 0x01CC */ WeaponInfo hookInfo;
    /* 0x01E8 */ Vec3f unk_1E8;
    /* 0x01F4 */ Vec3f unk_1F4;
    /* 0x0200 */ Actor* grabbed;
    /* 0x0204 */ Vec3f grabbedDistDiff;
    /* 0x0210 */ s16 timer;
    /* 0x0214 */ ArmsHookActionFunc actionFunc;
                 f32 speed;
                 // 3D chain rope simulation (tip = node 0, hand = last node)
                 Vec3f chainPos[ARMSHOOK_CHAIN_NODES];
                 Vec3f chainPrev[ARMSHOOK_CHAIN_NODES];
                 f32 chainSlack; // 0 = taut/straight, 1 = fully slack
                 u8 chainActive;
                 // Wall reached; latching is decided next frame so a same-frame actor hit (Gold Skulltula) wins
                 u8 wallPending;
                 Vec3f wallTestFrom;
                 Vec3f wallTestTo;
} ArmsHook; // size = 0x0218

#endif
