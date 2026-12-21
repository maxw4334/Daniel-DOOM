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

#include "d_launch.h"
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
#include "r_draw.h"
#include "s_sound.h"
#include "r_main.h"
#include "r_state.h"
#include "tables.h"

mp_player_t mp_player[MAXHUMANS];

int mp_mode = 1;
int mp_humans = 1;
int mp_bots = 3;
int mp_botskill = 1;
int mp_fraglimit = 20;
int mp_timelimit = 0;
int mp_monsters = 0;
int mp_skill = sk_medium;
int mp_map = 1;
char *mp_address = "";
int mp_friendlyfire = 0;
int mp_teamsplit = 0;
int mp_splitlayout = 0;     // two players: 0 top and bottom, 1 side by side      // the last address joined by hand             // MAP01 / E1M1 (see MP_MapLump)

static void CompanionTicker(void);

static boolean pending;     // MP_StartGame was chosen
static boolean active;      // a local multiplayer game is on
static int humans = 1;      // of the game being played
static int saved_nomonsters;

static int deaths[MAXPLAYERS];

static boolean teams;       // a team game is on
static int team_of[MAXPLAYERS];     // 0 red, 1 blue
static boolean net_friendlyfire = true;

extern gameaction_t gameaction;

void MP_BindVariables(void)
{
    int i;

    for (i = 1; i < MAXHUMANS; i++)
    {
        char name[24];

#define BIND(field) \
        M_snprintf(name, sizeof(name), "mp_" #field "%d", i + 1); \
        M_BindIntVariable(name, &mp_player[i].field)
        BIND(turn);
        BIND(look);
        BIND(invert);
        BIND(fov);
        BIND(crosshair);
#undef BIND
    }
    M_BindIntVariable("mp_mode", &mp_mode);
    M_BindIntVariable("mp_humans", &mp_humans);
    M_BindIntVariable("mp_bots", &mp_bots);
    M_BindIntVariable("mp_botskill", &mp_botskill);
    M_BindIntVariable("mp_fraglimit", &mp_fraglimit);
    M_BindIntVariable("mp_timelimit", &mp_timelimit);
    M_BindIntVariable("mp_monsters", &mp_monsters);
    M_BindIntVariable("mp_skill", &mp_skill);
    M_BindIntVariable("mp_map", &mp_map);
    M_BindStringVariable("mp_address", &mp_address);
    M_BindIntVariable("mp_splitlayout", &mp_splitlayout);
    M_BindIntVariable("mp_friendlyfire", &mp_friendlyfire);
    M_BindIntVariable("mp_teamsplit", &mp_teamsplit);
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

// --- teams -------------------------------------------------------------------

boolean MP_Teams(void)
{
    return teams && netgame && deathmatch && !demoplayback;
}

int MP_Team(int playernum)
{
    return team_of[playernum];
}

const char *MP_TeamName(int team)
{
    return team ? "Blue" : "Red";
}

boolean MP_Allies(int a, int b)
{
    return a == b || !deathmatch || (MP_Teams() && team_of[a] == team_of[b]);
}

boolean MP_FriendlyFire(void)
{
    return demoplayback || !netgame
        || (active ? mp_friendlyfire != 0 : net_friendlyfire);
}

int MP_ColorIndex(int playernum)
{
    // the fourth player's red (brighter in a team game) and the fifth's blue
    return MP_Teams() ? 3 + team_of[playernum] : playernum;
}

static void SetTeams(boolean on)
{
    teams = on;
    if (translationtables != NULL)
    {
        R_InitTranslationTables();
    }
}

// Two even teams: the players at this PC together (or in turn), then the
// bots wherever there are fewer.
static void PickTeams(int n_humans, int total)
{
    int count[2] = {0, 0}, i;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (i < n_humans && i < total)
        {
            team_of[i] = mp_teamsplit ? i & 1 : 0;
        }
        else
        {
            team_of[i] = count[1] < count[0];
        }
        count[team_of[i]]++;
    }
}

// a LAN game's rules, from the host: players in turn red and blue
void MP_SetNetTeams(int flags)
{
    int i;

    if (active)
    {
        return;     // split screen or bots: Begin has set them
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        team_of[i] = i & 1;
    }
    net_friendlyfire = (flags & 2) != 0;
    SetTeams((flags & 1) != 0);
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

    n_humans = n_humans < 1 ? 1 : n_humans > MAXHUMANS ? MAXHUMANS : n_humans;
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
    R_SetSplitLayout(mp_splitlayout);
    R_SetSplitViews(humans);
    G_ResetSplitPads();
    PickTeams(humans, total);
    netgame = true;
    for (i = 0; i < total; i++)
    {
        playeringame[i] = true;
    }
    printf("MP: %d at this PC, %d bot%s, %s\n", humans, total - humans,
           total - humans == 1 ? "" : "s",
           deathmatch == 2 ? "altdeath" : deathmatch ? "deathmatch" : "co-op");
    if (teams)
    {
        for (i = 0; i < total; i++)
        {
            printf("  %s: %s\n", MP_PlayerName(i), MP_TeamName(team_of[i]));
        }
    }
}

static void End(void)
{
    if (!active)
    {
        return;
    }
    active = false;
    SetTeams(false);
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
        deathmatch = mp_mode == 0 ? 0 : (mp_mode & 1) ? 1 : 2;
        SetTeams(mp_mode >= 3);
        nomonsters = deathmatch && !mp_monsters;
        timelimit = deathmatch ? mp_timelimit : 0;
        Begin(mp_humans, mp_bots);
        if (!active)
        {
            // one player alone: an ordinary game with these rules
            SetTeams(false);
            deathmatch = 0;
            nomonsters = saved_nomonsters;
            timelimit = 0;
        }
    }
    MP_ResetScores();
}

