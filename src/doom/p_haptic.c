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
#include "d_items.h"
#include "deh_misc.h"
#include "info.h"
#include "i_joystick.h"
#include "sounds.h"
#include "p_haptic.h"
#include "r_main.h"

// The player's own controller rumbles: the console player's, or in split
// screen each player at this PC on theirs (bots have none).
static boolean Local(const player_t *player)
{
    const int p = (int) (player - players);

    if (demoplayback || p < 0 || p >= MAXPLAYERS)
    {
        return false;
    }
    if (p == consoleplayer)
    {
        i_rumble_player = 0;
        return true;
    }
    if (p < i_pad_players && r_split_views > 1)
    {
        i_rumble_player = p;
        return true;
    }
    return false;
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

// DualSense adaptive triggers: the right trigger (fire) pushes back by
// weapon.  Effects in the pad's own format, as SDL's test program uses
// them: 0x01 resistance (start position, force), 0x06 vibration
// (frequency, amplitude, start position).

typedef unsigned char effect_t[11];

static const effect_t ready_fx[NUMWEAPONS] =
{
    [wp_fist]         = { 0x05 },               // nothing to pull
    [wp_pistol]       = { 0x01,  70,  50 },
    [wp_shotgun]      = { 0x01,  50, 180 },
    [wp_chaingun]     = { 0x01,  60,  70 },
    [wp_missile]      = { 0x01,  40, 150 },
    [wp_plasma]       = { 0x01,  60,  60 },
    [wp_bfg]          = { 0x01,  20, 255 },
    [wp_chainsaw]     = { 0x06,   8,  40,  0 }, // idling engine
    [wp_supershotgun] = { 0x01,  30, 255 },
};

// While the trigger is held and the gun is firing.
static const effect_t firing_fx[NUMWEAPONS] =
{
    [wp_chaingun]     = { 0x06,  18, 110, 60 },
    [wp_plasma]       = { 0x06,  30,  70, 60 },
    [wp_chainsaw]     = { 0x06,  25, 160,  0 },
};

static boolean HasAmmo(const player_t *player, weapontype_t w)
{
    const ammotype_t ammo = weaponinfo[w].ammo;

    if (ammo == am_noammo)
    {
        return true;
    }
    if (w == wp_bfg)
    {
        return player->ammo[ammo] >= deh_bfg_cells_per_shot;
    }
    if (w == wp_supershotgun)
    {
        return player->ammo[ammo] >= 2;
    }
    return player->ammo[ammo] >= 1;
}

void P_HapticTriggers(void)
{
    const player_t *player = &players[consoleplayer];
    const weapontype_t w = player->readyweapon;
    const pspdef_t *psp = &player->psprites[ps_weapon];
    const unsigned char *right = NULL;

    if (!I_HasAdaptiveTriggers())
    {
        I_SetTriggerEffects(NULL, NULL);
        return;
    }
    if (gamestate == GS_LEVEL && !menuactive && !paused && !demoplayback
     && player->mo != NULL && player->playerstate == PST_LIVE
     && w >= 0 && w < NUMWEAPONS && player->pendingweapon == wp_nochange
     && HasAmmo(player, w))
    {
        right = ready_fx[w];
        if (player->attackdown && psp->state != NULL
         && psp->state != &states[weaponinfo[w].readystate]
         && firing_fx[w][0] != 0)
        {
            right = firing_fx[w];
        }
    }
    I_SetTriggerEffects(right, NULL);
}
