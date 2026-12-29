#include <libultraship/bridge.h>
#include "soh/Enhancements/custom-message/CustomMessageTypes.h"
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/game-interactor/GameInteractor_Hooks.h"
#include "soh/Enhancements/randomizer/randomizer_entrance.h"
#include "soh/ShipInit.hpp"

extern "C" {
#include "functions.h"
#include "macros.h"
#include "variables.h"
#include "z64scene.h"
}

#define CVAR_BETTERSAVE_NAME CVAR_ENHANCEMENT("BetterSaveMenu")
#define CVAR_BETTERSAVE_DEFAULT 0
#define CVAR_BETTERSAVE_VALUE CVarGetInteger(CVAR_BETTERSAVE_NAME, CVAR_BETTERSAVE_DEFAULT)

// Values of pauseCtx->unk_1EC while the save prompt is open. 2 and 5 are vanilla states that close the pause menu.
typedef enum {
    SAVE_MENU_OPEN = 0,
    SAVE_MENU_ASK_SAVE = 1,
    SAVE_MENU_CLOSE_WITHOUT_SAVING = 2,
    SAVE_MENU_ASK_CONTINUE = 4,
    SAVE_MENU_CLOSE_AFTER_SAVING = 5,
    SAVE_MENU_RELOAD = 7,
} SaveMenuState;

static bool sReturnToSpawn = false;

static bool IsSceneDungeon(int16_t scene) {
    switch (scene) {
        case SCENE_DEKU_TREE:
        case SCENE_DEKU_TREE_BOSS:
        case SCENE_DODONGOS_CAVERN:
        case SCENE_DODONGOS_CAVERN_BOSS:
        case SCENE_JABU_JABU:
        case SCENE_JABU_JABU_BOSS:
        case SCENE_FOREST_TEMPLE:
        case SCENE_FOREST_TEMPLE_BOSS:
        case SCENE_FIRE_TEMPLE:
        case SCENE_FIRE_TEMPLE_BOSS:
        case SCENE_WATER_TEMPLE:
        case SCENE_WATER_TEMPLE_BOSS:
        case SCENE_SPIRIT_TEMPLE:
        case SCENE_SPIRIT_TEMPLE_BOSS:
        case SCENE_SHADOW_TEMPLE:
        case SCENE_SHADOW_TEMPLE_BOSS:
        case SCENE_BOTTOM_OF_THE_WELL:
        case SCENE_GERUDO_TRAINING_GROUND:
        case SCENE_ICE_CAVERN:
        case SCENE_INSIDE_GANONS_CASTLE:
        case SCENE_GANONS_TOWER:
        case SCENE_GANONS_TOWER_COLLAPSE_EXTERIOR:
        case SCENE_GANONS_TOWER_COLLAPSE_INTERIOR:
        case SCENE_GANONDORF_BOSS:
        case SCENE_GANON_BOSS:
        case SCENE_INSIDE_GANONS_CASTLE_COLLAPSE:
            return true;
        default:
            return false;
    }
}

static void PlaySaveSound() {
    Audio_PlaySoundGeneral(NA_SE_SY_PIECE_OF_HEART, &gSfxDefaultPos, 4, &gSfxDefaultFreqAndVolScale,
                           &gSfxDefaultFreqAndVolScale, &gSfxDefaultReverb);
}

// Hands over to the vanilla states that close the pause menu
static void ClosePauseMenu(PlayState* play, SaveMenuState closeState) {
    PauseContext* pauseCtx = &play->pauseCtx;

    Message_CloseTextbox(play);
    Interface_SetDoAction(play, DO_ACTION_NONE);
    gSaveContext.buttonStatus[0] = gSaveContext.buttonStatus[1] = gSaveContext.buttonStatus[2] =
        gSaveContext.buttonStatus[3] = BTN_ENABLED;
    gSaveContext.buttonStatus[5] = gSaveContext.buttonStatus[6] = gSaveContext.buttonStatus[7] =
        gSaveContext.buttonStatus[8] = BTN_ENABLED;
    gSaveContext.unk_13EA = 0;
    Interface_ChangeAlpha(50);
    pauseCtx->unk_1EC = closeState;
    WREG(2) = -6240;
    YREG(8) = static_cast<int16_t>(pauseCtx->unk_204);
    func_800F64E0(0);
}

