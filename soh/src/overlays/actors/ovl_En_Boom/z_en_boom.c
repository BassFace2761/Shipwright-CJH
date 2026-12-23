/*
 * File: z_en_boom.c
 * Overlay: ovl_En_Boom
 * Description: Thrown Boomerang. Actor spawns when thrown and is killed when caught.
 */

#include "z_en_boom.h"
#include "objects/gameplay_keep/gameplay_keep.h"

extern void Player_DrawBoomerangTargetArrow(PlayState* play, Actor* actor);

#define FLAGS (ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_DRAW_CULLING_DISABLED)

void EnBoom_Init(Actor* thisx, PlayState* play);
void EnBoom_Destroy(Actor* thisx, PlayState* play);
void EnBoom_Update(Actor* thisx, PlayState* play);
void EnBoom_Draw(Actor* thisx, PlayState* play);

void EnBoom_Fly(EnBoom* this, PlayState* play);

const ActorInit En_Boom_InitVars = {
    ACTOR_EN_BOOM,
    ACTORCAT_MISC,
    FLAGS,
    OBJECT_GAMEPLAY_KEEP,
    sizeof(EnBoom),
    (ActorFunc)EnBoom_Init,
    (ActorFunc)EnBoom_Destroy,
    (ActorFunc)EnBoom_Update,
    (ActorFunc)EnBoom_Draw,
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
        { 0x00000010, 0x00, 0x01 },
        { 0xFFCFFFFF, 0x00, 0x00 },
        TOUCH_ON | TOUCH_NEAREST | TOUCH_SFX_NORMAL,
        BUMP_NONE,
        OCELEM_NONE,
    },
    { { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } } },
};

static InitChainEntry sInitChain[] = {
    ICHAIN_S8(targetMode, 5, ICHAIN_CONTINUE),
    ICHAIN_VEC3S(shape.rot, 0, ICHAIN_STOP),
};

void EnBoom_SetupAction(EnBoom* this, EnBoomActionFunc actionFunc) {
    this->actionFunc = actionFunc;
}

void EnBoom_Init(Actor* thisx, PlayState* play) {
    EnBoom* this = (EnBoom*)thisx;
    EffectBlureInit1 blure;

    this->actor.room = -1;
    this->speed = 20.0f;

    Actor_ProcessInitChain(&this->actor, sInitChain);

    blure.p1StartColor[0] = 255;
    blure.p1StartColor[1] = 255;
    blure.p1StartColor[2] = 100;
    blure.p1StartColor[3] = 255;

    blure.p2StartColor[0] = 255;
    blure.p2StartColor[1] = 255;
    blure.p2StartColor[2] = 100;
    blure.p2StartColor[3] = 64;

    blure.p1EndColor[0] = 255;
    blure.p1EndColor[1] = 255;
    blure.p1EndColor[2] = 100;
    blure.p1EndColor[3] = 0;

    blure.p2EndColor[0] = 255;
    blure.p2EndColor[1] = 255;
    blure.p2EndColor[2] = 100;
    blure.p2EndColor[3] = 0;

    blure.elemDuration = 8;
    blure.unkFlag = 0;
    blure.calcMode = 0;
    blure.trailType = TRAIL_TYPE_BOOMERANG;

    Effect_Add(play, &this->effectIndex1, EFFECT_BLURE1, 0, 0, &blure);
    Effect_Add(play, &this->effectIndex2, EFFECT_BLURE1, 0, 0, &blure);

    this->targetCount = 0; // Will be overwritten by the player in a millisecond
    this->currentTargetIndex = 0;
    this->grabCount = 0;
    this->launched = false; // EnBoom_Fly sets the launch heading on its first frame
    this->justHit = false;
    this->freeFlyOut = false;
    this->thirdPerson = false; // set by the player after spawning, for Z-target throws

    Player* player = GET_PLAYER(play);
    s16 pYaw = player->actor.shape.rot.y;
    Vec3f* pPos = &player->actor.world.pos;

    Collider_InitQuad(play, &this->collider);
    Collider_SetQuad(play, &this->collider, &this->actor, &sQuadInit);

    EnBoom_SetupAction(this, EnBoom_Fly);
}

