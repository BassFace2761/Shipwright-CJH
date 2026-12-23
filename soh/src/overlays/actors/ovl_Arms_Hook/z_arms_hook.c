#include "z_arms_hook.h"
#include "objects/object_link_boy/object_link_boy.h"

#define FLAGS (ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_DRAW_CULLING_DISABLED)


void ArmsHook_Init(Actor* thisx, PlayState* play);
void ArmsHook_Destroy(Actor* thisx, PlayState* play);
void ArmsHook_Update(Actor* thisx, PlayState* play);
void ArmsHook_Draw(Actor* thisx, PlayState* play);

void ArmsHook_Wait(ArmsHook* this, PlayState* play);
void ArmsHook_Shoot(ArmsHook* this, PlayState* play);

const ActorInit Arms_Hook_InitVars = {
    ACTOR_ARMS_HOOK,
    ACTORCAT_ITEMACTION,
    FLAGS,
    OBJECT_LINK_BOY,
    sizeof(ArmsHook),
    (ActorFunc)ArmsHook_Init,
    (ActorFunc)ArmsHook_Destroy,
    (ActorFunc)ArmsHook_Update,
    (ActorFunc)ArmsHook_Draw,
    NULL,
};

static ColliderQuadInit sQuadInit = {
    {
        COLTYPE_NONE,
        AT_ON | AT_TYPE_PLAYER,
        AC_NONE,
        OC1_NONE,
        OC2_TYPE_PLAYER,
        COLSHAPE_QUAD,
    },
    {
        ELEMTYPE_UNK2,
        { 0x00000080, 0x00, 0x01 },
        { 0xFFCFFFFF, 0x00, 0x00 },
        TOUCH_ON | TOUCH_NEAREST | TOUCH_SFX_NORMAL,
        BUMP_NONE,
        OCELEM_NONE,
    },
    { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } } },
};

static Vec3f sUnusedVec1 = { 0.0f, 0.5f, 0.0f };
static Vec3f sUnusedVec2 = { 0.0f, 0.5f, 0.0f };

static Color_RGB8 sUnusedColors[] = {
    { 255, 255, 100 },
    { 255, 255, 50 },
};

static Vtx sCustom3DChainLinkVtx[24] = {
    // FRONT FACE (Normals pointing generally UP/OUT)
    { { { -7, 4, 0 }, 0, { 0, 0 }, { 0, 127, -50, 255 } } },
    { { { 7, 4, 0 }, 0, { 0, 0 }, { 0, 127, -50, 255 } } },
    { { { 15, 4, 8 }, 0, { 0, 0 }, { 89, 89, 0, 255 } } },
    { { { 15, 4, 92 }, 0, { 0, 0 }, { 89, 89, 0, 255 } } },
    { { { 7, 4, 100 }, 0, { 0, 0 }, { 0, 127, 50, 255 } } },
    { { { -7, 4, 100 }, 0, { 0, 0 }, { 0, 127, 50, 255 } } },
    { { { -15, 4, 92 }, 0, { 0, 0 }, { -89, 89, 0, 255 } } },
    { { { -15, 4, 8 }, 0, { 0, 0 }, { -89, 89, 0, 255 } } },
    // INNER HOLE FRONT (Normals pointing INWARD and UP)
    { { { -7, 4, 15 }, 0, { 0, 0 }, { 89, 89, 0, 255 } } },
    { { { 7, 4, 15 }, 0, { 0, 0 }, { -89, 89, 0, 255 } } },
    { { { 7, 4, 85 }, 0, { 0, 0 }, { -89, 89, 0, 255 } } },
    { { { -7, 4, 85 }, 0, { 0, 0 }, { 89, 89, 0, 255 } } },

    // BACK FACE (Normals pointing generally DOWN/OUT)
    { { { -7, -4, 0 }, 0, { 0, 0 }, { 0, -127, -50, 255 } } },
    { { { 7, -4, 0 }, 0, { 0, 0 }, { 0, -127, -50, 255 } } },
    { { { 15, -4, 8 }, 0, { 0, 0 }, { 89, -89, 0, 255 } } },
    { { { 15, -4, 92 }, 0, { 0, 0 }, { 89, -89, 0, 255 } } },
    { { { 7, -4, 100 }, 0, { 0, 0 }, { 0, -127, 50, 255 } } },
    { { { -7, -4, 100 }, 0, { 0, 0 }, { 0, -127, 50, 255 } } },
    { { { -15, -4, 92 }, 0, { 0, 0 }, { -89, -89, 0, 255 } } },
    { { { -15, -4, 8 }, 0, { 0, 0 }, { -89, -89, 0, 255 } } },
    // INNER HOLE BACK (Normals pointing INWARD and DOWN)
    { { { -7, -4, 15 }, 0, { 0, 0 }, { 89, -89, 0, 255 } } },
    { { { 7, -4, 15 }, 0, { 0, 0 }, { -89, -89, 0, 255 } } },
    { { { 7, -4, 85 }, 0, { 0, 0 }, { -89, -89, 0, 255 } } },
    { { { -7, -4, 85 }, 0, { 0, 0 }, { 89, -89, 0, 255 } } },
};

