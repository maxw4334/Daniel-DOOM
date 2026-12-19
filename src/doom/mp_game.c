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
//  [Daniel DOOM] Local multiplayer: the Multiplayer menu's settings, the
//  players on this machine (split screen and bots), the score, and the
//  bots themselves.
//
//  Every player is on this machine, so the game runs as a network game
//  without a network: d_loop builds each player's ticcmd every tic
//  (D_BuildLocalTiccmd), the humans' from their controllers and the
//  bots' from B_BuildTiccmd, which looks at the world as it is.
//

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d_loop.h"
#include "doomdef.h"
#include "doomstat.h"
#include "g_game.h"
#include "i_joystick.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"
#include "mp_game.h"
#include "p_local.h"
#include "r_main.h"
#include "r_state.h"
#include "tables.h"

int mp_mode = 1;
int mp_humans = 1;
int mp_bots = 3;
int mp_botskill = 1;
int mp_fraglimit = 20;
int mp_timelimit = 0;
int mp_monsters = 0;
int mp_skill = sk_medium;
int mp_map = 1;             // MAP01 / E1M1 (see MP_MapLump)

static boolean pending;     // MP_StartGame was chosen
static boolean active;      // a local multiplayer game is on
static int humans = 1;      // of the game being played
static int saved_nomonsters;

static int deaths[MAXPLAYERS];

extern gameaction_t gameaction;

void MP_BindVariables(void)
{
    M_BindIntVariable("mp_mode", &mp_mode);
    M_BindIntVariable("mp_humans", &mp_humans);
    M_BindIntVariable("mp_bots", &mp_bots);
    M_BindIntVariable("mp_botskill", &mp_botskill);
    M_BindIntVariable("mp_fraglimit", &mp_fraglimit);
    M_BindIntVariable("mp_timelimit", &mp_timelimit);
    M_BindIntVariable("mp_monsters", &mp_monsters);
    M_BindIntVariable("mp_skill", &mp_skill);
    M_BindIntVariable("mp_map", &mp_map);
}

boolean MP_Active(void)
{
    return active;
}

boolean MP_IsBot(int playernum)
{
    return active && playernum >= humans && playernum < d_local_players;
}

const char *MP_PlayerName(int playernum)
{
    static char name[16];

    if (MP_IsBot(playernum))
    {
        M_snprintf(name, sizeof(name), "Bot %d", playernum - humans + 1);
    }
    else
    {
        M_snprintf(name, sizeof(name), "Player %d", playernum + 1);
    }
    return name;
}

// --- starting a game ---------------------------------------------------------

static void LocalTiccmd(ticcmd_t *cmd, int maketic, int playernum)
{
    if (playernum < humans)
    {
        G_BuildSplitTiccmd(cmd, maketic, playernum);
    }
    else
    {
        G_SetConsistancy(cmd, playernum, maketic);
        B_BuildTiccmd(cmd, playernum);
    }
}

static void Begin(int n_humans, int n_bots)
{
    int total, i;

    n_humans = n_humans < 1 ? 1 : n_humans > 2 ? 2 : n_humans;
    total = n_humans + (n_bots < 0 ? 0 : n_bots);
    if (total > MAXPLAYERS)
    {
        total = MAXPLAYERS;
    }
    humans = n_humans;
    i_pad_players = humans;
    if (total < 2)
    {
        return;
    }
    active = true;
    D_BuildLocalTiccmd = LocalTiccmd;
    D_SetLocalPlayers(total);
    R_SetSplitViews(humans);
    G_ResetSplitPads();
    netgame = true;
    for (i = 0; i < total; i++)
    {
        playeringame[i] = true;
    }
    printf("MP: %d at this PC, %d bot%s, %s\n", humans, total - humans,
           total - humans == 1 ? "" : "s",
           deathmatch == 2 ? "altdeath" : deathmatch ? "deathmatch" : "co-op");
}

static void End(void)
{
    if (!active)
    {
        return;
    }
    active = false;
    humans = 1;
    i_pad_players = 1;
    D_SetLocalPlayers(1);
    R_SetSplitViews(1);
    nomonsters = saved_nomonsters;
    timelimit = 0;
}

void MP_StartGame(void)
{
    const int episode = mp_map / 100, map = mp_map % 100;

    pending = true;
    G_DeferedInitNew(mp_skill, gamemode == commercial ? 1 : episode,
                     map);
}

