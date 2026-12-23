/*
 * File: z_magic_fire.c
 * Overlay: ovl_Magic_Fire
 * Description: Din's Fire
 */

#include "z_magic_fire.h"
#include "soh/ResourceManagerHelpers.h"
#include "objects/gameplay_keep/gameplay_keep.h"

#define FLAGS (ACTOR_FLAG_UPDATE_CULLING_DISABLED | ACTOR_FLAG_UPDATE_DURING_OCARINA)

void MagicFire_Init(Actor* thisx, PlayState* play);
void MagicFire_Destroy(Actor* thisx, PlayState* play);
void MagicFire_Update(Actor* thisx, PlayState* play);
void MagicFire_Draw(Actor* thisx, PlayState* play);

void MagicFire_UpdateBeforeCast(Actor* thisx, PlayState* play);

typedef enum {
    /* 0x00 */ DF_ACTION_INITIALIZE,
    /* 0x01 */ DF_ACTION_EXPAND_SLOWLY,
    /* 0x02 */ DF_ACTION_STOP_EXPANDING,
    /* 0x03 */ DF_ACTION_EXPAND_QUICKLY
} MagicFireAction;

typedef enum {
    /* 0x00 */ DF_SCREEN_TINT_NONE,
    /* 0x01 */ DF_SCREEN_TINT_FADE_IN,
    /* 0x02 */ DF_SCREEN_TINT_MAINTAIN,
    /* 0x03 */ DF_SCREEN_TINT_FADE_OUT,
    /* 0x04 */ DF_SCREEN_TINT_FINISHED
} MagicFireScreenTint;

const ActorInit Magic_Fire_InitVars = {
    ACTOR_MAGIC_FIRE,
    ACTORCAT_ITEMACTION,
    FLAGS,
    OBJECT_GAMEPLAY_KEEP,
    sizeof(MagicFire),
    (ActorFunc)MagicFire_Init,
    (ActorFunc)MagicFire_Destroy,
    (ActorFunc)MagicFire_Update,
    (ActorFunc)MagicFire_Draw,
    NULL,
};

#include "overlays/ovl_Magic_Fire/ovl_Magic_Fire.h"

static ColliderCylinderInit sCylinderInit = {
    {
        COLTYPE_NONE,
        AT_ON | AT_TYPE_PLAYER,
        AC_NONE,
        OC1_NONE,
        OC2_TYPE_1,
        COLSHAPE_CYLINDER,
    },
    {
        ELEMTYPE_UNK0,
        { 0x00020000, 0x00, 0x01 },
        { 0x00000000, 0x00, 0x00 },
        TOUCH_ON | TOUCH_SFX_NONE,
        BUMP_NONE,
        OCELEM_NONE,
    },
    { 9, 9, 0, { 0, 0, 0 } },
};

static InitChainEntry sInitChain[] = {
    ICHAIN_VEC3F(scale, 0, ICHAIN_STOP),
};

static u8 sVertexIndices[] = {
    3,  4,  5,  6,  7,  8,  9,  10, 16, 17, 18, 19, 25, 26, 27, 32, 35, 36, 37, 38,
    39, 45, 46, 47, 52, 53, 54, 59, 60, 61, 67, 68, 69, 70, 71, 72, 0,  1,  11, 12,
    14, 20, 21, 23, 28, 30, 33, 34, 40, 41, 43, 48, 50, 55, 57, 62, 64, 65, 73, 74,
};

