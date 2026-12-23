#pragma once

#include <libultraship/libultra/types.h>
#include "item-tables/ItemTableTypes.h"

#define RANDOMIZED_ENEMY_SPAWN_TABLE_SIZE 60

extern const char* enemyCVarList[];
extern const char* enemyNameList[];
extern void GetSelectedEnemies();

#ifdef __cplusplus
// Spawn weights: with "Weighted Enemy Pool" on, each enemy gets 0-10 "tickets" in the draw instead of an on/off
// checkbox. 0 removes it from the pool.
#define ENEMY_SPAWN_WEIGHT_MAX 10
#define ENEMY_SPAWN_WEIGHT_DEFAULT 5
const char* GetEnemyWeightCVar(int index);
#endif

#ifndef __cplusplus
struct PlayState;

uint8_t GetRandomizedEnemy(struct PlayState* play, int16_t* actorId, f32* posX, f32* posY, f32* posZ, int16_t* rotX,
                           int16_t* rotY, int16_t* rotZ, int16_t* params);
#endif