static Vec3f D_80865B70 = { 0.0f, 0.0f, 0.0f };
static Vec3f D_80865B7C = { 0.0f, 0.0f, 900.0f };
static Vec3f D_80865B88 = { 0.0f, 500.0f, -5000.0f };
static Vec3f D_80865B94 = { 0.0f, -500.0f, -5000.0f };
static Vec3f D_80865BA0 = { 0.0f, 500.0f, 1200.0f };
static Vec3f D_80865BAC = { 0.0f, -500.0f, 1200.0f };

void ArmsHook_SetupAction(ArmsHook* this, ArmsHookActionFunc actionFunc) {
    this->actionFunc = actionFunc;
}

void ArmsHook_Init(Actor* thisx, PlayState* play) {
    ArmsHook* this = (ArmsHook*)thisx;
    Player* player = GET_PLAYER(play);

    Collider_InitQuad(play, &this->collider);
    Collider_SetQuad(play, &this->collider, &this->actor, &sQuadInit);
    ArmsHook_SetupAction(this, ArmsHook_Wait);
    this->unk_1E8 = this->actor.world.pos;
}

void ArmsHook_Destroy(Actor* thisx, PlayState* play) {
    ArmsHook* this = (ArmsHook*)thisx;

    if (this->grabbed != NULL) {
        this->grabbed->flags &= ~ACTOR_FLAG_HOOKSHOT_ATTACHED;
    }
    Collider_DestroyQuad(play, &this->collider);
}

void ArmsHook_Wait(ArmsHook* this, PlayState* play) {
    if (this->actor.parent == NULL) {
        Player* player = GET_PLAYER(play);
        // get correct timer length for hookshot or longshot
        s32 length = ((player->heldItemAction == PLAYER_IA_HOOKSHOT) ? 13 : 20) *
                     CVarGetFloat(CVAR_CHEAT("HookshotReachMultiplier"), 1.0f);

        ArmsHook_SetupAction(this, ArmsHook_Shoot);
        this->speed = player->heldItemAction == PLAYER_IA_HOOKSHOT ? 20.0f : 26.0f;
        Actor_SetProjectileSpeed(&this->actor, this->speed);
        this->actor.parent = &GET_PLAYER(play)->actor;
        this->timer = length;
    }
}

void func_80865044(ArmsHook* this) {
    this->actor.child = this->actor.parent;
    this->actor.parent->parent = &this->actor;
}

s32 ArmsHook_AttachToPlayer(ArmsHook* this, Player* player) {
    player->actor.child = &this->actor;
    player->heldActor = &this->actor;
    if (this->actor.child != NULL) {
        player->actor.parent = NULL;
        this->actor.child = NULL;
        return true;
    }
    return false;
}

void ArmsHook_DetachHookFromActor(ArmsHook* this) {
    if (this->grabbed != NULL) {
        this->grabbed->flags &= ~ACTOR_FLAG_HOOKSHOT_ATTACHED;
        this->grabbed = NULL;
    }
}

s32 ArmsHook_CheckForCancel(ArmsHook* this) {
    Player* player = (Player*)this->actor.parent;

    if (Player_HoldsHookshot(player)) {
        if ((player->itemAction != player->heldItemAction) || (player->actor.flags & ACTOR_FLAG_TALK) ||
            ((player->stateFlags1 & (PLAYER_STATE1_DEAD | PLAYER_STATE1_DAMAGED)))) {
            this->timer = 0;
            ArmsHook_DetachHookFromActor(this);
            Math_Vec3f_Copy(&this->actor.world.pos, &player->unk_3C8);
            return 1;
        }
    }
    return 0;
}

void ArmsHook_AttachHookToActor(ArmsHook* this, Actor* actor) {
    actor->flags |= ACTOR_FLAG_HOOKSHOT_ATTACHED;
    this->grabbed = actor;
    Math_Vec3f_Diff(&actor->world.pos, &this->actor.world.pos, &this->grabbedDistDiff);
}

static void ArmsHook_SnapTipToHitActor(ArmsHook* this, Actor* hitActor) {
    Vec3f* vel = &this->actor.velocity;
    f32 speed = sqrtf(SQ(vel->x) + SQ(vel->y) + SQ(vel->z));
    Vec3f toTarget;
    f32 along;

    if ((hitActor == NULL) || (speed < 1.0f)) {
        return;
    }
    // Aim at the actor's focus point (what Z-targeting and the hookshot aim at). world.pos is often far from the
    // body: a Gold Skulltula's sits back on the wall, so snapping to it left the tip poking out the far side.
    Math_Vec3f_Diff(&hitActor->focus.pos, &this->actor.world.pos, &toTarget);
    along = (toTarget.x * vel->x + toTarget.y * vel->y + toTarget.z * vel->z) / speed;

    if (along < 0.0f) {
        // Target is behind the tip: back up, but never further than the quad's reach plus one frame of travel
        if (along < -(50.0f + this->speed)) {
            along = -(50.0f + this->speed);
        }
        this->actor.world.pos.x += vel->x * (along / speed);
        this->actor.world.pos.y += vel->y * (along / speed);
        this->actor.world.pos.z += vel->z * (along / speed);
    }
}


