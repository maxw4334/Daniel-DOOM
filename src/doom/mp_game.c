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
#include "net_client.h"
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
int mp_exits = 1;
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
static int bots_end;        // the bots: players humans .. bots_end-1
static int saved_nomonsters;

static int deaths[MAXPLAYERS];

static boolean teams;       // a team game is on
static int team_of[MAXPLAYERS];     // 0 red, 1 blue
static boolean net_friendlyfire = true;
static boolean net_exitsoff;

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
    M_BindIntVariable("mp_exits", &mp_exits);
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
    return playernum >= humans && playernum < bots_end && !demoplayback;
}

boolean MP_HasBots(void)
{
    return bots_end > humans && netgame && !demoplayback;
}

boolean MP_Hosting(void)
{
    return M_ParmExists("-server") || M_ParmExists("-privateserver");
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

static void LocalTiccmd(ticcmd_t *cmd, int maketic, int playernum);

// a LAN game's rules, from the host: players in turn red and blue
void MP_SetNetGame(int flags, int total)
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
    net_exitsoff = (flags & 4) != 0;
    SetTeams((flags & 1) != 0);

    // The bots.  Their moves come from the host; what the game itself does
    // for them (CompanionTicker) runs everywhere.
    {
        const int n = (flags >> 4) & 7;

        humans = n > 0 ? total - n : 1;
        bots_end = n > 0 ? total : 0;
        if (MP_Hosting() && net_client_connected)
        {
            d_net_first_bot = humans;
            d_net_bots = n;
            D_BuildLocalTiccmd = LocalTiccmd;
        }
    }
}

// --- starting a game ---------------------------------------------------------

