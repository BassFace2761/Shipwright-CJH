#pragma once

#ifdef __cplusplus

typedef enum {
    ADD_ICE_TRAP,
    ADD_BURN_TRAP,
    ADD_SHOCK_TRAP,
    ADD_KNOCK_TRAP,
    ADD_SPEED_TRAP,
    ADD_BOMB_TRAP,
    ADD_VOID_TRAP,
    ADD_AMMO_TRAP,
    ADD_KILL_TRAP,
    ADD_TELEPORT_TRAP,
    ADD_TRAP_MAX
} AltTrapType;

// Decides which trap the ice trap currently being received will turn into, so its text box can describe it.
// The next trap that fires uses this roll instead of rolling again.
// Returns ADD_TRAP_MAX when Extra Traps is disabled (plain ice trap).
AltTrapType ExtraTraps_PreRollTrap();

#endif