static void ArmsHook_HitWall(ArmsHook* this, PlayState* play, CollisionPoly* poly, s32 bgId, Vec3f* hitPos) {
    DynaPolyActor* dynaPolyActor;

    Math_Vec3f_Copy(&this->actor.world.pos, hitPos);
    this->timer = 0;
    if (SurfaceType_IsHookshotSurface(&play->colCtx, poly, bgId)) {
        if (bgId != BGCHECK_SCENE) {
            dynaPolyActor = DynaPoly_GetActor(&play->colCtx, bgId);
            if (dynaPolyActor != NULL) {
                ArmsHook_AttachHookToActor(this, &dynaPolyActor->actor);
            }
        }
        func_80865044(this);
        Audio_PlaySoundGeneral(NA_SE_IT_HOOKSHOT_STICK_OBJ, &this->actor.projectedPos, 4, &gSfxDefaultFreqAndVolScale,
                               &gSfxDefaultFreqAndVolScale, &gSfxDefaultReverb);
    } else {
        CollisionCheck_SpawnShieldParticlesMetal(play, &this->actor.world.pos);
        Audio_PlaySoundGeneral(NA_SE_IT_HOOKSHOT_REFLECT, &this->actor.projectedPos, 4, &gSfxDefaultFreqAndVolScale,
                               &gSfxDefaultFreqAndVolScale, &gSfxDefaultReverb);
    }
}

// The hook reached a wall last frame and no actor hit came in since, so it's the wall after all. The wall is
// re-tested because a moving platform's polygon may have changed since.
static void ArmsHook_ResolvePendingWall(ArmsHook* this, PlayState* play) {
    CollisionPoly* poly;
    s32 bgId;
    Vec3f hitPos;

    this->wallPending = false;
    if (BgCheck_EntityLineTest1(&play->colCtx, &this->wallTestFrom, &this->wallTestTo, &hitPos, &poly, true, true, true,
                                true, &bgId) &&
        !func_8002F9EC(play, &this->actor, poly, bgId, &hitPos)) {
        ArmsHook_HitWall(this, play, poly, bgId, &hitPos);
    } else {
        this->timer = 0;
    }
}