// --- LAN ------------------------------------------------------------------------
//
// A network game is set up when the program starts, so hosting and
// joining start it again with Chocolate Doom's network options.

void MP_HostLAN(void)
{
    static char skill[4], map[8], timer[8];
    const char *args[16];
    int n = 0;

    args[n++] = "-server";
    args[n++] = "-privateserver";
    if (mp_mode == 1 || mp_mode == 3)
    {
        args[n++] = "-deathmatch";
    }
    else if (mp_mode == 2 || mp_mode == 4)
    {
        args[n++] = "-altdeath";
    }
    if (mp_mode >= 3)
    {
        args[n++] = "-teams";
    }
    M_snprintf(skill, sizeof(skill), "%d", mp_skill + 1);
    args[n++] = "-skill";
    args[n++] = skill;
    args[n++] = "-warp";
    if (gamemode == commercial)
    {
        M_snprintf(map, sizeof(map), "%d", mp_map % 100);
        args[n++] = map;
    }
    else
    {
        static char episode[4];

        M_snprintf(episode, sizeof(episode), "%d", mp_map / 100);
        M_snprintf(map, sizeof(map), "%d", mp_map % 100);
        args[n++] = episode;
        args[n++] = map;
    }
    if (mp_mode != 0 && !mp_monsters)
    {
        args[n++] = "-nomonsters";
    }
    if (mp_mode != 0 && mp_timelimit > 0)
    {
        M_snprintf(timer, sizeof(timer), "%d", mp_timelimit);
        args[n++] = "-timer";
        args[n++] = timer;
    }
    D_RelaunchWith(args, n);
}

void MP_JoinAddress(const char *address)
{
    static char addr[64];
    const char *args[2];

    M_StringCopy(addr, address, sizeof(addr));
    mp_address = M_StringDuplicate(addr);
    M_SaveDefaults();
    args[0] = "-connect";
    args[1] = addr;
    D_RelaunchWith(args, 2);
}

void MP_JoinLAN(void)
{
    static const char *args[] = {"-autojoin"};

    D_RelaunchWith(args, 1);
}

// --- saved games ---------------------------------------------------------------

static boolean load_seen;
static int load_humans, load_bots, load_mode, load_layout, load_teams;

boolean MP_SaveInfo(int *humans_, int *bots, int *mode, int *layout,
                    int *team_bits)
{
    if (!active)
    {
        return false;
    }
    *humans_ = humans;
    *bots = d_local_players - humans;
    *mode = deathmatch;
    *layout = mp_splitlayout;
    // bit 8: a team game; bits 0 to 7: who is blue
    *team_bits = 0;
    if (teams)
    {
        int i;

        *team_bits = 0x100;
        for (i = 0; i < MAXPLAYERS; i++)
        {
            *team_bits |= team_of[i] << i;
        }
    }
    return true;
}

void MP_BeginLoad(void)
{
    MP_ResetScores();
    load_seen = false;
}

void MP_SetLoadInfo(int humans_, int bots, int mode, int layout,
                    int team_bits)
{
    load_seen = true;
    load_humans = humans_;
    load_bots = bots;
    load_mode = mode;
    load_layout = layout;
    load_teams = team_bits;
}

void MP_FinishLoad(void)
{
    int i;

    End();
    if (load_seen)
    {
        saved_nomonsters = nomonsters;
        deathmatch = load_mode;
        mp_splitlayout = load_layout;
        SetTeams((load_teams & 0x100) != 0);
        Begin(load_humans, load_bots);
        for (i = 0; teams && i < MAXPLAYERS; i++)
        {
            team_of[i] = (load_teams >> i) & 1;
        }
    }
}

void MP_CommandLine(void)
{
    int bots = 0, i;

    //!
    // @category net
    // @arg <n>
    //
    // Play against n bots (1 to 7), or with them in co-op.
    //
    i = M_CheckParmWithArgs("-bots", 1);
    if (i > 0)
    {
        bots = atoi(myargv[i + 1]);
    }
    //!
    // @category net
    // @arg [<n>]
    //
    // Split screen: n players (2 to 4, 2 if left out) on this PC, players
    // 2 to 4 on controllers.
    //
    i = M_CheckParm("-splitscreen");
    if (i > 0 || bots > 0)
    {
        int humans = 1;

        if (i > 0)
        {
            humans = 2;
            if (i + 1 < myargc && myargv[i + 1][0] >= '2' && myargv[i + 1][0] <= '4')
            {
                humans = myargv[i + 1][0] - '0';
            }
        }
        saved_nomonsters = nomonsters;
        SetTeams(deathmatch && M_ParmExists("-teams"));
        Begin(humans, bots);
    }
}