static void StartReload(PlayState* play, bool returnToSpawn) {
    PlaySaveSound();
    Play_SaveSceneFlags(play);
    Sram_OpenSave();
    sReturnToSpawn = returnToSpawn;
    play->pauseCtx.promptChoice = 0;
    play->pauseCtx.unk_1EC = SAVE_MENU_RELOAD;
}

static void ReloadSave(PlayState* play) {
    GameInteractor_ExecuteOnExitGame(gSaveContext.fileNum);

    play->pauseCtx.state = 0;
    R_UPDATE_RATE = 3;
    R_PAUSE_MENU_MODE = 0;
    func_800981B8(&play->objectCtx);
    func_800418D0(&play->colCtx, play);
    // Reset frame counter to prevent autosave on respawn
    play->gameplayFrames = 0;
    gSaveContext.nextTransitionType = TRANS_TYPE_FADE_BLACK;
    Audio_QueueSeqCmd(0xF << 28 | SEQ_PLAYER_BGM_MAIN << 24 | 0xA);

    // Clear everything the file select clears when it loads a save, so timers, minigames and so on don't carry over
    gSaveContext.respawn[RESPAWN_MODE_DOWN].entranceIndex = ENTR_LOAD_OPENING;
    gSaveContext.respawnFlag = 0;
    gSaveContext.showTitleCard = true;
    if (!CVarGetInteger(CVAR_ENHANCEMENT("DogFollowsEverywhere"), 0)) {
        gSaveContext.dogParams = 0;
    }
    gSaveContext.timerState = TIMER_STATE_OFF;
    gSaveContext.subTimerState = SUBTIMER_STATE_OFF;
    for (auto& eventInf : gSaveContext.eventInf) {
        eventInf = 0;
    }
    gSaveContext.unk_13EE = 0x32;
    gSaveContext.nayrusLoveTimer = 0;
    gSaveContext.healthAccumulator = 0;
    gSaveContext.magicState = MAGIC_STATE_IDLE;
    gSaveContext.prevMagicState = MAGIC_STATE_IDLE;
    gSaveContext.forcedSeqId = NA_BGM_GENERAL_SFX;
    gSaveContext.nextCutsceneIndex = 0xFFEF;
    gSaveContext.cutsceneTrigger = 0;
    gSaveContext.chamberCutsceneNum = 0;
    gSaveContext.nextDayTime = 0xFFFF;
    gSaveContext.retainWeatherMode = 0;
    for (auto& buttonStatus : gSaveContext.buttonStatus) {
        buttonStatus = BTN_ENABLED;
    }
    gSaveContext.forceRisingButtonAlphas = gSaveContext.unk_13E8 = gSaveContext.unk_13EA = gSaveContext.unk_13EC = 0;
    gSaveContext.magicCapacity = 0;
    gSaveContext.magicFillTarget = gSaveContext.magic;
    gSaveContext.magicLevel = gSaveContext.magic = 0;
    gSaveContext.naviTimer = 0;

    play->state.running = false;
    SET_NEXT_GAMESTATE(&play->state, Play_Init, PlayState);
    gSaveContext.seqId = static_cast<uint8_t>(NA_BGM_DISABLED);
    gSaveContext.natureAmbienceId = 0xFF;

    // Randomizer picks its own save warp entrance in here, so Return to Spawn has to be applied afterwards
    GameInteractor_ExecuteOnLoadGame(gSaveContext.fileNum);

    if (sReturnToSpawn) {
        sReturnToSpawn = false;
        if (!IS_RANDO) {
            gSaveContext.entranceIndex = LINK_IS_CHILD ? ENTR_LINKS_HOUSE_CHILD_SPAWN : ENTR_TEMPLE_OF_TIME_WARP_PAD;
        } else if (LINK_IS_CHILD) {
            gSaveContext.entranceIndex = Entrance_OverrideNextIndex(ENTR_LINKS_HOUSE_CHILD_SPAWN);
        } else {
            // Normally ENTR_TEMPLE_OF_TIME_WARP_PAD, but ENTR_HYRULE_FIELD_10 is repurposed to tell the adult spawn
            // apart from the Prelude of Light
            gSaveContext.entranceIndex = Entrance_OverrideNextIndex(ENTR_HYRULE_FIELD_10);
        }
    }
}