void ArmsHook_Shoot(ArmsHook* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Actor* touchedActor;
    Actor* grabbed;
    Vec3f bodyDistDiffVec;
    Vec3f newPos;
    f32 bodyDistDiff;
    f32 phi_f16;
    DynaPolyActor* dynaPolyActor;
    f32 sp94;
    f32 sp90;
    s32 pad;
    CollisionPoly* poly;
    s32 bgId;
    Vec3f sp78;
    Vec3f prevFrameDiff;
    Vec3f sp60;
    f32 sp5C;
    f32 sp58;
    f32 velocity;
    s32 pad1;

    if ((this->actor.parent == NULL) || (!Player_HoldsHookshot(player))) {
        ArmsHook_DetachHookFromActor(this);
        Actor_Kill(&this->actor);
        return;
    }

    func_8002F8F0(&player->actor, NA_SE_IT_HOOKSHOT_CHAIN - SFX_FLAG);
    ArmsHook_CheckForCancel(this);

    if ((this->timer != 0) && (this->collider.base.atFlags & AT_HIT) &&
        (this->collider.info.atHitInfo->elemType != ELEMTYPE_UNK4)) {
        touchedActor = this->collider.base.at;
        this->wallPending = false; // the actor wins over a wall reached on the same frame
        // The hit is only reported a frame after the hook moved, and the hook's quad reaches ~50 units behind the
        // tip, so the tip is often well past what it hit (very visible on Gold Skulltulas). Pull the tip back along
        // its flight line to the point closest to the actor it hit, before attaching so the grab offset is right.
        ArmsHook_SnapTipToHitActor(this, touchedActor);
        if ((touchedActor->update != NULL) &&
            (touchedActor->flags & (ACTOR_FLAG_HOOKSHOT_PULLS_ACTOR | ACTOR_FLAG_HOOKSHOT_PULLS_PLAYER))) {
            if (this->collider.info.atHitInfo->bumperFlags & BUMP_HOOKABLE) {
                ArmsHook_AttachHookToActor(this, touchedActor);
                if (CHECK_FLAG_ALL(touchedActor->flags, ACTOR_FLAG_HOOKSHOT_PULLS_PLAYER)) {
                    func_80865044(this);
                }
            }
        }
        this->timer = 0;
        Audio_PlaySoundGeneral(NA_SE_IT_ARROW_STICK_CRE, &this->actor.projectedPos, 4, &gSfxDefaultFreqAndVolScale,
                               &gSfxDefaultFreqAndVolScale, &gSfxDefaultReverb);
    } else if (this->wallPending) {
        ArmsHook_ResolvePendingWall(this, play);
    } else if (DECR(this->timer) == 0) {
        grabbed = this->grabbed;
        if (grabbed != NULL) {
            if ((grabbed->update == NULL) || !CHECK_FLAG_ALL(grabbed->flags, ACTOR_FLAG_HOOKSHOT_ATTACHED)) {
                grabbed = NULL;
                this->grabbed = NULL;
            } else if (this->actor.child != NULL) {
                sp94 = Actor_WorldDistXYZToActor(&this->actor, grabbed);
                sp90 = sqrtf(SQ(this->grabbedDistDiff.x) + SQ(this->grabbedDistDiff.y) + SQ(this->grabbedDistDiff.z));
                Math_Vec3f_Diff(&grabbed->world.pos, &this->grabbedDistDiff, &this->actor.world.pos);
                if (50.0f < (sp94 - sp90)) {
                    ArmsHook_DetachHookFromActor(this);
                    grabbed = NULL;
                }
            }
        }

        bodyDistDiff = Math_Vec3f_DistXYZAndStoreDiff(&player->unk_3C8, &this->actor.world.pos, &bodyDistDiffVec);
        if (bodyDistDiff < this->speed) {
            velocity = 0.0f;
            phi_f16 = 0.0f;
        } else {
            if (this->actor.child != NULL) {
                velocity = this->speed * 1.5f;
            } else if (grabbed != NULL) {
                velocity = this->speed * 2.5f;
            } else {
                velocity = this->speed * 3.0f;
            }
            phi_f16 = bodyDistDiff - velocity;
            if (bodyDistDiff <= velocity) {
                phi_f16 = 0.0f;
            }
            velocity = phi_f16 / bodyDistDiff;
        }

        newPos.x = bodyDistDiffVec.x * velocity;
        newPos.y = bodyDistDiffVec.y * velocity;
        newPos.z = bodyDistDiffVec.z * velocity;

        if (this->actor.child == NULL) {
            if ((grabbed != NULL) && (grabbed->id == ACTOR_BG_SPOT06_OBJECTS)) {
                Math_Vec3f_Diff(&grabbed->world.pos, &this->grabbedDistDiff, &this->actor.world.pos);
                phi_f16 = 1.0f;
            } else {
                Math_Vec3f_Sum(&player->unk_3C8, &newPos, &this->actor.world.pos);
                if (grabbed != NULL) {
                    Math_Vec3f_Sum(&this->actor.world.pos, &this->grabbedDistDiff, &grabbed->world.pos);
                }
            }
        } else {
            Math_Vec3f_Diff(&bodyDistDiffVec, &newPos, &player->actor.velocity);
            player->actor.world.rot.x =
                Math_Atan2S(sqrtf(SQ(bodyDistDiffVec.x) + SQ(bodyDistDiffVec.z)), -bodyDistDiffVec.y);
        }

        if (phi_f16 < 50.0f) {
            ArmsHook_DetachHookFromActor(this);
            if (phi_f16 == 0.0f) {
                ArmsHook_SetupAction(this, ArmsHook_Wait);
                if (ArmsHook_AttachToPlayer(this, player)) {
                    Math_Vec3f_Diff(&this->actor.world.pos, &player->actor.world.pos, &player->actor.velocity);
                    player->actor.velocity.y -= 20.0f;
                }
            }
        }
    } else {
        Actor_MoveXZGravity(&this->actor);
        Math_Vec3f_Diff(&this->actor.world.pos, &this->actor.prevPos, &prevFrameDiff);
        Math_Vec3f_Sum(&this->unk_1E8, &prevFrameDiff, &this->unk_1E8);
        this->actor.shape.rot.x = Math_Atan2S(this->actor.speedXZ, -this->actor.velocity.y);
        sp60.x = this->unk_1F4.x - (this->unk_1E8.x - this->unk_1F4.x);
        sp60.y = this->unk_1F4.y - (this->unk_1E8.y - this->unk_1F4.y);
        sp60.z = this->unk_1F4.z - (this->unk_1E8.z - this->unk_1F4.z);
        u16 buttonsToCheck = BTN_A | BTN_B | BTN_R | BTN_CUP | BTN_CLEFT | BTN_CRIGHT | BTN_CDOWN;
        if (CVarGetInteger(CVAR_ENHANCEMENT("DpadEquips"), 0) != 0) {
            buttonsToCheck |= BTN_DUP | BTN_DDOWN | BTN_DLEFT | BTN_DRIGHT;
        }
        if (BgCheck_EntityLineTest1(&play->colCtx, &sp60, &this->unk_1E8, &sp78, &poly, true, true, true, true,
                                    &bgId) &&
            !func_8002F9EC(play, &this->actor, poly, bgId, &sp78)) {
            // Don't latch onto the wall yet. Actor hits are only reported a frame late, so an actor sitting on this
            // wall (a Gold Skulltula) would lose to the wall and the hook would sail past it. Stop here and decide
            // next frame, once any actor hit has come in.
            Math_Vec3f_Copy(&this->actor.world.pos, &sp78);
            this->wallTestFrom = sp60;
            this->wallTestTo = this->unk_1E8;
            this->wallPending = true;
        } else if (CHECK_BTN_ANY(play->state.input[0].press.button, (buttonsToCheck))) {
            this->timer = 0;
        }
    }
}


// ---------------------------------------------------------------------------------------------------------------
// 3D chain: rope simulation + draw
//
// The chain is a short Verlet rope pinned at the hook tip and Link's hand. While the hook is flying out, pulling
// Link, or hauling something back it is held taut (perfectly straight). When it retracts empty-handed (a miss or a
// bounce) it goes slack: it gets a little extra length, sags under gravity and whips side to side as it reels in.
// ---------------------------------------------------------------------------------------------------------------