void MagicFire_Init(Actor* thisx, PlayState* play) {
    MagicFire* this = (MagicFire*)thisx;

    Actor_ProcessInitChain(&this->actor, sInitChain);
    this->action = 0;
    this->screenTintBehaviour = 0;
    this->actionTimer = 0;
    this->alphaMultiplier = -3.0f;
    Actor_SetScale(&this->actor, 0.0f);
    Collider_InitCylinder(play, &this->collider);
    Collider_SetCylinder(play, &this->collider, &this->actor, &sCylinderInit);
    Collider_UpdateCylinder(&this->actor, &this->collider);
    this->actor.update = MagicFire_UpdateBeforeCast;
    this->actionTimer = 20;
    this->actor.room = -1;
    if (this->actor.params != 0) {
        // Faster Din's Fire: held (charging) until Player releases it, so no cast timer
        this->actionTimer = 0;
        this->sparkPos = this->actor.world.pos;
        Lights_PointNoGlowSetInfo(&this->sparkLightInfo, this->sparkPos.x, this->sparkPos.y, this->sparkPos.z, 255,
                                  120, 60, 0);
        this->sparkLightNode = LightContext_InsertLight(play, &play->lightCtx, &this->sparkLightInfo);
    }
}

void MagicFire_Destroy(Actor* thisx, PlayState* play) {
    MagicFire* this = (MagicFire*)thisx;

    if (this->sparkLightNode != NULL) {
        LightContext_RemoveLight(play, &play->lightCtx, this->sparkLightNode);
        this->sparkLightNode = NULL;
    }
    Magic_Reset(play);
}

// Faster Din's Fire: the spark rides on Link's left hand
static void MagicFire_UpdateSparkPos(MagicFire* this, Player* player) {
    this->sparkPos = player->bodyPartsPos[PLAYER_BODYPART_L_HAND];
}

// Faster Din's Fire: a wave of flames that rolls out along the floor at the edge of the blast (remake style).
// Flames spawned per frame grow with the ring so it stays evenly filled without bunching up around Link at the start.
// Each flame lives about 6 frames, so the ring peaks at roughly 6 * MAGIC_FIRE_RING_FLAMES_MAX effect table slots.
#define MAGIC_FIRE_RING_FLAMES_MIN 6
#define MAGIC_FIRE_RING_FLAMES_MAX 24
static void MagicFire_SpawnFlameRing(MagicFire* this, PlayState* play) {
    static Vec3f accel = { 0.0f, 0.6f, 0.0f };
    f32 radius = this->actor.scale.x * 325.0f; // same as the collider
    s32 count = MAGIC_FIRE_RING_FLAMES_MIN + (s32)((MAGIC_FIRE_RING_FLAMES_MAX - MAGIC_FIRE_RING_FLAMES_MIN) *
                                                   CLAMP_MAX(this->actor.scale.x / 1.15f, 1.0f));
    s32 spacing = 0x10000 / count;
    // Shift each frame's flames by 3/8 of the gap so they don't line up in spokes
    s16 angleOffset = (play->gameplayFrames % 8) * ((spacing * 3) / 8);
    Vec3f pos;
    Vec3f vel;
    s32 i;

    for (i = 0; i < count; i++) {
        s16 angle = angleOffset + (i * spacing) + (s16)Rand_CenteredFloat(spacing * 0.5f);
        f32 sin = Math_SinS(angle);
        f32 cos = Math_CosS(angle);
        f32 r = radius * (0.85f + Rand_ZeroOne() * 0.15f);

        pos.x = this->actor.world.pos.x + (sin * r);
        pos.y = this->actor.world.pos.y + 5.0f;
        pos.z = this->actor.world.pos.z + (cos * r);
        // Roll outward with the edge of the blast
        vel.x = sin * 6.0f;
        vel.y = 1.0f;
        vel.z = cos * 6.0f;
        EffectSsDeadDb_Spawn(play, &pos, &vel, &accel, 140 + (s16)Rand_ZeroFloat(60.0f), 8, 255, 255, 100, 255, 255, 60,
                             0, 1, 6, false);
    }
}

// Same growth/burst curve as the Farore's Wind point (Actor_DrawFaroresWindPointer): grows over 40 frames while
// charging, then swells and fades over ~8 frames once released.
static f32 MagicFire_SparkRatio(MagicFire* this, s32* alpha) {
    *alpha = 255;
    if (this->actor.params == MAGIC_FIRE_PARAM_FAST) {
        // The fast cast is much shorter than Farore's, so grow over 12 frames instead of 40
        return CLAMP_MAX(this->sparkTimer, 12) * (1.0f / 12.0f);
    }
    *alpha = 255 - (this->sparkFadeTimer * 30);
    return 1.0f + (this->sparkFadeTimer * 0.2f);
}

