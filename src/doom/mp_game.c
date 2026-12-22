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
#include "mp_nav.h"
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

#define MAXAVOID 6

typedef struct
{
    int strafe_dir, strafe_until;
    int reaction;           // tics before it may fire at a new enemy
    mobj_t *enemy;
    fixed_t last_x, last_y;
    int last_seen;          // leveltime
    boolean have_last;
    fixed_t prev_x, prev_y;
    int stuck;              // tics it has pushed without getting anywhere
    int stuck_times;
    int detour_until;       // stepping aside from what is in the way
    fixed_t detour_x, detour_y;
    angle_t look;           // where it looks while it stands
    int look_until;
    int weapon_check;
    int use_wait;
    boolean chase, flee;    // what its route is for
    int ask_after;          // the next look for a better route
    // personality: how it fights (set per bot at the level's start)
    int aggression;             // 0 keeps its distance, 2 charges
    int accuracy;               // percent of the skill's aim error
    int quickness;              // percent of the skill's reaction time
    int dodge_dir, dodge_until; // strafing away from a missile
    struct
    {
        const mobj_t *mo;       // a goal it could not reach, for a while
        int until;
    } avoid[MAXAVOID];
    int next_avoid;
    int lost;                   // co-op: how long it has been away from the people
} bot_t;

static bot_t bots[MAXPLAYERS];

static boolean MobjExists(const mobj_t *m);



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
    NAV_Reset();            // the map is read at the first bot tic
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
        navgoal_t goal;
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
        bots[i].lost += NAV_Goal(i, &goal) && goal.mo != NULL
                     && MobjExists(goal.mo) && goal.mo->player != NULL ? 1 : 2;
        if (bots[i].lost >= 16 && P_MoveNear(p->mo, near))
        {
            mobj_t *const fog = P_SpawnMobj(p->mo->x, p->mo->y, p->mo->z, MT_TFOG);

            S_StartSound(fog, sfx_telept);
            bots[i].lost = 0;
            bots[i].have_last = false;
            NAV_Clear(i);
        }
    }
}

static boolean Avoided(const bot_t *b, const mobj_t *mo)
{
    int i;

    for (i = 0; i < MAXAVOID; i++)
    {
        if (b->avoid[i].mo == mo && leveltime < b->avoid[i].until)
        {
            return true;
        }
    }
    return false;
}

static void Avoid(bot_t *b, const mobj_t *mo)
{
    if (mo != NULL)
    {
        b->avoid[b->next_avoid].mo = mo;
        b->avoid[b->next_avoid].until = leveltime + 20 * TICRATE;
        b->next_avoid = (b->next_avoid + 1) % MAXAVOID;
    }
}

static int AddGoal(navgoal_t *g, int n, int max, const mobj_t *mo, int want,
                   int maxwalk)
{
    if (n < max && want > 0)
    {
        g[n].x = mo->x;
        g[n].y = mo->y;
        g[n].z = mo->z;
        g[n].mo = (mobj_t *) mo;
        g[n].want = want;
        g[n].maxwalk = maxwalk;
        n++;
    }
    return n;
}