void MP_SetupNewGame(void)
{
    End();
    if (pending)
    {
        pending = false;
        saved_nomonsters = nomonsters;
        deathmatch = mp_mode;
        nomonsters = deathmatch && !mp_monsters;
        timelimit = deathmatch ? mp_timelimit : 0;
        Begin(mp_humans, mp_bots);
        if (!active)
        {
            // one player alone: an ordinary game with these rules
            deathmatch = 0;
            nomonsters = saved_nomonsters;
            timelimit = 0;
        }
    }
    MP_ResetScores();
}

void MP_CommandLine(void)
{
    int bots = 0, i;

    //!
    // @category net
    // @arg <n>
    //
    // Play against n bots (1 to 3), or with them in co-op.
    //
    i = M_CheckParmWithArgs("-bots", 1);
    if (i > 0)
    {
        bots = atoi(myargv[i + 1]);
    }
    if (M_ParmExists("-splitscreen") || bots > 0)
    {
        saved_nomonsters = nomonsters;
        Begin(M_ParmExists("-splitscreen") ? 2 : 1, bots);
    }
}

// --- the score ---------------------------------------------------------------

void MP_ResetScores(void)
{
    memset(deaths, 0, sizeof(deaths));
}

void MP_PlayerKilled(int victim, int killer)
{
    if (victim >= 0 && victim < MAXPLAYERS)
    {
        deaths[victim]++;
    }
    (void) killer;
}

int MP_Frags(int playernum)
{
    const player_t *p = &players[playernum];
    int i, frags = 0;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        frags += i == playernum ? -p->frags[i] : p->frags[i];
    }
    return frags;
}

int MP_Deaths(int playernum)
{
    return deaths[playernum];
}

int MP_Suicides(int playernum)
{
    return players[playernum].frags[playernum];
}

// Deathmatch: by frags; co-op: by monsters killed.
static int Score(int playernum)
{
    return deathmatch ? MP_Frags(playernum) : players[playernum].killcount;
}

int MP_Rank(int playernum)
{
    int i, rank = 1;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (i != playernum && playeringame[i] && Score(i) > Score(playernum))
        {
            rank++;
        }
    }
    return rank;
}

void MP_Ticker(void)
{
    int i;

    if (!deathmatch || mp_fraglimit <= 0 || gamestate != GS_LEVEL
     || gameaction != ga_nothing)
    {
        return;
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i] && MP_Frags(i) >= mp_fraglimit)
        {
            G_ExitLevel();
            return;
        }
    }
}

// --- the bots ------------------------------------------------------------------
//
// A bot sees what its player could see (P_CheckSight), and:
//  - with an enemy in sight, turns to it at a speed and with an error set
//    by its skill, fires when lined up, strafes, and keeps a distance that
//    suits its weapon;
//  - else goes for the most wanted item in sight (better weapons, health
//    when hurt, armour, ammo for what it holds);
//  - else heads for where it last saw an enemy, or roams;
//  - when it stops moving, presses use (doors, lifts, switches) and turns;
//  - steps back from floors that hurt;
//  - picks its best weapon for the distance; respawns when dead.

typedef struct
{
    int strafe_dir, strafe_until;
    int reaction;           // tics before it may fire at a new enemy
    mobj_t *enemy;
    fixed_t last_x, last_y;
    int last_seen;          // leveltime
    boolean have_last;
    fixed_t prev_x, prev_y;
    int stuck;
    angle_t roam;
    int roam_until;
    int weapon_check;
    int use_wait;
} bot_t;

static bot_t bots[MAXPLAYERS];

static const struct
{
    int turn;               // most turning per tic, in BAMs >> 16
    int aim_error;          // degrees of error at the start
    int reaction;           // tics before firing at a new enemy
    int fire_cone;          // degrees off the target it fires within
} skills[4] = {
    {  700, 10, 30, 14},
    { 1100,  6, 18, 10},
    { 1600,  3, 10,  7},
    { 2400,  1,  4,  5},
};

static int Rand(int n)
{
    return n > 0 ? rand() % n : 0;
}

void B_LevelStart(void)
{
    memset(bots, 0, sizeof(bots));
}