void MagicFire_UpdateBeforeCast(Actor* thisx, PlayState* play) {
    MagicFire* this = (MagicFire*)thisx;
    Player* player = GET_PLAYER(play);

    if ((play->msgCtx.msgMode == MSGMODE_OCARINA_CORRECT_PLAYBACK) || (play->msgCtx.msgMode == MSGMODE_SONG_PLAYED)) {
        Actor_Kill(&this->actor);
        return;
    }
    if (this->actor.params == MAGIC_FIRE_PARAM_FAST) {
        // Charging: hold at Link's hands with a red spark until Player releases it on the slam
        static Vec3f sparkVel = { 0.0f, -0.05f, 0.0f };
        static Vec3f sparkAccel = { 0.0f, -0.025f, 0.0f };
        Color_RGBA8 sparkPrim = { 255, 255, 200, 0 };
        Color_RGBA8 sparkEnv = { 255, 0, 0, 0 };
        Vec3f effectPos;
        s32 alpha;

        MagicFire_UpdateSparkPos(this, player);
        this->sparkTimer++;
        effectPos.x = this->sparkPos.x + Rand_CenteredFloat(6.0f);
        effectPos.y = this->sparkPos.y + (6.0f * Rand_ZeroOne());
        effectPos.z = this->sparkPos.z + Rand_CenteredFloat(6.0f);
        EffectSsKiraKira_SpawnDispersed(play, &effectPos, &sparkVel, &sparkAccel, &sparkPrim, &sparkEnv, 1000, 16);
        Lights_PointNoGlowSetInfo(&this->sparkLightInfo, this->sparkPos.x, this->sparkPos.y, this->sparkPos.z, 255,
                                  120, 60, (s16)(500.0f * MagicFire_SparkRatio(this, &alpha)));
        this->actor.world.pos = player->actor.world.pos;
        return;
    }
    if (this->actionTimer > 0) {
        this->actionTimer--;
    } else {
        this->actor.update = MagicFire_Update;
        Player_PlaySfx(&player->actor, NA_SE_PL_MAGIC_FIRE);
    }
    this->actor.world.pos = player->actor.world.pos;
}