// Everything a bot would go for now.  Which of them it does go for is
// decided by the walk to each (mp_nav.c): worth over distance.
int B_CollectGoals(int playernum, navgoal_t *g, int max)
{
    player_t *const p = &players[playernum];
    bot_t *const b = &bots[playernum];
    const mobj_t *const mo = p->mo;
    navgoal_t now;
    const boolean had = NAV_Goal(playernum, &now);
    // in co-op, no long walks away from the people
    const int walk = deathmatch ? 0 : 640;
    thinker_t *th;
    int n = 0, i;

    if (b->chase && b->enemy != NULL && MobjExists(b->enemy)
     && b->enemy->health > 0)
    {
        return AddGoal(g, n, max, b->enemy, 1000, deathmatch ? 0 : 1000);
    }

    // the people, in co-op: keep up with the nearest
    if (!deathmatch)
    {
        const mobj_t *best = NULL;
        fixed_t bestd = INT_MAX;

        for (i = 0; i < humans && i < MAXPLAYERS; i++)
        {
            const mobj_t *h = players[i].mo;
            fixed_t d;

            if (!playeringame[i] || h == NULL || players[i].playerstate != PST_LIVE)
            {
                continue;
            }
            d = P_AproxDistance(h->x - mo->x, h->y - mo->y);
            if (d < bestd)
            {
                bestd = d;
                best = h;
            }
        }
        if (best != NULL
         && (bestd > 384 * FRACUNIT
          || (bestd > 160 * FRACUNIT && !P_CheckSight(p->mo, (mobj_t *) best))))
        {
            n = AddGoal(g, n, max, best, 400, 0);
        }
    }

    for (th = thinkercap.next; th != &thinkercap && n < max - 16; th = th->next)
    {
        mobj_t *m;
        int want;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        m = (mobj_t *) th;
        if (!(m->flags & MF_SPECIAL) || (want = Want(p, m)) == 0
         || Avoided(b, m) || (!deathmatch && !CompanionMayTake(p, m)))
        {
            continue;
        }
        if (b->flee)
        {
            // badly hurt, under fire: health or nothing
            switch (m->sprite)
            {
                case SPR_MEDI: case SPR_STIM: case SPR_SOUL: case SPR_MEGA:
                case SPR_PINV: case SPR_PINS:
                    break;
                default:
                    continue;
            }
        }
        // keep to what it has set out for; leave alone what a friend, or
        // another bot, is already going for
        if (had && now.mo == m)
        {
            want += want / 3;
        }
        else
        {
            for (i = 0; i < MAXPLAYERS; i++)
            {
                navgoal_t other;

                if (i != playernum && playeringame[i] && MP_IsBot(i)
                 && NAV_Goal(i, &other) && other.mo == m)
                {
                    want = MAX(want / (MP_Allies(playernum, i) ? 6 : 2), 1);
                    break;
                }
            }
        }
        n = AddGoal(g, n, max, m, want, walk);
    }
    if (b->flee)
    {
        return n;
    }

    // an enemy seen or heard lately, when well enough to go after it
    if (b->have_last && p->health > 40
     && leveltime - b->last_seen < 12 * TICRATE && n < max)
    {
        g[n].x = b->last_x;
        g[n].y = b->last_y;
        g[n].z = R_PointInSubsector(b->last_x, b->last_y)->sector->floorheight;
        g[n].mo = NULL;
        g[n].want = 60 + b->aggression * 20;
        g[n].maxwalk = walk;
        n++;
    }
    if (deathmatch)
    {
        // hunt, when armed and well
        if (p->health > 50 && BestWeapon(p, 512 * FRACUNIT) > wp_pistol)
        {
            for (i = 0; i < MAXPLAYERS; i++)
            {
                if (playeringame[i] && Hostile(p, players[i].mo))
                {
                    n = AddGoal(g, n, max, players[i].mo,
                                25 + b->aggression * 15, 0);
                }
            }
        }
        // or else look around: a few places anywhere
        for (i = 0; i < 6 && n < max; i++, n++)
        {
            const sector_t *s = &sectors[Rand(numsectors)];

            g[n].x = s->soundorg.x;
            g[n].y = s->soundorg.y;
            g[n].z = s->floorheight;
            g[n].mo = NULL;
            g[n].want = 2 + Rand(6);
            g[n].maxwalk = 0;
        }
    }
    return n;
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

// Move toward a point whatever way it faces (strafe-running): forward
// and side moves from the direction against the facing.
static void MoveToward(const mobj_t *mo, fixed_t tx, fixed_t ty, int speed,
                       int *forward, int *side)
{
    const angle_t dir = R_PointToAngle2(mo->x, mo->y, tx, ty) - mo->angle;

    *forward = FixedMul(speed * FRACUNIT, finecosine[dir >> ANGLETOFINESHIFT]) >> FRACBITS;
    *side = -(FixedMul(speed * FRACUNIT, finesine[dir >> ANGLETOFINESHIFT]) >> FRACBITS);
}

// Go on along the route: moves whatever way the bot faces, and turns to
// where it goes unless it has something to aim at.  Returns false when
// there is no route.
static boolean Travel(player_t *p, bot_t *b, ticcmd_t *cmd, int skill,
                      boolean aiming, int *forward, int *side)
{
    const int pn = (int) (p - players);
    const mobj_t *mo = p->mo;
    navgoal_t goal;
    navresult_t r;
    fixed_t x = 0, y = 0;

    if (NAV_Goal(pn, &goal))
    {
        const boolean gone = goal.mo != NULL && !MobjExists(goal.mo);
        const boolean person = goal.mo != NULL && !gone
                            && goal.mo->player != NULL;

        // taken, or gone; or next to the one it follows
        if (gone
         || (goal.mo != NULL && !person && !(goal.mo->flags & MF_SPECIAL)
          && !(goal.mo->flags & MF_SHOOTABLE))
         || (person && MP_Allies(pn, goal.mo->player - players)
          && P_AproxDistance(goal.mo->x - mo->x, goal.mo->y - mo->y)
             < 144 * FRACUNIT
          && P_CheckSight(p->mo, goal.mo)))
        {
            NAV_Clear(pn);
            b->ask_after = leveltime;
        }
    }
    if (leveltime >= b->ask_after && !NAV_Pending(pn))
    {
        NAV_Request(pn);
        b->ask_after = leveltime + (b->chase ? TICRATE : 3 * TICRATE)
                     + Rand(TICRATE);
    }

    r = NAV_Follow(pn, &x, &y);
    if (r == NAV_NONE)
    {
        if (!NAV_Pending(pn) && b->ask_after > leveltime + TICRATE / 2)
        {
            b->ask_after = leveltime + TICRATE / 2;
        }
        return false;
    }
    if (r == NAV_ARRIVED)
    {
        // here, and it is still there: not something to be had
        Avoid(b, goal.mo);
        NAV_Clear(pn);
        b->have_last = false;
        b->ask_after = leveltime;
        return true;
    }
    if (r == NAV_WAIT)
    {
        return true;
    }
    if (r != NAV_MOVE)
    {
        // a door or a switch: that comes before the enemy, for a moment
        cmd->angleturn = 0;
        cmd->buttons &= ~BT_ATTACK;
        aiming = false;
    }
    if (r == NAV_USE)
    {
        cmd->buttons |= BT_USE;
        return true;
    }
    if (!aiming)
    {
        TurnTo(cmd, p, R_PointToAngle2(mo->x, mo->y, x, y), skills[skill].turn);
    }
    if (r == NAV_MOVE)
    {
        const fixed_t d = P_AproxDistance(x - mo->x, y - mo->y);

        MoveToward(mo, x, y, d < 24 * FRACUNIT ? forwardmove[0]
                                               : forwardmove[1], forward, side);
    }
    return true;
}

// Whether it can step 64 units in a direction, given against its facing.
static boolean RoomTo(const mobj_t *mo, angle_t offset)
{
    const angle_t a = (mo->angle + offset) >> ANGLETOFINESHIFT;

    return NAV_CanWalk(mo, mo->x + 64 * finecosine[a], mo->y + 64 * finesine[a]);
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
            bots[i].ask_after = MIN(bots[i].ask_after, leveltime + 5);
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
    int forward = 0, side = 0;

    if (gamestate != GS_LEVEL || mo == NULL || paused || menuactive)
    {
        return;
    }
    NAV_Ticker();

    // dead: respawn after a moment
    if (p->playerstate == PST_DEAD)
    {
        if (++b->use_wait > 35 + Rand(35))
        {
            cmd->buttons |= BT_USE;
            b->use_wait = 0;
        }
        b->enemy = NULL;
        b->chase = b->flee = b->have_last = false;
        b->ask_after = 0;
        NAV_Clear(playernum);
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
        // a distance that suits the weapon and the character
        const fixed_t far = (b->aggression == 2 ? 300 : b->aggression == 1 ? 600 : 900)
                            * FRACUNIT;
        const fixed_t near = (b->aggression == 0 ? 400 : 160) * FRACUNIT;
        const boolean chase = !hurt && (melee || dist > far);
        fixed_t ax, ay;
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

        if (hurt != b->flee || chase != b->chase)
        {
            b->flee = hurt;
            b->chase = chase;
            b->ask_after = MIN(b->ask_after, leveltime + 5);
        }
        // badly hurt: to health along the route, firing back; too far off:
        // along the route to the enemy, not straight at it
        if (!(hurt || chase)
         || !Travel(p, b, cmd, skill, true, &forward, &side))
        {
            if (hurt || dist < near || (dist < 200 * FRACUNIT && w == wp_missile))
            {
                forward = RoomTo(mo, ANG180) ? -forwardmove[1] : 0;
            }
        }
        if (!hurt && (!chase || dist < 900 * FRACUNIT))
        {
            if (leveltime >= b->strafe_until)
            {
                b->strafe_dir = Rand(3) - 1;
                b->strafe_until = leveltime + 20 + Rand(40);
            }
            // not into a wall, over an edge it cannot get back up, or slime
            if (b->strafe_dir != 0
             && !RoomTo(mo, b->strafe_dir > 0 ? ANG270 : ANG90))
            {
                b->strafe_dir = RoomTo(mo, b->strafe_dir > 0 ? ANG90 : ANG270)
                              ? -b->strafe_dir : 0;
            }
            if (b->strafe_dir != 0)
            {
                side = b->strafe_dir * sidemove[1];
            }
        }

        // sidestep what is coming at it (better bots see it sooner)
        if (skill > 0 && (dodge = IncomingMissile(mo)) != 0)
        {
            b->dodge_dir = dodge;
            b->dodge_until = leveltime + 8 + skill * 2;
        }
        if (leveltime < b->dodge_until
         && RoomTo(mo, b->dodge_dir > 0 ? ANG270 : ANG90))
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
        if (b->chase || b->flee)
        {
            b->chase = b->flee = false;
            b->ask_after = MIN(b->ask_after, leveltime + 5);
        }
        if (!Travel(p, b, cmd, skill, false, &forward, &side))
        {
            // nowhere to go for now: have a look around
            if (leveltime >= b->look_until)
            {
                b->look = mo->angle + (angle_t) (Rand(180) - 90) * ANG1;
                b->look_until = leveltime + TICRATE + Rand(2 * TICRATE);
            }
            TurnTo(cmd, p, b->look, skills[skill].turn / 3);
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
             && P_AproxDistance(h->x - mo->x, h->y - mo->y) < 72 * FRACUNIT
             && NAV_CanWalk(mo, 2 * mo->x - h->x, 2 * mo->y - h->y))
            {
                MoveToward(mo, 2 * mo->x - h->x, 2 * mo->y - h->y,
                           forwardmove[1], &forward, &side);
                break;
            }
        }
    }

    // something that is not on the map in the way (a player, a monster, a
    // barrel): step aside, and if that does not help, find another way
    if (leveltime < b->detour_until)
    {
        MoveToward(mo, b->detour_x, b->detour_y, forwardmove[1], &forward, &side);
    }
    else if ((forward != 0 || side != 0)
          && P_AproxDistance(mo->x - b->prev_x, mo->y - b->prev_y) < 2 * FRACUNIT)
    {
        if (++b->stuck > 8)
        {
            // the way it was pushing
            const angle_t dir = mo->angle
                - R_PointToAngle2(0, 0, forward * FRACUNIT, side * FRACUNIT);
            const angle_t turn = Rand(2) ? ANG90 : ANG270;
            int k;

            b->stuck = 0;
            for (k = 0; k < 3; k++)
            {
                const angle_t a = (dir + (k == 0 ? turn : k == 1 ? turn + ANG180
                                          : ANG180)) >> ANGLETOFINESHIFT;

                b->detour_x = mo->x + 48 * finecosine[a];
                b->detour_y = mo->y + 48 * finesine[a];
                if (NAV_CanWalk(mo, b->detour_x, b->detour_y))
                {
                    b->detour_until = leveltime + 8;
                    break;
                }
            }
            if (++b->stuck_times >= 2)
            {
                const angle_t a = dir >> ANGLETOFINESHIFT;
                navgoal_t goal;

                NAV_Blocked(mo->x + 32 * finecosine[a], mo->y + 32 * finesine[a]);
                if (b->stuck_times >= 5 && NAV_Goal(playernum, &goal))
                {
                    Avoid(b, goal.mo);
                    NAV_Clear(playernum);
                    b->stuck_times = 0;
                }
                b->ask_after = leveltime;
            }
        }
    }
    else
    {
        b->stuck = 0;
        if (leveltime % 70 == 0)
        {
            b->stuck_times = 0;
        }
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