void EnBoom_Destroy(Actor* thisx, PlayState* play) {
    EnBoom* this = (EnBoom*)thisx;

    Effect_Delete(play, this->effectIndex1);
    Effect_Delete(play, this->effectIndex2);
    Collider_DestroyQuad(play, &this->collider);
}

void EnBoom_Caught(EnBoom* this, PlayState* play) {
    if (this->returnTimer == 0) {
        Actor_Kill(&this->actor);
    } else {
        this->returnTimer--;
    }
}

/*
 * Flight and target tracking, ported from Wind Waker's boomerang (zeldaret/tww, d_a_boomerang.cpp,
 * daBoomerang_c::procWait / procMove / setAimPos). What carries over:
 *  - Locked targets are visited in lock order. A target that dies or despawns is skipped. Hitting a locked
 *    target that isn't the current one just crosses it off.
 *  - The first leg of a throw with targets keeps the vanilla OoT arc (EnBoom_SteerVanilla): it leaves on the
 *    player's spawn heading (Z-target throws go out 14000 to the left) and eases in on the target. Several spots in
 *    the game expect that arc. A throw with no targets goes straight out to the end of the throw line (getFlyMax).
 *  - Yaw turns are rate limited: BOOM_MIN_TURN a frame when far away, rising sharply inside about 9 frames of travel.
 *    A Z-target throw (third person) homes in at up to 0x4000 a frame instead. Pitch points straight at the
 *    destination every frame.
 *  - On a hit it passes straight through the target, then swerves off the line to the next destination
 *    (the next target, or Link) and curves in, which is what gives Wind Waker's figure-eight paths.
 *  - It comes back after the last target, at the end of a free throw, or on a wall, shield or quick recall.
 * TWW's 60-unit speed and 2500-unit fly range become this boomerang's speed and the aim scanner's 800-unit range.
 * The turn rate is written in terms of distance / speed, so the curves keep the same shape at the new scale.
 */

#define BOOM_FLY_MAX 800.0f    // TWW getFlyMax(); matches the 800-unit aim line in Player_UpdateBoomerangTargets

// Arc tuning. TWW uses 0x3000 for both angles and a 0x400 minimum turn, which bulges about 120 units off the
// straight line at this scale. These values keep the same shape at roughly a quarter of the width.
#define BOOM_FREE_LAUNCH_ANGLE 0      // free throw: how far off the aim line it launches (TWW 0x3000, OoT 0)
#define BOOM_SWERVE_ANGLE 0x1800      // after a hit: how far off the line to the next target it swerves (TWW 0x3000)
#define BOOM_MIN_TURN 0x600           // turn limit when far from the destination (TWW 0x400)

// Where the boomerang aims on an actor. Matches the aim scanner and the target arrows.
static void EnBoom_GetActorAimPos(Actor* actor, Vec3f* pos) {
    if (actor->id == ACTOR_EN_ITEM00 || actor->id == ACTOR_EN_KUSA || actor->id == ACTOR_OBJ_TSUBO) {
        *pos = actor->world.pos;
        pos->y += 5.0f;
    } else {
        *pos = actor->focus.pos;
    }
}

static s32 EnBoom_IsGrabbed(EnBoom* this, Actor* actor) {
    for (s32 i = 0; i < this->grabCount; i++) {
        if (this->grabbedActors[i] == actor) {
            return true;
        }
    }
    return false;
}

// setAimPos: the current target, skipping any that are gone.
static Actor* EnBoom_GetCurrentTarget(EnBoom* this) {
    while (this->currentTargetIndex < this->targetCount) {
        Actor* target = this->targetActors[this->currentTargetIndex];

        if ((target != NULL) && (target->update != NULL)) {
            return target;
        }
        this->currentTargetIndex++;
    }
    return NULL;
}