#define CHAIN_LINK_STEP 6.0f      // Distance between chain links
#define CHAIN_LINK_Y_OFFSET -1.5f // Centers the chain on the barrel
#define CHAIN_LINK_START -3.0f    // First link starts just inside the tip
#define CHAIN_LINK_SCALE 0.08f
#define CHAIN_LINK_SCALE_THIN 0.06f
#define CHAIN_MAX_LINKS 150

static void ArmsHook_ResetChain(ArmsHook* this, Vec3f* tip, Vec3f* hand) {
    s32 i;

    for (i = 0; i < ARMSHOOK_CHAIN_NODES; i++) {
        f32 t = (f32)i / (ARMSHOOK_CHAIN_NODES - 1);

        this->chainPos[i].x = tip->x + (hand->x - tip->x) * t;
        this->chainPos[i].y = tip->y + (hand->y - tip->y) * t;
        this->chainPos[i].z = tip->z + (hand->z - tip->z) * t;
        this->chainPrev[i] = this->chainPos[i];
    }
    this->chainSlack = 0.0f;
    this->chainActive = true;
}

static void ArmsHook_UpdateChain(ArmsHook* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f tip = this->actor.world.pos;
    Vec3f hand = player->unk_3C8;
    Vec3f diff;
    f32 dist;
    f32 restLen;
    f32 slackTarget;
    s32 i;
    s32 iter;

    if (this->actionFunc != ArmsHook_Shoot) {
        this->chainActive = false;
        return;
    }
    if (!this->chainActive) {
        ArmsHook_ResetChain(this, &tip, &hand);
    }

    if ((this->actor.child != NULL) || (this->grabbed != NULL)) {
        slackTarget = 0.0f; // Pulling Link, or hauling something in: taut
    } else if (this->timer > 0) {
        slackTarget = 0.05f; // Flying out: a hint of trailing wave
    } else {
        slackTarget = 1.0f; // Reeling in empty: slack
    }

    // The moment the chain goes slack, flick it sideways so it whips instead of just sagging
    if ((slackTarget >= 1.0f) && (this->chainSlack < 0.1f)) {
        Vec3f perp;
        f32 len;

        Math_Vec3f_Diff(&hand, &tip, &diff);
        perp.x = diff.z;
        perp.y = 0.0f;
        perp.z = -diff.x;
        len = sqrtf(SQ(perp.x) + SQ(perp.z));
        if (len > 0.01f) {
            for (i = 1; i < ARMSHOOK_CHAIN_NODES - 1; i++) {
                f32 wave = Math_SinF((f32)i / (ARMSHOOK_CHAIN_NODES - 1) * (2.0f * M_PI)) * 5.0f / len;

                this->chainPrev[i].x -= perp.x * wave;
                this->chainPrev[i].z -= perp.z * wave;
            }
        }
    }
    Math_StepToF(&this->chainSlack, slackTarget, (slackTarget > this->chainSlack) ? 0.25f : 0.34f);

    dist = Math_Vec3f_DistXYZ(&tip, &hand);
    restLen = (dist / (ARMSHOOK_CHAIN_NODES - 1)) * (1.0f + (0.45f * this->chainSlack));

    // Verlet integrate the free nodes
    for (i = 1; i < ARMSHOOK_CHAIN_NODES - 1; i++) {
        Vec3f* pos = &this->chainPos[i];
        Vec3f* prev = &this->chainPrev[i];
        Vec3f vel;

        vel.x = (pos->x - prev->x) * 0.9f;
        vel.y = (pos->y - prev->y) * 0.9f;
        vel.z = (pos->z - prev->z) * 0.9f;
        *prev = *pos;
        pos->x += vel.x;
        pos->y += vel.y - (1.6f * this->chainSlack);
        pos->z += vel.z;
    }

    // Pin the ends and relax the segment lengths
    this->chainPos[0] = tip;
    this->chainPos[ARMSHOOK_CHAIN_NODES - 1] = hand;
    for (iter = 0; iter < 6; iter++) {
        for (i = 0; i < ARMSHOOK_CHAIN_NODES - 1; i++) {
            Vec3f* a = &this->chainPos[i];
            Vec3f* b = &this->chainPos[i + 1];
            f32 segLen;
            f32 corr;
            f32 wA = (i == 0) ? 0.0f : 0.5f;
            f32 wB = (i + 1 == ARMSHOOK_CHAIN_NODES - 1) ? 0.0f : 0.5f;

            Math_Vec3f_Diff(b, a, &diff);
            segLen = sqrtf(SQ(diff.x) + SQ(diff.y) + SQ(diff.z));
            if ((segLen < 0.001f) || ((wA + wB) <= 0.0f)) {
                continue;
            }
            corr = (segLen - restLen) / (segLen * (wA + wB));
            a->x += diff.x * corr * wA;
            a->y += diff.y * corr * wA;
            a->z += diff.z * corr * wA;
            b->x -= diff.x * corr * wB;
            b->y -= diff.y * corr * wB;
            b->z -= diff.z * corr * wB;
        }
    }

    // Blend toward a straight line as the chain tightens so a taut chain is perfectly straight
    for (i = 1; i < ARMSHOOK_CHAIN_NODES - 1; i++) {
        f32 t = (f32)i / (ARMSHOOK_CHAIN_NODES - 1);
        f32 k = this->chainSlack;
        Vec3f straight;

        straight.x = tip.x + (hand.x - tip.x) * t;
        straight.y = tip.y + (hand.y - tip.y) * t;
        straight.z = tip.z + (hand.z - tip.z) * t;
        this->chainPos[i].x = straight.x + (this->chainPos[i].x - straight.x) * k;
        this->chainPos[i].y = straight.y + (this->chainPos[i].y - straight.y) * k;
        this->chainPos[i].z = straight.z + (this->chainPos[i].z - straight.z) * k;
        this->chainPrev[i].x = straight.x + (this->chainPrev[i].x - straight.x) * k;
        this->chainPrev[i].y = straight.y + (this->chainPrev[i].y - straight.y) * k;
        this->chainPrev[i].z = straight.z + (this->chainPrev[i].z - straight.z) * k;
    }
}