// --- the score ---------------------------------------------------------------

mp_totals_t mp_totals[MAXPLAYERS];
mp_totals_t mp_totals_max;
int mp_totals_levels;

void MP_ResetScores(void)
{
    memset(deaths, 0, sizeof(deaths));
    memset(mp_totals, 0, sizeof(mp_totals));
    memset(&mp_totals_max, 0, sizeof(mp_totals_max));
    mp_totals_levels = 0;
}

// The table counts a level's deaths, like its frags.
void MP_LevelStart(void)
{
    memset(deaths, 0, sizeof(deaths));
}

void MP_LevelDone(void)
{
    int i;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i])
        {
            mp_totals[i].kills += players[i].killcount;
            mp_totals[i].items += players[i].itemcount;
            mp_totals[i].secrets += players[i].secretcount;
            mp_totals[i].deaths += deaths[i];
            mp_totals[i].frags += MP_Frags(i);
        }
    }
    mp_totals_max.kills += totalkills;
    mp_totals_max.items += totalitems;
    mp_totals_max.secrets += totalsecret;
    mp_totals_levels++;
}

void MP_GetDeaths(int *out)
{
    memcpy(out, deaths, sizeof(deaths));
}

void MP_SetDeaths(const int *in)
{
    memcpy(deaths, in, sizeof(deaths));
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
        // oneself and team mates count against
        frags += i == playernum || (MP_Teams() && MP_Allies(i, playernum))
                 ? -p->frags[i] : p->frags[i];
    }
    return frags;
}

int MP_TeamFrags(int team)
{
    int i, frags = 0;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i] && team_of[i] == team)
        {
            frags += MP_Frags(i);
        }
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

// the host's frag limit in a LAN game (every machine must use the same)
static int net_fraglimit;

void MP_SetNetFragLimit(int limit)
{
    net_fraglimit = limit;
}

int MP_FragLimit(void)
{
    return active ? mp_fraglimit : netgame ? net_fraglimit : 0;
}

void MP_Ticker(void)
{
    int i;
    const int limit = MP_FragLimit();

    if (active && !deathmatch && gamestate == GS_LEVEL && !paused)
    {
        CompanionTicker();
    }
    if (!deathmatch || limit <= 0 || gamestate != GS_LEVEL
     || gameaction != ga_nothing)
    {
        return;
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i]
         && (MP_Teams() ? MP_TeamFrags(team_of[i]) : MP_Frags(i)) >= limit)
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
    int next_sector;    // -1: none
    line_t *via;
} navstep_t;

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
    boolean have_goal;
    fixed_t goal_x, goal_y;
    int replan;
    navstep_t step;
    int step_from, step_time;
    mobj_t *goal_mo;            // the item or player it is going for
    // personality: how it fights (set per bot at the level's start)
    int aggression;             // 0 keeps its distance, 2 charges
    int accuracy;               // percent of the skill's aim error
    int quickness;              // percent of the skill's reaction time
    int dodge_dir, dodge_until; // strafing away from a missile
    mobj_t *avoid;              // a goal it could not reach, for a while
    int avoid_until;
    int lost;                   // co-op: how long it has been away from the people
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

static void NavReset(void);

