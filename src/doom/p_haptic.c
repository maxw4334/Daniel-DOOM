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
//   Gamepad haptic feedback for the local player.
//

#include "doomstat.h"
#include "i_joystick.h"
#include "sounds.h"
#include "p_haptic.h"

static boolean Local(const player_t *player)
{
    return player == &players[consoleplayer] && !demoplayback;
}

// Per weapon: low motor, high motor, ms, right trigger, trigger ms.
static const struct
{
    float low, high;
    int ms;
    float trigger;
    int trigger_ms;
} weapon_fx[NUMWEAPONS] =
{
    [wp_fist]         = { 0.30f, 0.10f,  70, 0.25f,  60 },
    [wp_pistol]       = { 0.15f, 0.45f,  70, 0.35f,  60 },
    [wp_shotgun]      = { 0.70f, 0.60f, 140, 0.80f, 110 },
    [wp_chaingun]     = { 0.25f, 0.50f,  60, 0.40f,  50 },
    [wp_missile]      = { 0.65f, 0.35f, 170, 0.70f, 140 },
    [wp_plasma]       = { 0.10f, 0.35f,  50, 0.30f,  45 },
    [wp_bfg]          = { 1.00f, 0.55f, 320, 1.00f, 260 },
    [wp_chainsaw]     = { 0.30f, 0.35f,  80, 0.30f,  80 },
    [wp_supershotgun] = { 1.00f, 0.75f, 200, 1.00f, 150 },
};

void P_HapticWeapon(player_t *player)
{
    const weapontype_t w = player->readyweapon;

    if (!Local(player) || w < 0 || w >= NUMWEAPONS)
    {
        return;
    }
    I_Rumble(weapon_fx[w].low, weapon_fx[w].high, weapon_fx[w].ms);
    I_RumbleTriggers(0.0f, weapon_fx[w].trigger, weapon_fx[w].trigger_ms);
}

void P_HapticDamage(player_t *player, int damage)
{
    float s;

    if (!Local(player) || damage <= 0)
    {
        return;
    }
    s = 0.25f + damage / 50.0f;
    if (s > 1.0f)
    {
        s = 1.0f;
    }
    I_Rumble(s, s * 0.6f, damage > 60 ? 400 : 140 + damage * 4);
}

void P_HapticDeath(player_t *player)
{
    if (Local(player))
    {
        I_Rumble(1.0f, 0.8f, 650);
    }
}

void P_HapticLand(player_t *player, boolean hard)
{
    if (Local(player))
    {
        I_Rumble(hard ? 0.7f : 0.4f, 0.1f, hard ? 160 : 90);
    }
}

void P_HapticPickup(player_t *player, int sound)
{
    if (!Local(player))
    {
        return;
    }
    if (sound == sfx_wpnup)
    {
        I_Rumble(0.30f, 0.40f, 120);
    }
    else if (sound == sfx_getpow)
    {
        I_Rumble(0.40f, 0.50f, 220);
    }
    else
    {
        I_Rumble(0.0f, 0.25f, 50);
    }
}