// Builds the single-link display list once per frame: one vertex load and the triangles. Each link then costs only a
// matrix and a branch to this list, instead of re-emitting ~30 commands per link.
static Gfx* ArmsHook_BuildChainLinkDL(PlayState* play) {
    Gfx* dl = Graph_Alloc(play->state.gfxCtx, 32 * sizeof(Gfx));
    Gfx* p = dl;

    gSPVertex(p++, sCustom3DChainLinkVtx, 24, 0);
    // Front Face
    gSP2Triangles(p++, 0, 1, 9, 0, 0, 9, 8, 0);
    gSP1Triangle(p++, 1, 2, 9, 0);
    gSP2Triangles(p++, 2, 3, 10, 0, 2, 10, 9, 0);
    gSP1Triangle(p++, 3, 4, 10, 0);
    gSP2Triangles(p++, 4, 5, 11, 0, 4, 11, 10, 0);
    gSP1Triangle(p++, 5, 6, 11, 0);
    gSP2Triangles(p++, 6, 7, 8, 0, 6, 8, 11, 0);
    gSP1Triangle(p++, 7, 0, 8, 0);
    // Back Face
    gSP2Triangles(p++, 12, 21, 13, 0, 12, 20, 21, 0);
    gSP1Triangle(p++, 13, 21, 14, 0);
    gSP2Triangles(p++, 14, 22, 15, 0, 14, 21, 22, 0);
    gSP1Triangle(p++, 15, 22, 16, 0);
    gSP2Triangles(p++, 16, 23, 17, 0, 16, 22, 23, 0);
    gSP1Triangle(p++, 17, 23, 18, 0);
    gSP2Triangles(p++, 18, 20, 19, 0, 18, 23, 20, 0);
    gSP1Triangle(p++, 19, 20, 12, 0);
    // Outer Walls
    gSP2Triangles(p++, 1, 0, 12, 0, 1, 12, 13, 0);
    gSP2Triangles(p++, 2, 1, 13, 0, 2, 13, 14, 0);
    gSP2Triangles(p++, 3, 2, 14, 0, 3, 14, 15, 0);
    gSP2Triangles(p++, 4, 3, 15, 0, 4, 15, 16, 0);
    gSP2Triangles(p++, 5, 4, 16, 0, 5, 16, 17, 0);
    gSP2Triangles(p++, 6, 5, 17, 0, 6, 17, 18, 0);
    gSP2Triangles(p++, 7, 6, 18, 0, 7, 18, 19, 0);
    gSP2Triangles(p++, 0, 7, 19, 0, 0, 19, 12, 0);
    // Inner Walls
    gSP2Triangles(p++, 8, 9, 21, 0, 8, 21, 20, 0);
    gSP2Triangles(p++, 9, 10, 22, 0, 9, 22, 21, 0);
    gSP2Triangles(p++, 10, 11, 23, 0, 10, 23, 22, 0);
    gSP2Triangles(p++, 11, 8, 20, 0, 11, 20, 23, 0);
    gSPEndDisplayList(p++);

    return dl;
}