void B_LevelStart(void)
{
    int i;

    memset(bots, 0, sizeof(bots));
    // each bot its own character, the same each time: Bot 1 balanced,
    // Bot 2 aggressive and less accurate, Bot 3 careful and sharp-eyed
    for (i = 0; i < MAXPLAYERS; i++)
    {
        static const int aggression[4] = {1, 2, 0, 1};
        static const int accuracy[4] = {100, 140, 70, 90};
        static const int quickness[4] = {100, 80, 120, 100};
        const int k = i % 4;

        bots[i].aggression = aggression[k];
        bots[i].accuracy = accuracy[k];
        bots[i].quickness = quickness[k];
    }
    NavReset();             // the map is read at the first bot tic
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
        return !MP_Allies(self - players, mo->player - players);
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

// --- the bots' map: routes over sectors ----------------------------------------
//
// Sectors are the places, two-sided lines the ways between them.  A way
// is open when the step up is one a player can climb (24) and the gap
// between floor and ceiling fits a player (56); a door (a sector with a
// door line a player opens with use) and a lift (a sector a lift line
// lowers) are open too, the bot pressing use on them.  Teleport lines
// lead to the sector of their destination.  Routes are the cheapest by
// distance (Dijkstra), floors that hurt counting four times.

#define NAV_MAXPATH 96


static byte *nav_flags;         // per sector
static int *nav_tele_dest;      // per line: destination sector, or -1
static int nav_numsectors;
static int *nav_dist, *nav_prev;
static line_t **nav_prevline;
static byte *nav_done;

#define NAV_DOOR 1
#define NAV_LIFT 2

static boolean IsDoorSpecial(int s)
{
    switch (s)
    {
        case 1: case 26: case 27: case 28: case 31: case 32: case 33:
        case 34: case 117: case 118:
            return true;
        default:
            return false;
    }
}

static boolean IsLiftSpecial(int s)
{
    switch (s)
    {
        case 10: case 21: case 62: case 88: case 120: case 121: case 122:
        case 123:
            return true;
        default:
            return false;
    }
}

static boolean IsTeleportSpecial(int s)
{
    return s == 39 || s == 97;
}

static int SectorIndex(const sector_t *s)
{
    return (int) (s - sectors);
}

static void NavReset(void)
{
    nav_numsectors = -1;
}

static void NavLevelStart(void)
{
    thinker_t *th;
    int i;

    free(nav_flags);
    free(nav_tele_dest);
    free(nav_dist);
    free(nav_prev);
    free(nav_prevline);
    free(nav_done);
    nav_numsectors = numsectors;
    nav_flags = calloc(numsectors + 1, 1);
    nav_dist = malloc((numsectors + 1) * sizeof(int));
    nav_prev = malloc((numsectors + 1) * sizeof(int));
    nav_prevline = malloc((numsectors + 1) * sizeof(line_t *));
    nav_done = malloc(numsectors + 1);
    nav_tele_dest = malloc((numlines + 1) * sizeof(int));

    for (i = 0; i < numlines; i++)
    {
        line_t *l = &lines[i];
        int k;

        nav_tele_dest[i] = -1;
        if (IsDoorSpecial(l->special) && l->backsector != NULL)
        {
            nav_flags[SectorIndex(l->backsector)] |= NAV_DOOR;
        }
        if (IsLiftSpecial(l->special) && l->tag != 0)
        {
            for (k = 0; k < numsectors; k++)
            {
                if (sectors[k].tag == l->tag)
                {
                    nav_flags[k] |= NAV_LIFT;
                }
            }
        }
        if (IsTeleportSpecial(l->special))
        {
            for (th = thinkercap.next; th != &thinkercap; th = th->next)
            {
                mobj_t *m;

                if (th->function.acp1 != (actionf_p1) P_MobjThinker)
                {
                    continue;
                }
                m = (mobj_t *) th;
                if (m->type == MT_TELEPORTMAN
                 && m->subsector->sector->tag == l->tag)
                {
                    nav_tele_dest[i] = SectorIndex(m->subsector->sector);
                    break;
                }
            }
        }
    }
}

// The cost of going from sector a into b through line l, or -1.
static int WayCost(const sector_t *a, const sector_t *b, const line_t *l)
{
    const int ia = SectorIndex(a), ib = SectorIndex(b);
    const boolean lift = (nav_flags[ia] | nav_flags[ib]) & NAV_LIFT;
    const boolean door = nav_flags[ib] & NAV_DOOR;
    const fixed_t floor = MAX(a->floorheight, b->floorheight);
    const fixed_t ceil = MIN(a->ceilingheight, b->ceilingheight);
    int cost;

    if (l->flags & ML_BLOCKING)
    {
        return -1;
    }
    // walk-over lines that stop crushers and perpetual lifts: routes go
    // around them, as a player who wants the machine running would
    switch (l->special)
    {
        case 54: case 57: case 74: case 89:
            return -1;
        default:
            break;
    }
    if (b->floorheight - a->floorheight > 24 * FRACUNIT && !lift)
    {
        return -1;
    }
    if (ceil - floor < 56 * FRACUNIT && !door && !lift)
    {
        return -1;
    }
    cost = P_AproxDistance(b->soundorg.x - a->soundorg.x,
                           b->soundorg.y - a->soundorg.y) >> FRACBITS;
    cost += 16;
    if (HurtingFloor(b))
    {
        cost = cost * 4 + 256;
    }
    if (door || lift)
    {
        cost += 64;
    }
    return cost;
}

// The route from sector `from` to `to`: the first step's sector and line.
static boolean NavPlan(int from, int to, navstep_t *first, int *length)
{
    int i, n;

    if (nav_flags == NULL || nav_numsectors != numsectors
     || from < 0 || to < 0 || from >= numsectors || to >= numsectors)
    {
        return false;
    }
    for (i = 0; i < numsectors; i++)
    {
        nav_dist[i] = INT_MAX;
        nav_prev[i] = -1;
        nav_prevline[i] = NULL;
        nav_done[i] = 0;
    }
    nav_dist[from] = 0;
    for (n = 0; n < numsectors; n++)
    {
        int cur = -1, best = INT_MAX;
        sector_t *s;

        for (i = 0; i < numsectors; i++)
        {
            if (!nav_done[i] && nav_dist[i] < best)
            {
                best = nav_dist[i];
                cur = i;
            }
        }
        if (cur < 0 || cur == to)
        {
            break;
        }
        nav_done[cur] = 1;
        s = &sectors[cur];
        for (i = 0; i < s->linecount; i++)
        {
            line_t *l = s->lines[i];
            const int li = (int) (l - lines);
            sector_t *other;
            int c, o;

            // a teleport line, crossed from its front
            if (nav_tele_dest[li] >= 0 && l->frontsector == s)
            {
                o = nav_tele_dest[li];
                c = 64;
                if (!nav_done[o] && best + c < nav_dist[o])
                {
                    nav_dist[o] = best + c;
                    nav_prev[o] = cur;
                    nav_prevline[o] = l;
                }
                continue;
            }
            if (l->backsector == NULL)
            {
                continue;
            }
            other = l->frontsector == s ? l->backsector : l->frontsector;
            o = SectorIndex(other);
            if (o == cur || nav_done[o] || (c = WayCost(s, other, l)) < 0)
            {
                continue;
            }
            if (best + c < nav_dist[o])
            {
                nav_dist[o] = best + c;
                nav_prev[o] = cur;
                nav_prevline[o] = l;
            }
        }
    }
    if (nav_dist[to] == INT_MAX)
    {
        return false;
    }
    // walk back to the step after `from`
    n = 0;
    for (i = to; nav_prev[i] != from && nav_prev[i] >= 0; i = nav_prev[i])
    {
        if (++n > numsectors)
        {
            return false;
        }
    }
    if (to == from)
    {
        first->next_sector = -1;
        first->via = NULL;
    }
    else
    {
        first->next_sector = i;
        first->via = nav_prevline[i];
    }
    *length = nav_dist[to];
    return true;
}

// A point just past line l, going from sector `from` into the other side.
static void PastLine(const line_t *l, const sector_t *from, fixed_t *x, fixed_t *y)
{
    const fixed_t mx = l->v1->x + l->dx / 2, my = l->v1->y + l->dy / 2;
    const fixed_t len = P_AproxDistance(l->dx, l->dy);
    fixed_t nx = -l->dy, ny = l->dx;      // to the back side

    if (len > 0)
    {
        nx = FixedDiv(nx, len);
        ny = FixedDiv(ny, len);
    }
    if (l->frontsector != from)
    {
        nx = -nx;
        ny = -ny;
    }
    *x = mx + nx * 40;
    *y = my + ny * 40;
}

// Co-op: bots keep to what lies near the people, and leave them the rare
// things and, unless hurt, the health.
static boolean CompanionMayTake(const player_t *p, const mobj_t *m)
{
    int i;

    switch (m->sprite)
    {
        case SPR_MEGA: case SPR_SOUL: case SPR_PINV: case SPR_PSTR:
        case SPR_PINS: case SPR_BPAK:
            return false;
        case SPR_MEDI: case SPR_STIM: case SPR_BON1:
            if (p->health >= 60)
            {
                return false;
            }
            break;
        case SPR_ARM1: case SPR_ARM2: case SPR_BON2:
            if (p->armorpoints >= 50)
            {
                return false;
            }
            break;
        default:
            break;
    }
    for (i = 0; i < humans; i++)
    {
        const mobj_t *h = players[i].mo;

        if (playeringame[i] && h != NULL
         && P_AproxDistance(h->x - m->x, h->y - m->y) < 768 * FRACUNIT)
        {
            return true;
        }
    }
    return false;
}

// Co-op, once a second: bots have the keys the people have, and one that
// was left behind (a door that shut, a teleporter, a one-way drop) comes
// to the nearest person.
static void CompanionTicker(void)
{
    int i, k, c;

    if (leveltime % TICRATE != 0)
    {
        return;
    }
    for (i = humans; i < d_local_players && i < MAXPLAYERS; i++)
    {
        player_t *const p = &players[i];
        mobj_t *near = NULL;
        fixed_t dist = 0;
        navstep_t step;
        int length;
        boolean seen = false;

        if (!playeringame[i] || p->mo == NULL || p->playerstate != PST_LIVE)
        {
            bots[i].lost = 0;
            continue;
        }
        for (k = 0; k < humans; k++)
        {
            mobj_t *const h = players[k].mo;
            fixed_t d;

            for (c = 0; c < NUMCARDS; c++)
            {
                p->cards[c] |= players[k].cards[c];
            }
            if (!playeringame[k] || h == NULL
             || players[k].playerstate != PST_LIVE)
            {
                continue;
            }
            seen = seen || P_CheckSight(h, p->mo);
            d = P_AproxDistance(h->x - p->mo->x, h->y - p->mo->y);
            if (near == NULL || d < dist)
            {
                near = h;
                dist = d;
            }
        }
        if (near == NULL || seen || dist < 512 * FRACUNIT)
        {
            bots[i].lost = 0;
            continue;
        }
        // no way there counts double
        bots[i].lost += nav_numsectors == numsectors
                     && NavPlan(SectorIndex(p->mo->subsector->sector),
                                SectorIndex(near->subsector->sector),
                                &step, &length) ? 1 : 2;
        if (bots[i].lost >= 16 && P_MoveNear(p->mo, near))
        {
            mobj_t *const fog = P_SpawnMobj(p->mo->x, p->mo->y, p->mo->z, MT_TFOG);

            S_StartSound(fog, sfx_telept);
            bots[i].lost = 0;
            bots[i].have_goal = false;
            bots[i].have_last = false;
            bots[i].replan = leveltime;
        }
    }
}

// Choose where to go when nothing is in sight: the most wanted item on
// the map, an opponent to hunt, where one was last seen, or anywhere.
static boolean ChooseGoal(player_t *p, bot_t *b, fixed_t *gx, fixed_t *gy)
{
    mobj_t *mo = p->mo, *best = NULL;
    int best_score = 0, i;
    thinker_t *th;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *m;
        int want, d, score;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        m = (mobj_t *) th;
        if (!(m->flags & MF_SPECIAL) || (want = Want(p, m)) == 0
         || (m == b->avoid && leveltime < b->avoid_until))
        {
            continue;
        }
        if (!deathmatch && !CompanionMayTake(p, m))
        {
            continue;
        }
        d = P_AproxDistance(m->x - mo->x, m->y - mo->y) >> FRACBITS;
        score = want * 1000 / (d + 400);
        if (score > best_score)
        {
            best = m;
            best_score = score;
        }
    }
    // in deathmatch, hunt the nearest opponent when armed and well
    if (deathmatch && p->health > 50 && BestWeapon(p, 512 * FRACUNIT) > wp_pistol)
    {
        for (i = 0; i < MAXPLAYERS; i++)
        {
            mobj_t *e = players[i].mo;
            int d, score;

            if (!playeringame[i] || !Hostile(p, e))
            {
                continue;
            }
            d = P_AproxDistance(e->x - mo->x, e->y - mo->y) >> FRACBITS;
            score = 45 * 1000 / (d + 400);
            if (score > best_score)
            {
                best = e;
                best_score = score;
            }
        }
    }
    // co-op: keep up with the nearest person at this PC
    if (!deathmatch)
    {
        for (i = 0; i < humans && i < MAXPLAYERS; i++)
        {
            mobj_t *h = players[i].mo;
            int d;

            if (!playeringame[i] || h == NULL || players[i].playerstate != PST_LIVE)
            {
                continue;
            }
            d = P_AproxDistance(h->x - mo->x, h->y - mo->y) >> FRACBITS;
            if (d > 384 && 120 > best_score)
            {
                best = h;
                best_score = 120;
            }
        }
    }
    // an enemy seen or heard lately, when well enough to go after it
    if (b->have_last && leveltime - b->last_seen < 8 * TICRATE
     && p->health > 40 && best_score < 120)
    {
        b->goal_mo = NULL;
        *gx = b->last_x;
        *gy = b->last_y;
        return true;
    }
    b->goal_mo = best;
    if (best != NULL)
    {
        *gx = best->x;
        *gy = best->y;
        return true;
    }
    if (b->have_last && leveltime - b->last_seen < 15 * TICRATE)
    {
        *gx = b->last_x;
        *gy = b->last_y;
        return true;
    }
    if (!deathmatch && humans > 0 && players[0].mo != NULL)
    {
        // nothing to do near the people: stay put
        return false;
    }
    if (numsectors > 0)
    {
        const sector_t *s = &sectors[Rand(numsectors)];

        *gx = s->soundorg.x;
        *gy = s->soundorg.y;
        return true;
    }
    return false;
}