void MagicFire_Update(Actor* thisx, PlayState* play) {
    MagicFire* this = (MagicFire*)thisx;
    Player* player = GET_PLAYER(play);
    s32 pad;
    u8 isFast = (this->actor.params != 0);

    this->actor.world.pos = player->actor.world.pos;
    if ((play->msgCtx.msgMode == MSGMODE_OCARINA_CORRECT_PLAYBACK) || (play->msgCtx.msgMode == MSGMODE_SONG_PLAYED)) {
        Actor_Kill(&this->actor);
        return;
    }
    if ((this->action == DF_ACTION_EXPAND_SLOWLY) ||
        (isFast && (this->action == DF_ACTION_EXPAND_QUICKLY))) {
        this->collider.info.toucher.damage = this->actionTimer + 25;
    } else if (this->action == DF_ACTION_STOP_EXPANDING) {
        this->collider.info.toucher.damage = this->actionTimer;
    }
    Collider_UpdateCylinder(&this->actor, &this->collider);
    this->collider.dim.radius = (this->actor.scale.x * 325.0f);
    this->collider.dim.height = (this->actor.scale.y * 450.0f);
    this->collider.dim.yShift = (this->actor.scale.y * -225.0f);
    // Faster Din's Fire: the hitbox only lasts while the wave is rolling out. Once it reaches the edge and starts
    // fading (see DF_ACTION_EXPAND_QUICKLY below), it stops hitting.
    if (!(isFast && (this->action == DF_ACTION_EXPAND_QUICKLY) && (this->actor.scale.x >= (1.15f * 0.97f)))) {
        CollisionCheck_SetAT(play, &play->colChkCtx, &this->collider.base);
    }

    switch (this->action) {
        case DF_ACTION_INITIALIZE:
            this->actionTimer = 30;
            this->actor.scale.x = this->actor.scale.y = this->actor.scale.z = 0.0f;
            this->actor.world.rot.x = this->actor.world.rot.y = this->actor.world.rot.z = 0;
            this->actor.shape.rot.x = this->actor.shape.rot.y = this->actor.shape.rot.z = 0;
            this->alphaMultiplier = 0.0f;
            this->scalingSpeed = 0.08f;
            this->action++;
            if (isFast) {
                // Skip the slow growth and the hold: burst straight out to full range
                this->alphaMultiplier = 1.0f;
                this->actionTimer = 20;
                this->action = DF_ACTION_EXPAND_QUICKLY;
            }
            break;
        case DF_ACTION_EXPAND_SLOWLY: // Fire sphere slowly expands out of player for 30 frames
            Math_StepToF(&this->alphaMultiplier, 1.0f, 1.0f / 30.0f);
            if (this->actionTimer > 0) {
                Math_SmoothStepToF(&this->actor.scale.x, 0.4f, this->scalingSpeed, 0.1f, 0.001f);
                this->actor.scale.y = this->actor.scale.z = this->actor.scale.x;
            } else {
                this->actionTimer = 25;
                this->action++;
            }
            break;
        case DF_ACTION_STOP_EXPANDING: // Sphere stops expanding and maintains size for 25 frames
            if (this->actionTimer <= 0) {
                this->actionTimer = 15;
                this->action++;
                this->scalingSpeed = 0.05f;
            }
            break;
        case DF_ACTION_EXPAND_QUICKLY: // Sphere beings to grow again and quickly expands out until killed
            if (isFast) {
                f32 progress;

                // Ease out to the vanilla final radius (~1.15 scale) in about 17 frames. The flame starts thinning
                // as it nears the edge (still burning), then fades out completely once it gets there.
                Math_SmoothStepToF(&this->actor.scale.x, 1.15f, 0.22f, 0.1f, 0.001f);
                this->actor.scale.y = this->actor.scale.z = this->actor.scale.x;
                progress = this->actor.scale.x / 1.15f;
                if (progress < 0.97f) {
                    MagicFire_SpawnFlameRing(this, play);
                }
                if (progress < 0.97f) {
                    this->alphaMultiplier = (progress < 0.6f) ? 1.0f : 1.0f - ((progress - 0.6f) / 0.37f) * 0.6f;
                } else {
                    this->alphaMultiplier -= 0.08f;
                }
                if (this->alphaMultiplier <= 0.0f) {
                    this->alphaMultiplier = 0.0f;
                    this->action = 0;
                    Actor_Kill(&this->actor);
                }
                break;
            }
            this->alphaMultiplier -= 8.0f / 119.00001f;
            this->actor.scale.x += this->scalingSpeed;
            this->actor.scale.y += this->scalingSpeed;
            this->actor.scale.z += this->scalingSpeed;
            if (this->alphaMultiplier <= 0.0f) {
                this->action = 0;
                Actor_Kill(&this->actor);
            }
            break;
    }
    switch (this->screenTintBehaviour) {
        case DF_SCREEN_TINT_NONE:
            if (this->screenTintBehaviourTimer <= 0) {
                this->screenTintBehaviourTimer = isFast ? 6 : 20;
                this->screenTintBehaviour = DF_SCREEN_TINT_FADE_IN;
            }
            break;
        case DF_SCREEN_TINT_FADE_IN:
            this->screenTintIntensity = 1.0f - (this->screenTintBehaviourTimer / (isFast ? 6.0f : 20.0f));
            if (this->screenTintBehaviourTimer <= 0) {
                this->screenTintBehaviourTimer = isFast ? 6 : 45;
                this->screenTintBehaviour = DF_SCREEN_TINT_MAINTAIN;
            }
            break;
        case DF_SCREEN_TINT_MAINTAIN:
            if (this->screenTintBehaviourTimer <= 0) {
                this->screenTintBehaviourTimer = 5;
                this->screenTintBehaviour = DF_SCREEN_TINT_FADE_OUT;
            }
            break;
        case DF_SCREEN_TINT_FADE_OUT:
            this->screenTintIntensity = (this->screenTintBehaviourTimer / 5.0f);
            if (this->screenTintBehaviourTimer <= 0) {
                this->screenTintBehaviour = DF_SCREEN_TINT_FINISHED;
            }
            break;
    }
    if (this->actionTimer > 0) {
        this->actionTimer--;
    }
    if (this->screenTintBehaviourTimer > 0) {
        this->screenTintBehaviourTimer--;
    }
    if (isFast && (this->sparkLightNode != NULL)) {
        s32 alpha;
        f32 ratio;

        MagicFire_UpdateSparkPos(this, player);
        this->sparkFadeTimer++;
        ratio = MagicFire_SparkRatio(this, &alpha);
        Lights_PointNoGlowSetInfo(&this->sparkLightInfo, this->sparkPos.x, this->sparkPos.y, this->sparkPos.z, 255,
                                  120, 60, (alpha > 0) ? (s16)(500.0f * ratio) : 0);
    }
}