static void ArmsHook_DrawChain(ArmsHook* this, PlayState* play) {
    Gfx* linkDL;
    f32 segLen[ARMSHOOK_CHAIN_NODES - 1];
    f32 arcLen = 0.0f;
    f32 segStart = 0.0f;
    f32 s;
    s32 seg = 0;
    s32 i;
    s32 numLinks;
    MtxF mf;

    // Re-pin the ends to this frame's tip and hand (the hand position is refreshed when Link is drawn)
    this->chainPos[0] = this->actor.world.pos;
    this->chainPos[ARMSHOOK_CHAIN_NODES - 1] = GET_PLAYER(play)->unk_3C8;

    for (i = 0; i < ARMSHOOK_CHAIN_NODES - 1; i++) {
        segLen[i] = Math_Vec3f_DistXYZ(&this->chainPos[i], &this->chainPos[i + 1]);
        arcLen += segLen[i];
    }
    numLinks = (s32)((arcLen - CHAIN_LINK_START) / CHAIN_LINK_STEP) + 1;
    if (numLinks > CHAIN_MAX_LINKS) {
        numLinks = CHAIN_MAX_LINKS;
    }

    OPEN_DISPS(play->state.gfxCtx);

    gSPSetGeometryMode(POLY_OPA_DISP++, G_LIGHTING | G_CULL_BACK);
    gDPSetPrimColor(POLY_OPA_DISP++, 0, 0, 170, 170, 180, 255);
    gDPSetCombineLERP(POLY_OPA_DISP++, PRIMITIVE, 0, SHADE, 0, PRIMITIVE, 0, SHADE, 0, PRIMITIVE, 0, SHADE, 0,
                      PRIMITIVE, 0, SHADE, 0);
    linkDL = ArmsHook_BuildChainLinkDL(play);

    mf.wx = mf.wy = mf.wz = 0.0f;
    mf.ww = 1.0f;

    for (i = 0; i < numLinks; i++) {
        Vec3f* a;
        Vec3f* b;
        Vec3f dir;
        Vec3f xAxis;
        Vec3f yAxis;
        Vec3f pos;
        f32 t;
        f32 len;

        s = CHAIN_LINK_START + (i * CHAIN_LINK_STEP);
        while ((seg < ARMSHOOK_CHAIN_NODES - 2) && (s > segStart + segLen[seg])) {
            segStart += segLen[seg];
            seg++;
        }
        a = &this->chainPos[seg];
        b = &this->chainPos[seg + 1];
        if (segLen[seg] < 0.001f) {
            continue;
        }
        t = (s - segStart) / segLen[seg];

        // Z points from the tip toward the hand along this segment
        Math_Vec3f_Diff(b, a, &dir);
        dir.x /= segLen[seg];
        dir.y /= segLen[seg];
        dir.z /= segLen[seg];
        // X is horizontal (same as the old RotateY/RotateX setup), Y = Z x X
        xAxis.x = dir.z;
        xAxis.y = 0.0f;
        xAxis.z = -dir.x;
        len = sqrtf(SQ(xAxis.x) + SQ(xAxis.z));
        if (len < 0.001f) {
            xAxis.x = 1.0f;
            xAxis.z = 0.0f;
        } else {
            xAxis.x /= len;
            xAxis.z /= len;
        }
        yAxis.x = dir.y * xAxis.z - dir.z * xAxis.y;
        yAxis.y = dir.z * xAxis.x - dir.x * xAxis.z;
        yAxis.z = dir.x * xAxis.y - dir.y * xAxis.x;

        pos.x = a->x + (b->x - a->x) * t + yAxis.x * CHAIN_LINK_Y_OFFSET;
        pos.y = a->y + (b->y - a->y) * t + yAxis.y * CHAIN_LINK_Y_OFFSET;
        pos.z = a->z + (b->z - a->z) * t + yAxis.z * CHAIN_LINK_Y_OFFSET;

        if ((i % 2) == 0) {
            // Flat link: local X -> X * 0.08, local Y -> Y * 0.06
            mf.xx = xAxis.x * CHAIN_LINK_SCALE;
            mf.yx = xAxis.y * CHAIN_LINK_SCALE;
            mf.zx = xAxis.z * CHAIN_LINK_SCALE;
            mf.xy = yAxis.x * CHAIN_LINK_SCALE_THIN;
            mf.yy = yAxis.y * CHAIN_LINK_SCALE_THIN;
            mf.zy = yAxis.z * CHAIN_LINK_SCALE_THIN;
        } else {
            // Interlocking link, rolled 90 degrees about Z: local X -> Y * 0.08, local Y -> -X * 0.06
            mf.xx = yAxis.x * CHAIN_LINK_SCALE;
            mf.yx = yAxis.y * CHAIN_LINK_SCALE;
            mf.zx = yAxis.z * CHAIN_LINK_SCALE;
            mf.xy = -xAxis.x * CHAIN_LINK_SCALE_THIN;
            mf.yy = -xAxis.y * CHAIN_LINK_SCALE_THIN;
            mf.zy = -xAxis.z * CHAIN_LINK_SCALE_THIN;
        }
        mf.xz = dir.x * CHAIN_LINK_SCALE;
        mf.yz = dir.y * CHAIN_LINK_SCALE;
        mf.zz = dir.z * CHAIN_LINK_SCALE;
        mf.xw = pos.x;
        mf.yw = pos.y;
        mf.zw = pos.z;

        Matrix_Put(&mf);
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, linkDL);
    }

    // --- CLEANUP PIPELINE STATE ---
    gSPClearGeometryMode(POLY_OPA_DISP++, G_LIGHTING);
    gDPSetCombineMode(POLY_OPA_DISP++, G_CC_MODULATEI_PRIM, G_CC_MODULATEI_PRIM);

    CLOSE_DISPS(play->state.gfxCtx);
}

void ArmsHook_Update(Actor* thisx, PlayState* play) {
    ArmsHook* this = (ArmsHook*)thisx;

    this->actionFunc(this, play);
    this->unk_1F4 = this->unk_1E8;
    ArmsHook_UpdateChain(this, play);
}