// Whether a mobj is still in the world (taken items are removed, and
// their memory freed, so a kept pointer is checked against the list).
static boolean MobjExists(const mobj_t *m)
{
    thinker_t *th;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        if ((const mobj_t *) th == m)
        {
            return th->function.acp1 == (actionf_p1) P_MobjThinker;
        }
    }
    return false;
}

// Follow the route to the bot's goal.  Returns false when there is none.
// The next point on the route to the bot's goal (pressing use on doors
// and lifts on the way); false when there is no goal or no route.
static boolean NavTarget(player_t *p, bot_t *b, ticcmd_t *cmd,
                         fixed_t *out_x, fixed_t *out_y)
{
    mobj_t *mo = p->mo;
    sector_t *here = mo->subsector->sector;
    const int cur = SectorIndex(here);
    navstep_t step;
    fixed_t tx, ty;
    int length;

    if (leveltime >= b->replan)
    {
        b->have_goal = ChooseGoal(p, b, &b->goal_x, &b->goal_y);
        b->replan = leveltime + 2 * TICRATE + Rand(TICRATE);
        b->step_time = 0;
    }
    if (!b->have_goal)
    {
        return false;
    }
    if (b->goal_mo != NULL)
    {
        // the item was taken, or the player moved
        if (!MobjExists(b->goal_mo)
         || ((b->goal_mo->flags & MF_SPECIAL) == 0 && b->goal_mo->player == NULL))
        {
            b->have_goal = false;
            b->replan = leveltime;
            return false;
        }
        b->goal_x = b->goal_mo->x;
        b->goal_y = b->goal_mo->y;
    }
    // the route is worked out again on entering a sector, or each second
    if (cur != b->step_from || leveltime >= b->step_time)
    {
        if (!NavPlan(cur, SectorIndex(R_PointInSubsector(b->goal_x,
                                                         b->goal_y)->sector),
                     &b->step, &length))
        {
            // no way there: something else, for a while
            b->have_goal = false;
            b->avoid = b->goal_mo;
            b->avoid_until = leveltime + 20 * TICRATE;
            b->replan = leveltime;
            return false;
        }
        b->step_from = cur;
        b->step_time = leveltime + TICRATE;
    }
    step = b->step;
    if (step.next_sector < 0)
    {
        tx = b->goal_x;
        ty = b->goal_y;
        if (P_AproxDistance(tx - mo->x, ty - mo->y) < 32 * FRACUNIT)
        {
            b->have_goal = false;
            b->replan = leveltime;
        }
    }
    else
    {
        const sector_t *next = &sectors[step.next_sector];

        PastLine(step.via, here, &tx, &ty);
        // doors and lifts in the way: press use on them
        if (P_AproxDistance(tx - mo->x, ty - mo->y) < 128 * FRACUNIT
         && ((nav_flags[step.next_sector] & NAV_DOOR
              && next->ceilingheight - next->floorheight < 56 * FRACUNIT)
          || (nav_flags[step.next_sector] & NAV_LIFT
              && next->floorheight - here->floorheight > 24 * FRACUNIT)))
        {
            if (leveltime % 12 == 0)
            {
                cmd->buttons |= BT_USE;
            }
        }
    }
    *out_x = tx;
    *out_y = ty;
    return true;
}