// The yaw turn limit from procMove.
static s32 EnBoom_GetMaxTurn(EnBoom* this, f32 dist) {
    f32 a;

    if (this->thirdPerson) {
        return 0x4000;
    }

    a = 20.0f - (dist * 2.0f / this->speed);
    if (a < 0.0f) {
        a = 0.0f;
    } else if (a > 18.0f) {
        a = 20.0f + 40.0f * (a - 18.0f);
    }
    return (s32)(a * 0x100) + BOOM_MIN_TURN;
}

#define BOOM_VANILLA_SPEED 12.0f

/**
 * Vanilla OoT EnBoom_Fly steering: step yaw and pitch a fraction of the way to the target each frame, 12% when far
 * and more inside 200 units. Vanilla flies at 12 units a frame, so the fraction is scaled to this boomerang's speed
 * to trace the same arc on the ground. Returns false once the target is more than 90 degrees off the heading
 * (vanilla drops the target there; here that means we've passed it).
 */
static s32 EnBoom_SteerVanilla(EnBoom* this, Vec3f* targetPos) {
    s16 yawTarget = Actor_WorldYawTowardPoint(&this->actor, targetPos);
    s16 yawDiff = this->actor.world.rot.y - yawTarget;
    s16 pitchTarget = Actor_WorldPitchTowardPoint(&this->actor, targetPos);
    s16 pitchDiff = this->actor.world.rot.x - pitchTarget;
    f32 distXYZScale = (200.0f - Math_Vec3f_DistXYZ(&this->actor.world.pos, targetPos)) * 0.005f;

    if (ABS(yawDiff) > 0x4000) {
        return false;
    }

    distXYZScale = CLAMP(distXYZScale, 0.12f, 1.0f);
    distXYZScale = 1.0f - powf(1.0f - distXYZScale, this->speed / BOOM_VANILLA_SPEED);

    Math_ScaledStepToS(&this->actor.world.rot.y, yawTarget, (s16)(ABS(yawDiff) * distXYZScale));
    Math_ScaledStepToS(&this->actor.world.rot.x, pitchTarget, (s16)(ABS(pitchDiff) * distXYZScale));
    return true;
}

static void EnBoom_StartReturn(EnBoom* this, Player* player) {
    this->justHit = true;
    this->firstLeg = false;
    this->moveTo = &player->actor;
    this->currentTargetIndex = this->targetCount;
    this->freeFlyOut = false;
    this->returnTimer = 0;
}

// procWait's throw branch, run on the first frame of flight (the player fills in the targets after spawning us).
static void EnBoom_Launch(EnBoom* this) {
    Actor* target = EnBoom_GetCurrentTarget(this);
    Vec3f aimPos;

    this->launched = true;
    this->justHit = false;

    if (target != NULL) {
        // Keep the spawn heading and pitch: the vanilla steering arcs in from there.
        this->freeFlyOut = false;
        this->firstLeg = true;
        return;
    } else {
        // No targets: fly to the end of the throw line, which starts out on the spawn heading.
        f32 cosPitch = Math_CosS(this->actor.world.rot.x);

        this->freeFlyPos.x = this->actor.world.pos.x + Math_SinS(this->actor.world.rot.y) * cosPitch * BOOM_FLY_MAX;
        this->freeFlyPos.y = this->actor.world.pos.y - Math_SinS(this->actor.world.rot.x) * BOOM_FLY_MAX;
        this->freeFlyPos.z = this->actor.world.pos.z + Math_CosS(this->actor.world.rot.y) * cosPitch * BOOM_FLY_MAX;
        aimPos = this->freeFlyPos;

        this->targetCount = 0;
        this->currentTargetIndex = 0;
        this->actor.world.rot.y = Actor_WorldYawTowardPoint(&this->actor, &aimPos) + BOOM_FREE_LAUNCH_ANGLE;
        this->freeFlyOut = !this->thirdPerson;
    }

    this->actor.world.rot.x = Actor_WorldPitchTowardPoint(&this->actor, &aimPos);
}