void ArmsHook_Draw(Actor* thisx, PlayState* play) {
    s32 pad;
    ArmsHook* this = (ArmsHook*)thisx;
    Player* player = GET_PLAYER(play);
    Vec3f sp78;
    Vec3f sp6C;
    Vec3f sp60;
    f32 sp5C;
    f32 sp58;

    if ((player->actor.draw != NULL) && (player->rightHandType == PLAYER_MODELTYPE_RH_HOOKSHOT)) {
        OPEN_DISPS(play->state.gfxCtx);

        if ((ArmsHook_Shoot != this->actionFunc) || (this->timer <= 0)) {
            Matrix_MultVec3f(&D_80865B70, &this->unk_1E8);
            Matrix_MultVec3f(&D_80865B88, &sp6C);
            Matrix_MultVec3f(&D_80865B94, &sp60);
            this->hookInfo.active = 0;
        } else {
            Matrix_MultVec3f(&D_80865B7C, &this->unk_1E8);
            Matrix_MultVec3f(&D_80865BA0, &sp6C);
            Matrix_MultVec3f(&D_80865BAC, &sp60);
        }

        func_80090480(play, &this->collider, &this->hookInfo, &sp6C, &sp60);
        Gfx_SetupDL_25Opa(play->state.gfxCtx);

        // --- DRAW THE HOOK TIP ---
        if (CVarGetInteger(CVAR_ENHANCEMENT("EquipmentAlwaysVisible"), 0) &&
            CVarGetInteger(CVAR_ENHANCEMENT("ScaleAdultEquipmentAsChild"), 0) && LINK_IS_CHILD) {
            Matrix_Scale(0.8, 0.8, 0.8, MTXMODE_APPLY);
        }
        gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(POLY_OPA_DISP++, gLinkAdultHookshotTipDL);

        // --- DRAW THE 3D CHAIN ---
        Math_Vec3f_Diff(&player->unk_3C8, &this->actor.world.pos, &sp78);
        sp58 = SQ(sp78.x) + SQ(sp78.z);
        f32 totalDist = sqrtf(SQ(sp78.y) + sp58); // Straight-line distance from tip to hand

        // Only draw the chain while actively shooting or retracting
        if ((this->actionFunc == ArmsHook_Shoot) && (totalDist > this->speed) && this->chainActive) {
            ArmsHook_DrawChain(this, play);
        }
        CLOSE_DISPS(play->state.gfxCtx);
    }
}

// void ArmsHook_Draw(Actor* thisx, PlayState* play) {
//     s32 pad;
//     ArmsHook* this = (ArmsHook*)thisx;
//     Player* player = GET_PLAYER(play);
//     Vec3f sp78;
//     Vec3f sp6C;
//     Vec3f sp60;
//     f32 sp5C;
//     f32 sp58;

//     if ((player->actor.draw != NULL) && (player->rightHandType == PLAYER_MODELTYPE_RH_HOOKSHOT)) {
//         OPEN_DISPS(play->state.gfxCtx);

//         if ((ArmsHook_Shoot != this->actionFunc) || (this->timer <= 0)) {
//             Matrix_MultVec3f(&D_80865B70, &this->unk_1E8);
//             Matrix_MultVec3f(&D_80865B88, &sp6C);
//             Matrix_MultVec3f(&D_80865B94, &sp60);
//             this->hookInfo.active = 0;
//         } else {
//             Matrix_MultVec3f(&D_80865B7C, &this->unk_1E8);
//             Matrix_MultVec3f(&D_80865BA0, &sp6C);
//             Matrix_MultVec3f(&D_80865BAC, &sp60);
//         }

//         func_80090480(play, &this->collider, &this->hookInfo, &sp6C, &sp60);
//         Gfx_SetupDL_25Opa(play->state.gfxCtx);
//         if (CVarGetInteger(CVAR_ENHANCEMENT("EquipmentAlwaysVisible"), 0) &&
//             CVarGetInteger(CVAR_ENHANCEMENT("ScaleAdultEquipmentAsChild"), 0) && LINK_IS_CHILD) {
//             Matrix_Scale(0.8, 0.8, 0.8, MTXMODE_APPLY);
//         }
//         gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
//         gSPDisplayList(POLY_OPA_DISP++, gLinkAdultHookshotTipDL);
//         Matrix_Translate(this->actor.world.pos.x, this->actor.world.pos.y, this->actor.world.pos.z, MTXMODE_NEW);
//         Math_Vec3f_Diff(&player->unk_3C8, &this->actor.world.pos, &sp78);
//         sp58 = SQ(sp78.x) + SQ(sp78.z);
//         sp5C = sqrtf(sp58);
//         Matrix_RotateY(Math_FAtan2F(sp78.x, sp78.z), MTXMODE_APPLY);
//         Matrix_RotateX(Math_FAtan2F(-sp78.y, sp5C), MTXMODE_APPLY);
//         if (CVarGetInteger(CVAR_ENHANCEMENT("EquipmentAlwaysVisible"), 0) &&
//             CVarGetInteger(CVAR_ENHANCEMENT("ScaleAdultEquipmentAsChild"), 0) && LINK_IS_CHILD) {
//             Matrix_Scale(0.012f, 0.012f, sqrtf(SQ(sp78.y) + sp58) * 0.01f, MTXMODE_APPLY);
//         } else {
//             Matrix_Scale(0.015f, 0.015f, sqrtf(SQ(sp78.y) + sp58) * 0.01f, MTXMODE_APPLY);
//         }
//         gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
//         gSPDisplayList(POLY_OPA_DISP++, gLinkAdultHookshotChainDL);

//         CLOSE_DISPS(play->state.gfxCtx);
//     }
// }