static void LocalTiccmd(ticcmd_t *cmd, int maketic, int playernum)
{
    if (playernum < humans)     // (never in a LAN game)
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
    bots_end = total;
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
    bots_end = 0;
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
    static char skill[4], map[8], timer[8], bots_[4];
    const char *args[20];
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
    if (mp_bots > 0)
    {
        M_snprintf(bots_, sizeof(bots_), "%d", mp_bots);
        args[n++] = "-bots";
        args[n++] = bots_;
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
mp_stats_t mp_stats[MAXPLAYERS], mp_stats_before[MAXPLAYERS];

void MP_ResetScores(void)
{
    memset(deaths, 0, sizeof(deaths));
    memset(mp_totals, 0, sizeof(mp_totals));
    memset(mp_stats, 0, sizeof(mp_stats));
    memset(mp_stats_before, 0, sizeof(mp_stats_before));
    memset(&mp_totals_max, 0, sizeof(mp_totals_max));
    mp_totals_levels = 0;
}

// The table counts a level's deaths, like its frags.
void MP_LevelStart(void)
{
    memset(deaths, 0, sizeof(deaths));
    memset(mp_stats, 0, sizeof(mp_stats));
}

// The shooting statistics only look on: nothing in the game depends on
// them, so demos and LAN games run the same.
static boolean shot_counted[MAXPLAYERS];    // the last bullet attack has hit
static mobj_t *spray;

void MP_Shot(player_t *player)
{
    const int p = player - players;

    mp_stats[p].shots++;
    shot_counted[p] = false;
}

void MP_Spray(mobj_t *ball)
{
    spray = ball;
}

void MP_Damage(mobj_t *target, mobj_t *inflictor, mobj_t *source, int damage)
{
    const player_t *const victim = target->player;
    const player_t *const shooter = source != NULL ? source->player : NULL;
    int dealt = damage, p;

    if (victim != NULL)
    {
        // what the armour takes counts as well
        const int saved = victim->armortype
            ? MIN(victim->armorpoints, damage / (victim->armortype == 1 ? 3 : 2)) : 0;

        dealt = saved + MIN(damage - saved, MAX(target->health, 0));
        mp_stats[victim - players].taken += dealt;
    }
    else
    {
        dealt = MIN(damage, target->health);
    }
    if (shooter == NULL || shooter == victim)
    {
        return;
    }
    p = shooter - players;
    if (victim != NULL && MP_Allies(p, victim - players))
    {
        mp_stats[p].friendly += dealt;
        return;
    }
    if (target->type != MT_BARREL)
    {
        mp_stats[p].dealt += dealt;
    }

    // which attack was it?  (a telefrag or a barrel: none)
    if (spray != NULL)
    {
        inflictor = spray;
    }
    if (damage >= 10000 || inflictor == NULL || inflictor->type == MT_BARREL)
    {
        return;
    }
    if (inflictor == source)
    {
        if (shooter->readyweapon != wp_fist && shooter->readyweapon != wp_chainsaw
         && !shot_counted[p])
        {
            shot_counted[p] = true;
            mp_stats[p].hits++;
        }
    }
    else if (!inflictor->counted)
    {
        inflictor->counted = true;
        mp_stats[p].hits++;
    }
}

void MP_Killed(mobj_t *target, mobj_t *source)
{
    const player_t *const shooter = source != NULL ? source->player : NULL;

    if (shooter != NULL && target != source
     && (target->player != NULL ? !MP_Allies(shooter - players, target->player - players)
                                : (target->flags & MF_COUNTKILL) != 0))
    {
        mp_stats_t *const s = &mp_stats[shooter - players];

        s->streak++;
        s->best = MAX(s->best, s->streak);
    }
    if (target->player != NULL)
    {
        mp_stats[target->player - players].streak = 0;
    }
}

int MP_HitRate(const mp_stats_t *s)
{
    // a missile still flying when a game was saved may hit twice
    return s->shots > 0 ? MIN(100, s->hits * 100 / s->shots) : -1;
}

void MP_AddStats(mp_stats_t *to, const mp_stats_t *from)
{
    to->shots += from->shots;
    to->hits += from->hits;
    to->dealt += from->dealt;
    to->taken += from->taken;
    to->friendly += from->friendly;
    to->best = MAX(to->best, from->best);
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
            MP_AddStats(&mp_stats_before[i], &mp_stats[i]);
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

// With "Exits End the Match" off in the Multiplayer menu (the host's, in a
// LAN game), a deathmatch with a limit runs to that limit.
boolean MP_ExitsOff(void)
{
    return deathmatch && !demoplayback
        && (MP_FragLimit() > 0 || timelimit > 0)
        && (active ? !mp_exits : netgame && net_exitsoff);
}

// ... and every map is a new match: nobody keeps weapons from the last one.
boolean MP_FreshStart(void)
{
    return deathmatch && !demoplayback
        && (active ? !mp_exits : netgame && net_exitsoff);
}

void MP_Ticker(void)
{
    int i;
    const int limit = MP_FragLimit();

    if (MP_HasBots() && !deathmatch && gamestate == GS_LEVEL && !paused)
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
//  - notices enemies in front of it, and those that fire or hurt it;
//  - with an enemy in sight, turns to it at a speed and with an error set
//    by its skill, fires when lined up, circles it, and keeps a distance
//    that suits its weapon; badly hurt, makes for health or for cover;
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
    // the fight
    double aim_off, aim_goal;   // how far off it aims now, in degrees
    int aim_until;
    angle_t aim_last;           // the way to the enemy, a tic ago
    int tracking;               // tics it has kept the enemy in its sights
    mobj_t *foe;                // the last enemy, and when it saw that one
    int foe_seen;
    int health;                 // a tic ago
    mobj_t *hurt_by;
    int hurt_time;
    int glance_until;           // facing where the enemy was, or the noise
    fixed_t cover_x, cover_y;
    int cover_until, cover_check;
    mobj_t *barrel;             // next to the enemy: worth a shot
    int barrel_check;
} bot_t;

static bot_t bots[MAXPLAYERS];

static boolean MobjExists(const mobj_t *m);



static const struct
{
    int turn;               // most turning per tic, in BAMs >> 16
    int aim_error;          // degrees of error at the start
    int reaction;           // tics before firing at a new enemy
    int fire_cone;          // degrees off the target it fires within
    int lag;                // tics its aim is behind a moving enemy
    int view;               // degrees to each side it notices an enemy in
    int stands;             // percent of the time it fights standing still
} skills[4] = {
    {  700, 10, 30, 14, 6,  60, 60},
    { 1100,  6, 18, 10, 4,  75, 25},
    { 1600,  3, 10,  7, 2,  90,  8},
    { 2400,  1,  4,  5, 0, 100,  0},
};

static int BotSkill(void)
{
    return mp_botskill < 0 ? 0 : mp_botskill > 3 ? 3 : mp_botskill;
}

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
        bots[i].hurt_time = bots[i].foe_seen = -1000;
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

// How near an enemy counts as, for choosing between those in sight:
// map units, or -1 when the bot does not notice it.
static int EnemyWeight(const player_t *self, const bot_t *b, mobj_t *mo)
{
    int d = P_AproxDistance(mo->x - self->mo->x, mo->y - self->mo->y) >> FRACBITS;
    const boolean known = mo == b->foe && leveltime - b->foe_seen < 2 * TICRATE;
    const boolean hurts = mo == b->hurt_by && leveltime - b->hurt_time < 2 * TICRATE;

    if (!known && !hurts && d > 96)
    {
        const int off = (short) ((R_PointToAngle2(self->mo->x, self->mo->y,
                                                  mo->x, mo->y)
                                  - self->mo->angle) >> 16);

        if (abs(off) * 360 / 65536 > skills[BotSkill()].view
         || ((mo->flags & MF_SHADOW) && d > 512))
        {
            return -1;
        }
    }
    if (known) d = d * 2 / 3;       // stays with the one it is fighting
    if (hurts) d = d * 2 / 3;
    if (mo->player == NULL && mo->target != NULL && mo->target->player != NULL)
    {
        d = d * 3 / 4;              // a monster that is after someone
    }
    return d;
}

// The enemy to fight now, of those it sees and has noticed: another
// player in deathmatch, monsters.
static mobj_t *FindEnemy(player_t *self, const bot_t *b)
{
    mobj_t *best = NULL;
    int best_dist = INT_MAX;
    thinker_t *th;
    int i;

    for (i = 0; i < MAXPLAYERS; i++)
    {
        mobj_t *mo = players[i].mo;

        if (playeringame[i] && Hostile(self, mo))
        {
            const int d = EnemyWeight(self, b, mo);

            if (d >= 0 && d < best_dist && P_CheckSight(self->mo, mo))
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
    // a player in sight comes first unless a monster is much closer
    best_dist = best != NULL ? best_dist / 2 : 1500;
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *mo;
        int d;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        mo = (mobj_t *) th;
        if (mo->player != NULL || !Hostile(self, mo))
        {
            continue;
        }
        d = EnemyWeight(self, b, mo);
        if (d >= 0 && d < best_dist && P_CheckSight(self->mo, mo))
        {
            best = mo;
            best_dist = d;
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

// The best weapon for a distance.  The one in its hands stays the best a
// little longer, so that it does not keep changing at the border.
static weapontype_t BestWeapon(const player_t *p, fixed_t dist)
{
    const int d = dist >> FRACBITS;
    const weapontype_t now = p->readyweapon;

    if (p->powers[pw_strength] && !p->weaponowned[wp_chainsaw]
     && p->health > 60 && d < (now == wp_fist ? 160 : 90)) return wp_fist;
    if (HasAmmo(p, wp_bfg, 40) && d > (now == wp_bfg ? 128 : 224)) return wp_bfg;
    if (HasAmmo(p, wp_supershotgun, 2)
     && d < (now == wp_supershotgun ? 520 : 360)) return wp_supershotgun;
    if (HasAmmo(p, wp_plasma, 1)) return wp_plasma;
    if (HasAmmo(p, wp_missile, 1) && d > (now == wp_missile ? 260 : 360)
     && d < 1400) return wp_missile;
    if (HasAmmo(p, wp_chaingun, 1)) return wp_chaingun;
    if (HasAmmo(p, wp_supershotgun, 2)) return wp_supershotgun;
    if (HasAmmo(p, wp_shotgun, 1)) return wp_shotgun;
    if (HasAmmo(p, wp_pistol, 1)
     && (d > 96 || !p->weaponowned[wp_chainsaw])) return wp_pistol;
    return p->weaponowned[wp_chainsaw] ? wp_chainsaw : wp_fist;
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
    for (i = humans; i < bots_end && i < MAXPLAYERS; i++)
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
        // no way there counts double (in a LAN game only the host knows the
        // way, and everyone must count the same)
        bots[i].lost += !active ? 1 : NAV_Goal(i, &goal) && goal.mo != NULL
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
    if (b->flee || b->enemy != NULL)
    {
        return n;           // hurt, or in a fight: only things to pick up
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
    int k;

    *x = e->x;
    *y = e->y;
    if (w != wp_missile && w != wp_plasma && w != wp_bfg)
    {
        return;
    }
    for (k = 0; k < 2; k++)
    {
        const double dx = (double) (*x - mo->x) / FRACUNIT;
        const double dy = (double) (*y - mo->y) / FRACUNIT;
        // no further ahead than an enemy keeps going one way
        const int t = MIN((int) (sqrt(dx * dx + dy * dy) / speed), 40);

        *x = e->x + e->momx * t;
        *y = e->y + e->momy * t;
    }
    // it will not go through the wall
    if (!NAV_CanWalk(e, *x, *y))
    {
        *x = e->x + (*x - e->x) / 4;
        *y = e->y + (*y - e->y) / 4;
    }
}

// Whether a rocket fired this way would hit something close by: a wall,
// the edge of a door, a barrel.
static fixed_t rocket_z;

static boolean PTR_Rocket(intercept_t *in)
{
    const line_t *const li = in->d.line;

    if (!(li->flags & ML_TWOSIDED))
    {
        return false;
    }
    P_LineOpening((line_t *) li);
    return openbottom < rocket_z - 8 * FRACUNIT && opentop > rocket_z + 8 * FRACUNIT;
}

static boolean RocketTooClose(mobj_t *mo)
{
    const angle_t a = mo->angle >> ANGLETOFINESHIFT;
    const angle_t side = (mo->angle + ANG90) >> ANGLETOFINESHIFT;
    int k;

    rocket_z = mo->z + 32 * FRACUNIT;
    for (k = -1; k <= 1; k += 2)
    {
        const fixed_t x = mo->x + k * 11 * finecosine[side];
        const fixed_t y = mo->y + k * 11 * finesine[side];

        if (!P_PathTraverse(x, y, x + 200 * finecosine[a], y + 200 * finesine[a],
                            PT_ADDLINES, PTR_Rocket))
        {
            return true;
        }
    }
    P_AimLineAttack(mo, mo->angle, 200 * FRACUNIT);
    return linetarget != NULL;
}

// A barrel to blow up next to the enemy, with no friend near and not too
// near itself.
static mobj_t *BarrelBy(player_t *p, const mobj_t *enemy)
{
    thinker_t *th;

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *m;
        int i;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        m = (mobj_t *) th;
        if (m->type != MT_BARREL || m->health <= 0
         || P_AproxDistance(m->x - enemy->x, m->y - enemy->y) > 80 * FRACUNIT
         || P_AproxDistance(m->x - p->mo->x, m->y - p->mo->y) < 200 * FRACUNIT
         || !P_CheckSight(p->mo, m))
        {
            continue;
        }
        for (i = 0; i < MAXPLAYERS; i++)
        {
            const mobj_t *const f = players[i].mo;

            if (playeringame[i] && f != NULL && f != enemy
             && MP_Allies(i, p - players)
             && P_AproxDistance(m->x - f->x, m->y - f->y) < 160 * FRACUNIT)
            {
                break;
            }
        }
        if (i == MAXPLAYERS)
        {
            return m;
        }
    }
    return NULL;
}

// The nearest place it can walk straight to where the enemy does not see it.
static boolean FindCover(const mobj_t *mo, mobj_t *enemy, fixed_t *x, fixed_t *y)
{
    int dist, k;

    for (dist = 96; dist <= 384; dist += 96)
    {
        const int first = Rand(16);

        for (k = 0; k < 16; k++)
        {
            const angle_t a = (angle_t) ((first + k) % 16 * (FINEANGLES / 16));
            mobj_t there = *mo;

            there.x = mo->x + dist * finecosine[a];
            there.y = mo->y + dist * finesine[a];
            there.subsector = R_PointInSubsector(there.x, there.y);
            there.z = there.subsector->sector->floorheight;
            if (NAV_CanWalk(mo, there.x, there.y) && !P_CheckSight(enemy, &there))
            {
                *x = there.x;
                *y = there.y;
                return true;
            }
        }
    }
    return false;
}

// [Daniel DOOM] a player made a noise (fired): bots in earshot know
// where, if it is an enemy of theirs
void MP_HeardNoise(mobj_t *emitter)
{
    int i;

    if (!MP_HasBots() || emitter == NULL || emitter->player == NULL || !deathmatch)
    {
        return;
    }
    for (i = humans; i < bots_end && i < MAXPLAYERS; i++)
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
            // close by: turns round to it
            if (P_AproxDistance(mo->x - emitter->x, mo->y - emitter->y)
                < 600 * FRACUNIT)
            {
                bots[i].glance_until = leveltime + 25;
            }
        }
    }
}

// Aim at the enemy (or the barrel next to it) and fire.
static void Shoot(player_t *p, bot_t *b, ticcmd_t *cmd, int skill,
                  mobj_t *enemy, weapontype_t w)
{
    mobj_t *const mo = p->mo;
    const weapontype_t held = p->readyweapon;
    const fixed_t dist = P_AproxDistance(enemy->x - mo->x, enemy->y - mo->y);
    const boolean armed = held != wp_fist && held != wp_chainsaw;
    fixed_t ax, ay;
    angle_t aim, to;
    double err = skills[skill].aim_error * b->accuracy / 200.0;
    int turned;

    if (leveltime >= b->barrel_check)
    {
        b->barrel = skill >= 2 && armed && dist > 200 * FRACUNIT
                  ? BarrelBy(p, enemy) : NULL;
        b->barrel_check = leveltime + 15;
    }
    if (b->barrel != NULL && (!MobjExists(b->barrel) || b->barrel->health <= 0))
    {
        b->barrel = NULL;
    }
    if (b->barrel != NULL)
    {
        ax = b->barrel->x;
        ay = b->barrel->y;
    }
    else
    {
        LeadTarget(mo, enemy, held, &ax, &ay);
    }
    to = R_PointToAngle2(mo->x, mo->y, ax, ay);

    // Its hand is unsteady: the aim wanders around the enemy, widely at
    // first and less the longer it follows it, and trails one that moves.
    b->tracking = MIN(b->tracking + 1, 3 * TICRATE);
    err *= 2.0 - 1.4 * b->tracking / (3.0 * TICRATE);
    if (enemy->flags & MF_SHADOW)
    {
        err = err * 2.5 + 3.0;
    }
    if (leveltime >= b->aim_until)
    {
        b->aim_goal = err * (Rand(2001) - 1000) / 1000.0;
        b->aim_until = leveltime + 6 + Rand(14);
    }
    b->aim_off += (b->aim_goal - b->aim_off) * 0.25;
    turned = b->tracking > 1 ? (short) ((to - b->aim_last) >> 16) : 0;
    b->aim_last = to;
    turned = turned > 1000 ? 1000 : turned < -1000 ? -1000 : turned;
    aim = to + (angle_t) (int) (b->aim_off * (ANG45 / 45))
        - (((angle_t) (turned * skills[skill].lag)) << 16);
    TurnTo(cmd, p, aim, skills[skill].turn);

    if (b->reaction > 0)
    {
        b->reaction--;
        return;
    }
    if (AngleOff(p, aim) > skills[skill].fire_cone
     || (enemy->player != NULL && enemy->player->powers[pw_invulnerability])
     || FriendInTheWay(mo, mo->angle))
    {
        return;
    }
    if (!armed)
    {
        if (dist < 96 * FRACUNIT)
        {
            cmd->buttons |= BT_ATTACK;
        }
        return;
    }
    P_AimLineAttack(mo, mo->angle, 144 * FRACUNIT);
    if (linetarget != NULL && linetarget->type == MT_BARREL)
    {
        return;             // right in front of it
    }
    if (held == wp_missile && RocketTooClose(mo))
    {
        return;
    }
    // far off, the first shot of a burst is the one that goes straight
    if (skill >= 2 && dist > 900 * FRACUNIT && p->refire > 0
     && (held == wp_pistol || held == wp_chaingun))
    {
        return;
    }
    // a better one for this distance is on its way up
    if (held != w && p->pendingweapon != wp_nochange)
    {
        return;
    }
    cmd->buttons |= BT_ATTACK;
}

// The footwork of a fight: circling, at a distance that suits the weapon
// and the character.
static void Dance(player_t *p, bot_t *b, int skill, const mobj_t *enemy,
                  weapontype_t w, int *forward, int *side)
{
    const mobj_t *const mo = p->mo;
    const int dist = P_AproxDistance(enemy->x - mo->x, enemy->y - mo->y) >> FRACBITS;
    int near, far, want = 0;

    switch (w)
    {
        case wp_fist: case wp_chainsaw: near = 0;   far = 40;  break;
        case wp_shotgun:                near = 120; far = 420; break;
        case wp_supershotgun:           near = 90;  far = 260; break;
        case wp_missile:                near = 320; far = 800; break;
        case wp_bfg:                    near = 200; far = 500; break;
        default:                        near = 200; far = 650; break;
    }
    if (near > 0)
    {
        near += (1 - b->aggression) * 80;
        far += (1 - b->aggression) * 120;
    }

    if (leveltime >= b->strafe_until)
    {
        // mostly the other way than before, now and then not at all
        const int old = b->strafe_dir != 0 ? b->strafe_dir : Rand(2) ? 1 : -1;

        b->strafe_dir = Rand(100) < skills[skill].stands ? 0
                      : Rand(100) < 75 ? -old : old;
        b->strafe_until = leveltime + 12 + Rand(34);
    }
    // not into a wall, over an edge it cannot get back up, or slime
    if (b->strafe_dir != 0
     && !RoomTo(mo, b->strafe_dir > 0 ? ANG270 : ANG90))
    {
        b->strafe_dir = RoomTo(mo, b->strafe_dir > 0 ? ANG90 : ANG270)
                      ? -b->strafe_dir : 0;
    }

    if (dist < near)
    {
        want = -1;
    }
    else if (dist > far)
    {
        want = 1;
    }
    if (want != 0 && !RoomTo(mo, want > 0 ? 0 : ANG180))
    {
        want = 0;
    }
    *forward = want * forwardmove[1];
    *side = b->strafe_dir * sidemove[1];
}

void B_BuildTiccmd(ticcmd_t *cmd, int playernum)
{
    player_t *const p = &players[playernum];
    bot_t *const b = &bots[playernum];
    const int skill = BotSkill();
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

    // hurt: it knows by whom, and does not stay where it is
    if (p->health < b->health && p->attacker != NULL && p->attacker != mo
     && Hostile(p, p->attacker))
    {
        b->hurt_by = p->attacker;
        b->hurt_time = leveltime;
        if (b->enemy == NULL)
        {
            b->last_x = p->attacker->x;
            b->last_y = p->attacker->y;
            b->last_seen = leveltime;
            b->have_last = true;
            b->glance_until = leveltime + TICRATE;
        }
        if (skill > 0 && Rand(3) == 0)
        {
            b->strafe_until = leveltime;
        }
    }
    b->health = p->health;

    enemy = FindEnemy(p, b);
    if (enemy != b->enemy)
    {
        if (enemy != NULL)
        {
            const boolean again = enemy == b->foe
                               && leveltime - b->foe_seen < 2 * TICRATE;

            b->reaction = (skills[skill].reaction + Rand(skills[skill].reaction))
                          * b->quickness / (again ? 400 : 100);
            if (!again)
            {
                b->tracking = 0;
                b->aim_until = 0;
                b->aim_off = skills[skill].aim_error * (Rand(2) ? 1 : -1);
            }
            b->barrel = NULL;
            b->barrel_check = leveltime;
        }
        b->enemy = enemy;
    }

    if (enemy != NULL)
    {
        const fixed_t dist = P_AproxDistance(enemy->x - mo->x, enemy->y - mo->y);
        const weapontype_t w = BestWeapon(p, dist);
        const boolean melee = w == wp_fist || w == wp_chainsaw;
        const boolean untouchable = enemy->player != NULL
                                 && enemy->player->powers[pw_invulnerability];
        const boolean hurt = untouchable
            || (p->health + p->armorpoints / 3
                < (b->aggression == 2 ? 25 : b->aggression == 1 ? 35 : 45)
             && enemy->health > p->health && !p->powers[pw_invulnerability]);
        const boolean chase = !hurt
            && (melee || dist > (b->aggression == 2 ? 700 : 1100) * FRACUNIT);
        navgoal_t goal;
        boolean moving = false;
        int dodge;

        Shoot(p, b, cmd, skill, enemy, w);

        b->foe = enemy;
        b->foe_seen = b->last_seen = leveltime;
        b->last_x = enemy->x;
        b->last_y = enemy->y;
        b->have_last = true;
        b->glance_until = leveltime + 25;

        if (hurt != b->flee || chase != b->chase)
        {
            b->flee = hurt;
            b->chase = chase;
            b->ask_after = MIN(b->ask_after, leveltime + 5);
        }
        if (hurt)
        {
            // to health along the route, firing back, or else out of sight
            moving = Travel(p, b, cmd, skill, true, &forward, &side)
                  && (forward != 0 || side != 0);
            if (!moving)
            {
                if (leveltime >= b->cover_check && leveltime >= b->cover_until)
                {
                    b->cover_check = leveltime + 15;
                    if (FindCover(mo, enemy, &b->cover_x, &b->cover_y))
                    {
                        b->cover_until = leveltime + TICRATE;
                    }
                }
                if (leveltime < b->cover_until)
                {
                    MoveToward(mo, b->cover_x, b->cover_y, forwardmove[1],
                               &forward, &side);
                    moving = true;
                }
            }
        }
        else if (chase)
        {
            // along the route to the enemy, not straight at it, and not in
            // a straight line once it is near enough to be hit
            moving = Travel(p, b, cmd, skill, true, &forward, &side);
            if (moving && forward > 0 && skill > 0 && dist < 900 * FRACUNIT)
            {
                int f, s;

                Dance(p, b, skill, enemy, w, &f, &s);
                if (s != 0)
                {
                    side = s;
                }
            }
        }
        else if (w <= wp_pistol
              || (NAV_Goal(playernum, &goal) && goal.mo != NULL
               && MobjExists(goal.mo) && (goal.mo->flags & MF_SPECIAL)
               && P_AproxDistance(goal.mo->x - mo->x, goal.mo->y - mo->y)
                  < 320 * FRACUNIT))
        {
            // to a better weapon, or what it had nearly reached
            moving = Travel(p, b, cmd, skill, true, &forward, &side)
                  && (forward != 0 || side != 0);
        }
        if (!moving)
        {
            Dance(p, b, skill, enemy, w, &forward, &side);
        }

        // sidestep what is coming at it (better bots see it sooner)
        if (skill > 0 && (dodge = IncomingMissile(mo)) != 0)
        {
            b->dodge_dir = dodge;
            b->dodge_until = leveltime + 8 + skill * 2;
        }
        if (leveltime < b->dodge_until)
        {
            if (!RoomTo(mo, b->dodge_dir > 0 ? ANG270 : ANG90)
             && RoomTo(mo, b->dodge_dir > 0 ? ANG90 : ANG270))
            {
                b->dodge_dir = -b->dodge_dir;
            }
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
        b->tracking = MAX(b->tracking - 2, 0);
        // on its way, but facing where the enemy was, or who shot at it
        if (skill > 0 && leveltime < b->glance_until && b->have_last)
        {
            TurnTo(cmd, p, R_PointToAngle2(mo->x, mo->y, b->last_x, b->last_y),
                   skills[skill].turn);
            Travel(p, b, cmd, skill, true, &forward, &side);
        }
        else if (!Travel(p, b, cmd, skill, false, &forward, &side))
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