void EnBoom_Fly(EnBoom* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Actor* target;
    Actor* currentTarget = NULL;
    DynaPolyActor* hitDyna;
    s32 hitDynaID;
    s32 hitWall;
    Vec3f hitPoint;
    Vec3f targetPos;
    s16 yawToTarget;
    s16 angleOff;
    s32 maxTurn;
    f32 dist;
    s32 passed = false;

    if (!this->launched) {
        EnBoom_Launch(this);
    }

    // --- 1. COLLIDER RESULTS FROM LAST FRAME ---
    if (this->collider.base.atFlags & AT_HIT) {
        Actor* hitActor = this->collider.base.at;

        // Pick up items and skulltula tokens on contact, targeted or not.
        if ((hitActor != NULL) && ((hitActor->id == ACTOR_EN_ITEM00) || (hitActor->id == ACTOR_EN_SI)) &&
            (this->grabCount < ARRAY_COUNT(this->grabbedActors)) && !EnBoom_IsGrabbed(this, hitActor)) {
            this->grabbedActors[this->grabCount++] = hitActor;
            if (hitActor->id == ACTOR_EN_SI) {
                hitActor->flags |= ACTOR_FLAG_HOOKSHOT_ATTACHED;
            }
        }

        if (this->moveTo == NULL) {
            if (this->collider.base.atFlags & AT_BOUNCED) {
                // Hit something hard (TWW: ChkAtShieldHit): come back.
                EnBoom_StartReturn(this, player);
            } else {
                // rockLineCallback: cross the hit actor off the list. If it was the current target, move on.
                for (s32 i = this->currentTargetIndex; i < this->targetCount; i++) {
                    if (this->targetActors[i] == hitActor) {
                        this->targetActors[i] = NULL;
                        if (i == this->currentTargetIndex) {
                            this->justHit = true;
                            this->firstLeg = false;
                            this->freeFlyOut = false;
                            this->currentTargetIndex++;
                        }
                    }
                }
            }
        }
    }
    this->collider.base.atFlags &= ~(AT_HIT | AT_BOUNCED);

    // --- 2. DESTINATION (setAimPos) ---
    if (this->moveTo != NULL) {
        targetPos = this->moveTo->focus.pos;
    } else {
        currentTarget = EnBoom_GetCurrentTarget(this);
        if (currentTarget != NULL) {
            EnBoom_GetActorAimPos(currentTarget, &targetPos);
        } else {
            targetPos = this->freeFlyPos;
        }
    }

    dist = Math_Vec3f_DistXYZ(&this->actor.world.pos, &targetPos);
    yawToTarget = Actor_WorldYawTowardPoint(&this->actor, &targetPos);

    // Last frame we went through a target: swerve off the line to the new destination, on the side we're already
    // heading, so the boomerang curves in to it.
    if (this->justHit) {
        this->justHit = false;
        if (BINANG_SUB(yawToTarget, this->actor.world.rot.y) > 0) {
            this->actor.world.rot.y = yawToTarget - BOOM_SWERVE_ANGLE;
        } else {
            this->actor.world.rot.y = yawToTarget + BOOM_SWERVE_ANGLE;
        }
    }
    angleOff = BINANG_SUB(yawToTarget, this->actor.world.rot.y);

    // --- 3. HIT / RETURN CHECKS ---
    if (this->moveTo == NULL) {
        if (currentTarget != NULL) {
            if ((dist < this->speed) || EnBoom_IsGrabbed(this, currentTarget)) {
                this->justHit = true;
                this->firstLeg = false;
                this->freeFlyOut = false;
                this->targetActors[this->currentTargetIndex] = NULL;
                this->currentTargetIndex++;
            } else if (this->firstLeg && (ABS(angleOff) > 0x4000)) {
                // The vanilla arc went past the first target without touching it (vanilla drops the target here).
                // Move on to the next destination from the current heading.
                passed = true;
                this->firstLeg = false;
                this->targetActors[this->currentTargetIndex] = NULL;
                this->currentTargetIndex++;
            }
        } else if (this->freeFlyOut && (dist < this->speed)) {
            // Reached the end of a free throw.
            this->justHit = true;
            this->freeFlyOut = false;
        }

        if (player->boomerangQuickRecall ||
            (!this->freeFlyOut && (EnBoom_GetCurrentTarget(this) == NULL))) {
            EnBoom_StartReturn(this, player);
        }

        if (passed) {
            this->justHit = false; // nothing to go through: don't snap back toward the target we passed
        }
    }

    // --- 4. STEER ---
    if (this->justHit) {
        // Go straight through what we just hit (or turn straight back on a recall).
        this->actor.world.rot.y = yawToTarget;
        this->actor.world.rot.x = Actor_WorldPitchTowardPoint(&this->actor, &targetPos);
    } else if (this->firstLeg && (this->moveTo == NULL) && (currentTarget != NULL)) {
        // Initial throw: the vanilla OoT arc.
        EnBoom_SteerVanilla(this, &targetPos);
    } else {
        maxTurn = EnBoom_GetMaxTurn(this, dist);
        this->actor.world.rot.y += CLAMP((s32)angleOff, -maxTurn, maxTurn);
        this->actor.world.rot.x = Actor_WorldPitchTowardPoint(&this->actor, &targetPos);
    }

    Actor_SetProjectileSpeed(&this->actor, this->speed);
    Actor_MoveXZGravity(&this->actor);
    func_8002F974(&this->actor, NA_SE_IT_BOOMERANG_FLY - SFX_FLAG);

    // --- 5. WALLS (checkBgHit), outbound only ---
    if (this->moveTo == NULL) {
        hitWall = BgCheck_EntityLineTest1(&play->colCtx, &this->actor.prevPos, &this->actor.world.pos, &hitPoint,
                                          &this->actor.wallPoly, true, true, true, true, &hitDynaID);

        if (hitWall) {
            if (func_8002F9EC(play, &this->actor, this->actor.wallPoly, hitDynaID, &hitPoint) != 0 ||
                (hitDynaID != BGCHECK_SCENE && ((hitDyna = DynaPoly_GetActor(&play->colCtx, hitDynaID)) != NULL) &&
                 hitDyna->actor.id == ACTOR_BG_BDAN_OBJECTS && hitDyna->actor.params == 0)) {
                hitWall = false;
            } else {
                CollisionCheck_SpawnShieldParticlesMetal(play, &hitPoint);
            }
        }

        if (hitWall) {
            // Bounce straight back and head home without the swerve.
            this->actor.world.rot.x = -this->actor.world.rot.x;
            this->actor.world.rot.y += 0x8000;
            EnBoom_StartReturn(this, player);
            this->justHit = false;
        }
    }

    // --- 6. CATCH ---
    if (this->moveTo != NULL) {
        if ((Math_Vec3f_DistXYZ(&this->actor.world.pos, &player->actor.focus.pos) < this->speed * 2.0f) ||
            player->boomerangQuickRecall) {
            // Hand everything in the grab bag to Link.
            for (s32 i = 0; i < this->grabCount; i++) {
                target = this->grabbedActors[i];
                if (target != NULL && target->update != NULL) {
                    Math_Vec3f_Copy(&target->world.pos, &player->actor.world.pos);

                    if (target->id == ACTOR_EN_ITEM00) {
                        target->gravity = -0.9f;
                        target->bgCheckFlags &= ~0x03;
                    } else {
                        target->flags &= ~ACTOR_FLAG_HOOKSHOT_ATTACHED;
                    }
                }
            }

            player->stateFlags1 &= ~PLAYER_STATE1_BOOMERANG_THROWN;
            player->boomerangQuickRecall = false;
            this->actor.draw = NULL;
            this->returnTimer = 8;
            EnBoom_SetupAction(this, EnBoom_Caught);
            return;
        }
    }

    // --- 7. DRAG THE GRAB BAG ALONG ---
    for (s32 i = 0; i < this->grabCount; i++) {
        target = this->grabbedActors[i];
        if (target != NULL) {
            if (target->update == NULL) {
                this->grabbedActors[i] = NULL;
            } else {
                Math_Vec3f_Copy(&target->world.pos, &this->actor.world.pos);
            }
        }
    }
}