static boolean Hostile(const player_t *self, const mobj_t *mo)
{
    if (mo == NULL || mo->health <= 0 || mo == self->mo
     || !(mo->flags & MF_SHOOTABLE))
    {
        return false;
    }
    if (mo->player != NULL)
    {
        return deathmatch != 0;
    }
    return (mo->flags & MF_COUNTKILL) != 0;
}

// The nearest enemy it can see: another player in deathmatch, monsters.
static mobj_t *FindEnemy(player_t *self)
{
    mobj_t *best = NULL;
    fixed_t best_dist = INT_MAX;
    thinker_t *th;
    int i;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        mobj_t *mo = players[i].mo;

        if (playeringame[i] && Hostile(self, mo)
         && P_CheckSight(self->mo, mo))
        {
            const fixed_t d = P_AproxDistance(mo->x - self->mo->x,
                                              mo->y - self->mo->y);
            if (d < best_dist)
            {
                best = mo;
                best_dist = d;
            }
        }
    }
    if (nomonsters)
    {
        return best;
    }
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *mo;
        fixed_t d;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        mo = (mobj_t *) th;
        if (mo->player != NULL || !Hostile(self, mo))
        {
            continue;
        }
        d = P_AproxDistance(mo->x - self->mo->x, mo->y - self->mo->y);
        // a player in sight comes first unless a monster is much closer
        if (d < best_dist / 2 && d < 1500 * FRACUNIT
         && P_CheckSight(self->mo, mo))
        {
            best = mo;
            best_dist = d * 2;
        }
    }
    return best;
}

// How much it wants an item, 0 not at all.
static int Want(const player_t *p, const mobj_t *mo)
{
    switch (mo->sprite)
    {
        case SPR_BFUG: return p->weaponowned[wp_bfg] ? 0 : 90;
        case SPR_PLAS: return p->weaponowned[wp_plasma] ? 20 : 80;
        case SPR_SGN2: return p->weaponowned[wp_supershotgun] ? 20 : 85;
        case SPR_LAUN: return p->weaponowned[wp_missile] ? 20 : 70;
        case SPR_MGUN: return p->weaponowned[wp_chaingun] ? 20 : 60;
        case SPR_SHOT: return p->weaponowned[wp_shotgun] ? 15 : 55;
        case SPR_CSAW: return p->weaponowned[wp_chainsaw] ? 0 : 25;
        case SPR_MEGA: case SPR_SOUL:
            return p->health < 200 ? 95 : 0;
        case SPR_MEDI: return p->health < 100 ? 40 + (100 - p->health) / 2 : 0;
        case SPR_STIM: return p->health < 100 ? 25 + (100 - p->health) / 3 : 0;
        case SPR_BON1: return p->health < 200 ? 8 : 0;
        case SPR_ARM2: return p->armorpoints < 200 ? 60 : 0;
        case SPR_ARM1: return p->armorpoints < 100 ? 45 : 0;
        case SPR_BON2: return p->armorpoints < 200 ? 6 : 0;
        case SPR_PINV: case SPR_PSTR: case SPR_PINS: return 70;
        case SPR_CLIP: case SPR_AMMO:
            return p->ammo[am_clip] < p->maxammo[am_clip] ? 15 : 0;
        case SPR_SHEL: case SPR_SBOX:
            return p->ammo[am_shell] < p->maxammo[am_shell] ? 20 : 0;
        case SPR_ROCK: case SPR_BROK:
            return p->ammo[am_misl] < p->maxammo[am_misl] ? 20 : 0;
        case SPR_CELL: case SPR_CELP:
            return p->ammo[am_cell] < p->maxammo[am_cell] ? 20 : 0;
        case SPR_BPAK: return 30;
        default: return 0;
    }
}

static mobj_t *FindItem(player_t *self)
{
    mobj_t *best = NULL;
    int best_score = 0;
    thinker_t *th;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *mo;
        fixed_t d;
        int want, score;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        mo = (mobj_t *) th;
        if (!(mo->flags & MF_SPECIAL) || (want = Want(self, mo)) == 0)
        {
            continue;
        }
        d = P_AproxDistance(mo->x - self->mo->x, mo->y - self->mo->y)
            >> FRACBITS;
        if (d > 1500)
        {
            continue;
        }
        score = want * 1000 / (d + 200);
        if (score > best_score && abs(mo->z - self->mo->z) < 128 * FRACUNIT
         && P_CheckSight(self->mo, mo))
        {
            best = mo;
            best_score = score;
        }
    }
    return best;
}