static void MagicFire_DrawSpark(MagicFire* this, PlayState* play) {
    s32 alpha;
    f32 scale = 0.025f * MagicFire_SparkRatio(this, &alpha);
    Color_RGB8 sparkEnv = { 255, 0, 0 };
    Color_RGB8 sparkPrim = { 255, 255, 200 };

    if (alpha <= 0) {
        return;
    }

    OPEN_DISPS(play->state.gfxCtx);
    Matrix_Push();
    POLY_XLU_DISP = Gfx_SetupDL(POLY_XLU_DISP, 0x19);
    Matrix_Translate(this->sparkPos.x, this->sparkPos.y, this->sparkPos.z, MTXMODE_NEW);
    Matrix_Scale(scale, scale, scale, MTXMODE_APPLY);
    Matrix_Mult(&play->billboardMtxF, MTXMODE_APPLY);
    Matrix_Push();
    gDPPipeSync(POLY_XLU_DISP++);
    gDPSetPrimColor(POLY_XLU_DISP++, 128, 128, sparkPrim.r, sparkPrim.g, sparkPrim.b, alpha);
    gDPSetEnvColor(POLY_XLU_DISP++, sparkEnv.r, sparkEnv.g, sparkEnv.b, 255);
    Matrix_RotateZ(((play->gameplayFrames * 1500) & 0xFFFF) * M_PI / 32768.0f, MTXMODE_APPLY);
    gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPDisplayList(POLY_XLU_DISP++, gEffFlash1DL);
    Matrix_Pop();
    Matrix_RotateZ(~((play->gameplayFrames * 1200) & 0xFFFF) * M_PI / 32768.0f, MTXMODE_APPLY);
    gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPDisplayList(POLY_XLU_DISP++, gEffFlash1DL);
    Matrix_Pop();
    CLOSE_DISPS(play->state.gfxCtx);
}