// Returns whether the vanilla save prompt code should run this frame
static bool UpdateSaveMenu(PlayState* play) {
    PauseContext* pauseCtx = &play->pauseCtx;
    InterfaceContext* interfaceCtx = &play->interfaceCtx;
    Input* input = &play->state.input[0];
    bool isChoosing = Message_GetState(&play->msgCtx) == TEXT_STATE_CHOICE;
    // B and Start back out like they do in the vanilla prompt, instead of picking the highlighted choice
    bool cancelled =
        isChoosing && (CHECK_BTN_ALL(input->press.button, BTN_B) || CHECK_BTN_ALL(input->press.button, BTN_START));
    bool confirmed = isChoosing && !cancelled &&
                     (CHECK_BTN_ALL(input->press.button, BTN_A) || CHECK_BTN_ALL(input->press.button, BTN_CUP));

    switch (pauseCtx->unk_1EC) {
        case SAVE_MENU_OPEN:
            Message_StartTextbox(play, TEXT_SAVE_MSG, NULL);
            pauseCtx->unk_1EC = SAVE_MENU_ASK_SAVE;
            break;

        case SAVE_MENU_ASK_SAVE:
            if (cancelled || (confirmed && play->msgCtx.choiceIndex != 0)) {
                ClosePauseMenu(play, SAVE_MENU_CLOSE_WITHOUT_SAVING);
            } else if (confirmed) {
                PlaySaveSound();
                Play_PerformSave(play);
                pauseCtx->unk_1EC = SAVE_MENU_ASK_CONTINUE;
                // Restarting only differs from returning to spawn if the save remembers where Link was
                bool canRestart = IsSceneDungeon(gSaveContext.savedSceneNum) ||
                                  CVarGetInteger(CVAR_ENHANCEMENT("RememberSaveLocation"), 0);
                Message_StartTextbox(play, canRestart ? TEXT_CONTINUE_DUNGEON_MSG : TEXT_CONTINUE_OVERWORLD_MSG, NULL);
                return false;
            }
            break;

        case SAVE_MENU_ASK_CONTINUE:
            if (cancelled || (confirmed && play->msgCtx.choiceIndex == 0)) {
                ClosePauseMenu(play, SAVE_MENU_CLOSE_AFTER_SAVING);
            } else if (confirmed) {
                bool returnToSpawn =
                    play->msgCtx.choiceIndex == 2 || play->msgCtx.textId == TEXT_CONTINUE_OVERWORLD_MSG;
                StartReload(play, returnToSpawn);
            }
            break;

        case SAVE_MENU_RELOAD:
            if (interfaceCtx->unk_244 != 255) {
                interfaceCtx->unk_244 += 10;
                if (interfaceCtx->unk_244 >= 255) {
                    interfaceCtx->unk_244 = 255;
                    ReloadSave(play);
                }
            }
            break;

        default:
            Message_Update(play);
            return true;
    }

    // With Skip Text on, holding B would make the textbox close itself without a choice being made
    if (!isChoosing || cancelled || confirmed || !CHECK_BTN_ALL(input->cur.button, BTN_B)) {
        Message_Update(play);
    }
    return false;
}

static void RegisterBetterSaveMenu() {
    COND_VB_SHOULD(VB_LOAD_SAVE_MENU, CVAR_BETTERSAVE_VALUE, {
        PlayState* play = va_arg(args, PlayState*);
        // Boss Rush has no spawn or save file to go back to
        if (!IS_BOSS_RUSH) {
            *should = UpdateSaveMenu(play);
        }
    });

    COND_VB_SHOULD(VB_DRAW_SAVE_MENU, CVAR_BETTERSAVE_VALUE, {
        if (!IS_BOSS_RUSH) {
            *should = false;
        }
    });
}

static RegisterShipInitFunc initFunc(RegisterBetterSaveMenu, { CVAR_BETTERSAVE_NAME });
