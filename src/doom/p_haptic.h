//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//   Gamepad haptic feedback for the local player.  Only feedback: these
//   never change the game, use no random numbers and stay silent during
//   demo playback, so demos and net games are unaffected.
//

#ifndef __P_HAPTIC__
#define __P_HAPTIC__

#include "d_player.h"

void P_HapticWeapon(player_t *player);
void P_HapticDamage(player_t *player, int damage);
void P_HapticDeath(player_t *player);
void P_HapticLand(player_t *player, boolean hard);
void P_HapticPickup(player_t *player, int sound);

// Once a frame: the DualSense trigger effects for the local player.
void P_HapticTriggers(void);

#endif