// Follow the route facing the way it goes.
static boolean NavSteer(player_t *p, bot_t *b, ticcmd_t *cmd, int *forward,
                        int skill)
{
    fixed_t tx, ty;
    angle_t want;

    if (!NavTarget(p, b, cmd, &tx, &ty))
    {
        return false;
    }
    want = R_PointToAngle2(p->mo->x, p->mo->y, tx, ty);
    TurnTo(cmd, p, want, skills[skill].turn);
    *forward = AngleOff(p, want) < 45 ? forwardmove[1]
             : AngleOff(p, want) < 100 ? forwardmove[0] : 0;
    return true;
}

// Move toward a point whatever way it faces (strafe-running): forward
// and side moves from the direction against the facing.
static void MoveToward(const mobj_t *mo, fixed_t tx, fixed_t ty, int speed,
                       int *forward, int *side)
{
    const angle_t dir = R_PointToAngle2(mo->x, mo->y, tx, ty) - mo->angle;

    *forward = FixedMul(speed * FRACUNIT, finecosine[dir >> ANGLETOFINESHIFT]) >> FRACBITS;
    *side = -(FixedMul(speed * FRACUNIT, finesine[dir >> ANGLETOFINESHIFT]) >> FRACBITS);
}

// A missile coming at the bot: which way to sidestep (-1 left, 1 right),
// or 0.
static int IncomingMissile(const mobj_t *mo)
{
    thinker_t *th;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        const mobj_t *m;
        double rx, ry, vx, vy, t, cx, cy;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        m = (const mobj_t *) th;
        if (!(m->flags & MF_MISSILE) || m->target == mo
         || P_AproxDistance(m->x - mo->x, m->y - mo->y) > 768 * FRACUNIT)
        {
            continue;
        }
        rx = (double) (mo->x - m->x) / FRACUNIT;
        ry = (double) (mo->y - m->y) / FRACUNIT;
        vx = (double) m->momx / FRACUNIT;
        vy = (double) m->momy / FRACUNIT;
        if (vx * vx + vy * vy < 1.0)
        {
            continue;
        }
        // closest approach, if it is ahead and soon
        t = (rx * vx + ry * vy) / (vx * vx + vy * vy);
        if (t <= 0.0 || t > 30.0)
        {
            continue;
        }
        cx = rx - vx * t;
        cy = ry - vy * t;
        if (cx * cx + cy * cy < 64.0 * 64.0)
        {
            // step to the side away from its line, relative to facing
            const angle_t a = R_PointToAngle2(0, 0, (fixed_t) (cx * FRACUNIT),
                                              (fixed_t) (cy * FRACUNIT))
                              - mo->angle;

            return finesine[a >> ANGLETOFINESHIFT] > 0 ? -1 : 1;
        }
    }
    return 0;
}