static boolean HasAmmo(const player_t *p, weapontype_t w, int need)
{
    const ammotype_t a = weaponinfo[w].ammo;

    return p->weaponowned[w] && (a == am_noammo || p->ammo[a] >= need);
}

static weapontype_t BestWeapon(const player_t *p, fixed_t dist)
{
    const int d = dist >> FRACBITS;

    if (HasAmmo(p, wp_bfg, 40) && d > 192) return wp_bfg;
    if (HasAmmo(p, wp_supershotgun, 2) && d < 400) return wp_supershotgun;
    if (HasAmmo(p, wp_plasma, 1)) return wp_plasma;
    if (HasAmmo(p, wp_missile, 1) && d > 300) return wp_missile;
    if (HasAmmo(p, wp_chaingun, 1)) return wp_chaingun;
    if (HasAmmo(p, wp_supershotgun, 2)) return wp_supershotgun;
    if (HasAmmo(p, wp_shotgun, 1)) return wp_shotgun;
    if (HasAmmo(p, wp_pistol, 1) && d > 96) return wp_pistol;
    if (p->weaponowned[wp_chainsaw]) return wp_chainsaw;
    return HasAmmo(p, wp_pistol, 1) ? wp_pistol : wp_fist;
}

// The ticcmd's weapon number for a weapon (the super shotgun and the
// chainsaw share slots).
static int WeaponSlot(weapontype_t w)
{
    return w == wp_supershotgun ? wp_shotgun : w == wp_chainsaw ? wp_fist : w;
}

static boolean HurtingFloor(const sector_t *s)
{
    switch (s->special)
    {
        case 4: case 5: case 7: case 11: case 16:
            return true;
        default:
            return false;
    }
}

// Turn toward an angle, no faster than the skill allows.
static void TurnTo(ticcmd_t *cmd, const player_t *p, angle_t want, int max)
{
    int delta = (int) ((want - p->mo->angle) >> 16);

    delta = (short) delta;
    if (delta > max) delta = max;
    if (delta < -max) delta = -max;
    cmd->angleturn += delta;
}

static int AngleOff(const player_t *p, angle_t want)
{
    const int delta = (short) ((want - p->mo->angle) >> 16);

    return abs(delta) * 360 / 65536;
}

