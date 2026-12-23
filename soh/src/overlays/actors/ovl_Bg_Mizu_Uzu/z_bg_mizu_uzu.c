/*
 * File: z_bg_mizu_uzu.c
 * Overlay: ovl_Bg_Mizu_Uzu
 * Description: Water Noise
 */

#include "z_bg_mizu_uzu.h"
#include "objects/object_mizu_objects/object_mizu_objects.h"

#define FLAGS 0

#define UZU_SPIN_SPEED 0x1C0      // yaw added per frame
#define UZU_BLADE_LENGTH 283.0f   // reach of the collision's four blades from the center
#define UZU_BLADE_HEIGHT 455.0f   // the blades hang this far down from the actor
#define UZU_PUSH_RADIUS 240.0f    // the push stops growing past here (the rooms' walls)
#define UZU_PLAYER_CHECK_Y 26.0f  // height of the player's wall check, which is what the blades hit

void BgMizuUzu_Init(Actor* thisx, PlayState* play);
void BgMizuUzu_Destroy(Actor* thisx, PlayState* play);
void BgMizuUzu_Update(Actor* thisx, PlayState* play);
void BgMizuUzu_Draw(Actor* thisx, PlayState* play);

void func_8089F788(BgMizuUzu* this, PlayState* play);

const ActorInit Bg_Mizu_Uzu_InitVars = {
    ACTOR_BG_MIZU_UZU,
    ACTORCAT_PROP,
    FLAGS,
    OBJECT_MIZU_OBJECTS,
    sizeof(BgMizuUzu),
    (ActorFunc)BgMizuUzu_Init,
    (ActorFunc)BgMizuUzu_Destroy,
    (ActorFunc)BgMizuUzu_Update,
    (ActorFunc)BgMizuUzu_Draw,
    NULL,
};

static InitChainEntry sInitChain[] = {
    ICHAIN_F32(uncullZoneScale, 1000, ICHAIN_CONTINUE),
    ICHAIN_F32(uncullZoneDownward, 1000, ICHAIN_CONTINUE),
    ICHAIN_VEC3F_DIV1000(scale, 100, ICHAIN_STOP),
};

void BgMizuUzu_Init(Actor* thisx, PlayState* play) {
    s32 pad;
    BgMizuUzu* this = (BgMizuUzu*)thisx;
    CollisionHeader* colHeader = NULL;
    s32 pad2;

    Actor_ProcessInitChain(&this->dyna.actor, sInitChain);
    DynaPolyActor_Init(&this->dyna, DPM_UNK);
    CollisionHeader_GetVirtual(&gObjectMizuObjectsUzuCol_0074EC, &colHeader);
    this->dyna.bgId = DynaPoly_SetBgActor(play, &play->colCtx.dyna, &this->dyna.actor, colHeader);
    this->actionFunc = func_8089F788;
}

void BgMizuUzu_Destroy(Actor* thisx, PlayState* play) {
    BgMizuUzu* this = (BgMizuUzu*)thisx;

    DynaPoly_DeleteBgActor(play, &play->colCtx.dyna, this->dyna.bgId);
}

// SOH [Enhancement] Carries Link around the center at the speed the blades turn, in place of being hit by the blades.
static void BgMizuUzu_PushPlayerInCircle(BgMizuUzu* this, PlayState* play) {
    Player* player = GET_PLAYER(play);
    Vec3f* center = &this->dyna.actor.world.pos;
    f32 dx = player->actor.world.pos.x - center->x;
    f32 dz = player->actor.world.pos.z - center->z;
    f32 dist = sqrtf(SQ(dx) + SQ(dz));
    f32 checkY = player->actor.world.pos.y + UZU_PLAYER_CHECK_Y;

    if ((player->currentBoots == PLAYER_BOOTS_IRON) || player->swallowed || (player->actor.yDistToWater <= 0.0f) ||
        (dist > UZU_BLADE_LENGTH) || (checkY > center->y) || (checkY < center->y - UZU_BLADE_HEIGHT)) {
        return;
    }

    // Half a step of spin on top of the tangent makes each push end on the same circle it started on.
    player->pushedYaw = Math_Atan2S(dz, dx) + 0x4000 + (UZU_SPIN_SPEED / 2);
    // The player's update slows the push by up to 1 per frame, so step by more than that.
    Math_StepToF(&player->pushedSpeed, CLAMP_MAX(dist, UZU_PUSH_RADIUS) * (UZU_SPIN_SPEED * (M_PI / 0x8000)), 2.0f);
}

void func_8089F788(BgMizuUzu* this, PlayState* play) {
    Actor* thisx = &this->dyna.actor;
    s32 circularCurrent = CVarGetInteger(CVAR_ENHANCEMENT("CircularWhirlpools"), 0);

    if (circularCurrent) {
        BgMizuUzu_PushPlayerInCircle(this, play);
    }

    if (circularCurrent || (GET_PLAYER(play)->currentBoots == PLAYER_BOOTS_IRON)) {
        func_8003EBF8(play, &play->colCtx.dyna, this->dyna.bgId);
    } else {
        func_8003EC50(play, &play->colCtx.dyna, this->dyna.bgId);
    }
    Audio_PlayActorSound2(thisx, NA_SE_EV_WATER_CONVECTION - SFX_FLAG);
    thisx->shape.rot.y += UZU_SPIN_SPEED;
}

void BgMizuUzu_Update(Actor* thisx, PlayState* play) {
    BgMizuUzu* this = (BgMizuUzu*)thisx;

    this->actionFunc(this, play);
}

void BgMizuUzu_Draw(Actor* thisx, PlayState* play) {
}