// Whether a friend is in the line of fire (co-op, teams): bots hold their fire.
static boolean FriendInTheWay(mobj_t *mo, angle_t aim)
{
    if (deathmatch && !MP_Teams())
    {
        return false;
    }
    P_AimLineAttack(mo, aim, 2048 * FRACUNIT);
    return linetarget != NULL && linetarget->player != NULL
        && MP_Allies(mo->player - players, linetarget->player - players);
}

// Where to aim with a weapon whose shots fly (rockets, plasma, BFG):
// where the enemy will be when the shot gets there.
static void LeadTarget(const mobj_t *mo, const mobj_t *e, weapontype_t w,
                       fixed_t *x, fixed_t *y)
{
    const int speed = w == wp_missile ? 20 : 25;
    const fixed_t dist = P_AproxDistance(e->x - mo->x, e->y - mo->y);
    const int t = (dist / speed) >> FRACBITS;

    *x = e->x;
    *y = e->y;
    if (w == wp_missile || w == wp_plasma || w == wp_bfg)
    {
        *x += e->momx * t;
        *y += e->momy * t;
    }
}

// [Daniel DOOM] a player made a noise (fired): bots in earshot know
// where, if it is an enemy of theirs
void MP_HeardNoise(mobj_t *emitter)
{
    int i;

    if (!active || emitter == NULL || emitter->player == NULL || !deathmatch)
    {
        return;
    }
    for (i = humans; i < d_local_players && i < MAXPLAYERS; i++)
    {
        mobj_t *mo = players[i].mo;

        if (mo == NULL || mo == emitter
         || MP_Allies(i, emitter->player - players)
         || P_AproxDistance(mo->x - emitter->x, mo->y - emitter->y)
            > 1500 * FRACUNIT)
        {
            continue;
        }
        if (!bots[i].have_last || leveltime - bots[i].last_seen > TICRATE)
        {
            bots[i].last_x = emitter->x;
            bots[i].last_y = emitter->y;
            bots[i].last_seen = leveltime;
            bots[i].have_last = true;
            bots[i].replan = leveltime;
        }
    }
}