void EnBoom_Update(Actor* thisx, PlayState* play) {
    EnBoom* this = (EnBoom*)thisx;
    Player* player = GET_PLAYER(play);

    if (!(player->stateFlags1 & PLAYER_STATE1_IN_CUTSCENE)) {
        this->actionFunc(this, play);
        Actor_SetFocus(&this->actor, 0.0f);
        this->activeTimer++;
    }
}

void EnBoom_Draw(Actor* thisx, PlayState* play) {
    // Vectors for the physical damage hitbox (full width)
    static Vec3f sHitbox_v1 = { -960.0f, 0.0f, 0.0f };
    static Vec3f sHitbox_v2 = { 960.0f, 0.0f, 0.0f };

    // Vectors for Trail 1 (Inner set to -400, outer set to 800)
    static Vec3f sTrail1_Inner = { -400.0f, 0.0f, 0.0f };
    static Vec3f sTrail1_Outer = { 800.0f, 0.0f, 0.0f };

    // Vectors for Trail 2 (Inner set to 400, outer set to -800)
    static Vec3f sTrail2_Inner = { 400.0f, 0.0f, 0.0f };
    static Vec3f sTrail2_Outer = { -800.0f, 0.0f, 0.0f };

    EnBoom* this = (EnBoom*)thisx;
    Vec3f hitbox_v1, hitbox_v2;
    Vec3f trail1_v1, trail1_v2;
    Vec3f trail2_v1, trail2_v2;

    OPEN_DISPS(play->state.gfxCtx);

    Matrix_RotateY(this->actor.world.rot.y * (M_PI / 0x8000), MTXMODE_APPLY);
    Matrix_RotateZ(0x1F40 * (M_PI / 0x8000), MTXMODE_APPLY);
    Matrix_RotateX(this->actor.world.rot.x * (M_PI / 0x8000), MTXMODE_APPLY);

    // Spin the boomerang
    Matrix_RotateY((this->activeTimer * 8000) * (M_PI / 0x8000), MTXMODE_APPLY);

    // 1. Calculate the full-width vectors for the hitbox
    Matrix_MultVec3f(&sHitbox_v1, &hitbox_v1);
    Matrix_MultVec3f(&sHitbox_v2, &hitbox_v2);

    // 2. Calculate the smaller vectors for the two distinct visual trails
    Matrix_MultVec3f(&sTrail1_Inner, &trail1_v1);
    Matrix_MultVec3f(&sTrail1_Outer, &trail1_v2);
    Matrix_MultVec3f(&sTrail2_Inner, &trail2_v1);
    Matrix_MultVec3f(&sTrail2_Outer, &trail2_v2);

    // Pass the full-size HITBOX vectors to the collision checker
    if (func_80090480(play, &this->collider, &this->boomerangInfo, &hitbox_v1, &hitbox_v2) != 0) {
        // Swap v2 (outer) and v1 (inner) so the bright p1StartColor goes to the outer edge
        EffectBlure_AddVertex(Effect_GetByIndex(this->effectIndex1), &trail1_v2, &trail1_v1);
        EffectBlure_AddVertex(Effect_GetByIndex(this->effectIndex2), &trail2_v2, &trail2_v1);
    }

    Gfx_SetupDL_25Opa(play->state.gfxCtx);

    gSPMatrix(POLY_OPA_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(POLY_OPA_DISP++, gBoomerangRefDL);

    CLOSE_DISPS(play->state.gfxCtx);

    // --- WIND WAKER IN-FLIGHT TARGET ARROWS ---
    // Loop through the targets starting at the CURRENT index.
    // When the boomerang hits a target and increments the index, the arrow is naturally skipped!
    for (int i = this->currentTargetIndex; i < this->targetCount; i++) {
        Actor* lockedActor = this->targetActors[i];
        if (lockedActor != NULL && lockedActor->update != NULL) {
            Player_DrawBoomerangTargetArrow(play, lockedActor);
        }
    }
}