void MagicFire_Draw(Actor* thisx, PlayState* play) {
    MagicFire* this = (MagicFire*)thisx;
    s32 pad1;
    u32 gameplayFrames = play->gameplayFrames;
    s32 pad2;
    s32 i;
    u8 alpha;
    Color_RGB8 Spell_env = { 255, 0, 0 };
    Color_RGB8 Spell_col = { 255, 200, 0 };
    if (CVarGetInteger(CVAR_COSMETIC("Magic.DinsSecondary.Changed"), 0)) {
        Spell_env = CVarGetColor24(CVAR_COSMETIC("Magic.DinsSecondary.Value"), Spell_env);
    }
    if (CVarGetInteger(CVAR_COSMETIC("Magic.DinsPrimaryary.Changed"), 0)) {
        Spell_col = CVarGetColor24(CVAR_COSMETIC("Magic.DinsPrimary.Value"), Spell_col);
    }

    // Faster Din's Fire: the floor flame ring carries the look, so the dome is only a faint shell
    f32 domeAlpha = this->alphaMultiplier * ((this->actor.params != 0) ? 0.35f : 1.0f);

    if (this->actor.params != 0) {
        MagicFire_DrawSpark(this, play);
    }

    if (this->action > 0) {
        OPEN_DISPS(play->state.gfxCtx);
        POLY_XLU_DISP = Gfx_SetupDL_57(POLY_XLU_DISP);
        gDPSetPrimColor(POLY_XLU_DISP++, 0, 0, (u8)(s32)(60 * this->screenTintIntensity),
                        (u8)(s32)(20 * this->screenTintIntensity), (u8)(s32)(0 * this->screenTintIntensity),
                        (u8)(s32)(120 * this->screenTintIntensity));
        gDPSetAlphaDither(POLY_XLU_DISP++, G_AD_DISABLE);
        gDPSetColorDither(POLY_XLU_DISP++, G_CD_DISABLE);
        gDPFillRectangle(POLY_XLU_DISP++, 0, 0, 319, 239);
        Gfx_SetupDL_25Xlu(play->state.gfxCtx);
        gDPSetPrimColor(POLY_XLU_DISP++, 0, 0x80, Spell_col.r, Spell_col.g, Spell_col.b,
                        (u8)(domeAlpha * 255));
        gDPSetEnvColor(POLY_XLU_DISP++, Spell_env.r, Spell_env.g, Spell_env.b, (u8)(domeAlpha * 255));
        Matrix_Scale(0.15f, 0.15f, 0.15f, MTXMODE_APPLY);
        gSPMatrix(POLY_XLU_DISP++, MATRIX_NEWMTX(play->state.gfxCtx), G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gDPPipeSync(POLY_XLU_DISP++);
        gSPTexture(POLY_XLU_DISP++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
        gDPSetTextureLUT(POLY_XLU_DISP++, G_TT_NONE);
        gDPLoadTextureBlock(POLY_XLU_DISP++, sTex, G_IM_FMT_I, G_IM_SIZ_8b, 64, 64, 0, G_TX_NOMIRROR | G_TX_WRAP,
                            G_TX_NOMIRROR | G_TX_WRAP, 6, 6, 15, G_TX_NOLOD);
        gDPSetTile(POLY_XLU_DISP++, G_IM_FMT_I, G_IM_SIZ_8b, 8, 0, 1, 0, G_TX_NOMIRROR | G_TX_WRAP, 6, 14,
                   G_TX_NOMIRROR | G_TX_WRAP, 6, 14);
        gDPSetTileSize(POLY_XLU_DISP++, 1, 0, 0, 252, 252);
        gSPDisplayList(POLY_XLU_DISP++, sMaterialDL);
        gSPDisplayList(POLY_XLU_DISP++,
                       Gfx_TwoTexScrollEx(play->state.gfxCtx, 0, (gameplayFrames * 2) % 512,
                                          511 - ((gameplayFrames * 5) % 512), 64, 64, 1, (gameplayFrames * 2) % 256,
                                          255 - ((gameplayFrames * 20) % 256), 32, 32, 2, -5, 2, -20));
        gSPDisplayList(POLY_XLU_DISP++, sModelDL);
        CLOSE_DISPS(play->state.gfxCtx);

        alpha = (s32)(domeAlpha * 255);
        Vtx* vertices = ResourceMgr_LoadVtxByName(sSphereVtx);
        for (i = 0; i < 36; i++) {
            vertices[sVertexIndices[i]].n.a = alpha;
        }

        alpha = (s32)(domeAlpha * 76);
        for (i = 36; i < 60; i++) {
            vertices[sVertexIndices[i]].n.a = alpha;
        }
    }
}