void B_BuildTiccmd(ticcmd_t *cmd, int playernum)
{
    player_t *const p = &players[playernum];
    bot_t *const b = &bots[playernum];
    const int skill = mp_botskill < 0 ? 0 : mp_botskill > 3 ? 3 : mp_botskill;
    mobj_t *const mo = p->mo;
    mobj_t *enemy, *item;
    fixed_t goal_x = 0, goal_y = 0;
    boolean have_goal = false;
    int forward = 0, side = 0;

    if (gamestate != GS_LEVEL || mo == NULL || paused || menuactive)
    {
        return;
    }

    // dead: respawn after a moment
    if (p->playerstate == PST_DEAD)
    {
        if (++b->use_wait > 35 + Rand(35))
        {
            cmd->buttons |= BT_USE;
            b->use_wait = 0;
        }
        b->enemy = NULL;
        return;
    }

    enemy = FindEnemy(p);
    if (enemy != b->enemy)
    {
        b->reaction = skills[skill].reaction + Rand(skills[skill].reaction);
        b->enemy = enemy;
    }

    if (enemy != NULL)
    {
        const fixed_t dist = P_AproxDistance(enemy->x - mo->x, enemy->y - mo->y);
        const int err = skills[skill].aim_error;
        angle_t aim = R_PointToAngle2(mo->x, mo->y, enemy->x, enemy->y);
        const weapontype_t w = BestWeapon(p, dist);
        const boolean melee = w == wp_fist || w == wp_chainsaw;

        // aim, with an error that shrinks as it keeps the enemy in sight
        if (err > 0)
        {
            aim += (angle_t) ((Rand(2 * err + 1) - err) * (ANG1 / 2)
                              * (b->reaction > 0 ? 2 : 1));
        }
        TurnTo(cmd, p, aim, skills[skill].turn);

        b->last_x = enemy->x;
        b->last_y = enemy->y;
        b->last_seen = leveltime;
        b->have_last = true;

        if (b->reaction > 0)
        {
            b->reaction--;
        }
        else if (AngleOff(p, aim) <= skills[skill].fire_cone)
        {
            cmd->buttons |= BT_ATTACK;
        }

        // keep a distance that suits the weapon, and strafe
        if (melee || dist > 600 * FRACUNIT)
        {
            forward = forwardmove[1];
        }
        else if (dist < 200 * FRACUNIT && w == wp_missile)
        {
            forward = -forwardmove[1];
        }
        if (leveltime >= b->strafe_until)
        {
            b->strafe_dir = Rand(3) - 1;
            b->strafe_until = leveltime + 20 + Rand(40);
        }
        side = b->strafe_dir * sidemove[1];

        // back off when badly hurt and the enemy is not
        if (p->health < 30 && enemy->health > 50 && !melee)
        {
            forward = -forwardmove[1];
        }
        if (p->readyweapon != w && p->pendingweapon == wp_nochange
         && leveltime >= b->weapon_check)
        {
            cmd->buttons |= BT_CHANGE | (WeaponSlot(w) << BT_WEAPONSHIFT);
            b->weapon_check = leveltime + 20;
        }
    }
    else
    {
        item = FindItem(p);
        if (item != NULL)
        {
            goal_x = item->x;
            goal_y = item->y;
            have_goal = true;
        }
        else if (b->have_last && leveltime - b->last_seen < 10 * TICRATE)
        {
            goal_x = b->last_x;
            goal_y = b->last_y;
            have_goal = P_AproxDistance(goal_x - mo->x, goal_y - mo->y)
                        > 64 * FRACUNIT;
            if (!have_goal)
            {
                b->have_last = false;
            }
        }

        if (have_goal)
        {
            const angle_t want = R_PointToAngle2(mo->x, mo->y, goal_x, goal_y);

            TurnTo(cmd, p, want, skills[skill].turn);
            if (AngleOff(p, want) < 60)
            {
                forward = forwardmove[1];
            }
        }
        else
        {
            // roam: keep a heading, change it now and then
            if (leveltime >= b->roam_until)
            {
                b->roam = mo->angle + (angle_t) (Rand(120) - 60) * ANG1;
                b->roam_until = leveltime + 70 + Rand(140);
            }
            TurnTo(cmd, p, b->roam, skills[skill].turn / 2);
            forward = forwardmove[1];
        }

        // the best weapon for an unknown distance
        if (leveltime >= b->weapon_check)
        {
            const weapontype_t w = BestWeapon(p, 512 * FRACUNIT);

            if (p->readyweapon != w && p->pendingweapon == wp_nochange)
            {
                cmd->buttons |= BT_CHANGE | (WeaponSlot(w) << BT_WEAPONSHIFT);
            }
            b->weapon_check = leveltime + 35;
        }
    }

    // a floor that hurts ahead: turn away
    if (forward > 0)
    {
        const fixed_t ax = mo->x + FixedMul(96 * FRACUNIT,
                                            finecosine[mo->angle >> ANGLETOFINESHIFT]);
        const fixed_t ay = mo->y + FixedMul(96 * FRACUNIT,
                                            finesine[mo->angle >> ANGLETOFINESHIFT]);
        const sector_t *ahead = R_PointInSubsector(ax, ay)->sector;

        if (HurtingFloor(ahead) && !HurtingFloor(mo->subsector->sector)
         && ahead->floorheight <= mo->z)
        {
            forward = 0;
            b->roam = mo->angle + ANG180;
            b->roam_until = leveltime + 35;
        }
    }

    // stuck: open what is in front, then turn
    if (forward != 0
     && P_AproxDistance(mo->x - b->prev_x, mo->y - b->prev_y) < 2 * FRACUNIT)
    {
        if (++b->stuck > 8)
        {
            cmd->buttons |= BT_USE;
        }
        if (b->stuck > 30)
        {
            b->roam = mo->angle + ANG90 + (angle_t) Rand(180) * ANG1;
            b->roam_until = leveltime + 50;
            b->have_last = false;
            b->stuck = 0;
        }
    }
    else
    {
        b->stuck = 0;
    }
    b->prev_x = mo->x;
    b->prev_y = mo->y;

    // look level: Doom's autoaim finds the height
    if (p->lookdir != 0)
    {
        cmd->lookfly = TOCENTER;
    }

    cmd->forwardmove += forward;
    cmd->sidemove += side;
}