void B_BuildTiccmd(ticcmd_t *cmd, int playernum)
{
    player_t *const p = &players[playernum];
    bot_t *const b = &bots[playernum];
    const int skill = mp_botskill < 0 ? 0 : mp_botskill > 3 ? 3 : mp_botskill;
    mobj_t *const mo = p->mo;
    mobj_t *enemy;
    fixed_t goal_x = 0, goal_y = 0;
    boolean have_goal = false, following = false;
    int forward = 0, side = 0;

    if (gamestate != GS_LEVEL || mo == NULL || paused || menuactive)
    {
        return;
    }
    if (nav_numsectors != numsectors)
    {
        NavLevelStart();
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
        b->reaction = (skills[skill].reaction + Rand(skills[skill].reaction))
                      * b->quickness / 100;
        b->enemy = enemy;
    }

    if (enemy != NULL)
    {
        const fixed_t dist = P_AproxDistance(enemy->x - mo->x, enemy->y - mo->y);
        const int err = skills[skill].aim_error * b->accuracy / 100;
        const weapontype_t w = BestWeapon(p, dist);
        const boolean melee = w == wp_fist || w == wp_chainsaw;
        const boolean hurt = p->health < 35 && enemy->health > p->health && !melee;
        fixed_t ax, ay, tx, ty;
        angle_t aim;
        int dodge;

        // aim where the shot will meet it, with an error that shrinks as
        // it keeps the enemy in sight
        LeadTarget(mo, enemy, w, &ax, &ay);
        aim = R_PointToAngle2(mo->x, mo->y, ax, ay);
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
        else if (AngleOff(p, aim) <= skills[skill].fire_cone
              && !FriendInTheWay(mo, mo->angle))
        {
            cmd->buttons |= BT_ATTACK;
        }

        if (hurt && NavTarget(p, b, cmd, &tx, &ty))
        {
            // badly hurt: make for health along the route, firing back
            MoveToward(mo, tx, ty, forwardmove[1], &forward, &side);
            following = true;
        }
        else
        {
            // keep a distance that suits the weapon and the character
            const fixed_t far = (b->aggression == 2 ? 300 : b->aggression == 1 ? 600 : 900)
                                * FRACUNIT;
            const fixed_t near = (b->aggression == 0 ? 400 : 160) * FRACUNIT;

            if (melee || dist > far)
            {
                forward = forwardmove[1];
            }
            else if (dist < near || (dist < 200 * FRACUNIT && w == wp_missile))
            {
                forward = -forwardmove[1];
            }
            if (leveltime >= b->strafe_until)
            {
                b->strafe_dir = Rand(3) - 1;
                b->strafe_until = leveltime + 20 + Rand(40);
            }
            side = b->strafe_dir * sidemove[1];
        }

        // sidestep what is coming at it (better bots see it sooner)
        if (skill > 0 && (dodge = IncomingMissile(mo)) != 0)
        {
            b->dodge_dir = dodge;
            b->dodge_until = leveltime + 8 + skill * 2;
        }
        if (leveltime < b->dodge_until)
        {
            side = b->dodge_dir * sidemove[1];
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
        if (have_goal)
        {
            const angle_t want = R_PointToAngle2(mo->x, mo->y, goal_x, goal_y);

            TurnTo(cmd, p, want, skills[skill].turn);
            if (AngleOff(p, want) < 60)
            {
                forward = forwardmove[1];
            }
        }
        else if (NavSteer(p, b, cmd, &forward, skill))
        {
            following = true;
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

    // co-op: make room for a person who is close
    if (!deathmatch && enemy == NULL)
    {
        int i;

        for (i = 0; i < humans; i++)
        {
            const mobj_t *h = players[i].mo;

            if (playeringame[i] && h != NULL && h->health > 0
             && P_AproxDistance(h->x - mo->x, h->y - mo->y) < 72 * FRACUNIT)
            {
                MoveToward(mo, 2 * mo->x - h->x, 2 * mo->y - h->y,
                           forwardmove[1], &forward, &side);
                break;
            }
        }
    }

    // a floor that hurts ahead: turn away (a route already weighs them)
    if (forward > 0 && !following)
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
            b->have_goal = false;
            b->avoid = b->goal_mo;
            b->avoid_until = leveltime + 15 * TICRATE;
            b->replan = leveltime + TICRATE;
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
