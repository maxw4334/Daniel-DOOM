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
//  [Daniel DOOM] Local multiplayer: the Multiplayer menu's settings,
//  split screen and bots, and the score.
//

#ifndef __MP_GAME__
#define __MP_GAME__

#include "d_player.h"
#include "d_ticcmd.h"

// the Multiplayer menu's settings (kept in the config file)
extern int mp_mode;         // 0 co-op, 1 deathmatch, 2 altdeath,
                            // 3 team deathmatch, 4 team altdeath
extern int mp_humans;       // players at this PC, 1 to 4 (split screen)
extern int mp_bots;         // 0 .. MAXPLAYERS - mp_humans
extern int mp_botskill;     // 0 easy .. 3 nightmare
extern int mp_fraglimit;    // 0 none
extern int mp_timelimit;    // minutes, 0 none (deathmatch)
extern int mp_exits;        // deathmatch: exits end it, limits or not
extern int mp_monsters;     // monsters in deathmatch
extern int mp_skill;        // sk_baby .. sk_nightmare
extern int mp_map;          // episode * 100 + map
extern int mp_friendlyfire; // players on one side can hurt each other
extern int mp_teamsplit;    // team games: 0 the players at this PC
                            // together, 1 in turn red and blue
extern int mp_splitlayout;  // two players: 0 top and bottom, 1 side by side

// Players 2 to 4's own settings (by player number; player 1 has the main
// options).  0: as player 1.
typedef struct
{
    int turn, look;     // stick sensitivity, 1 up
    int invert;         // 1 not inverted, 2 inverted
    int fov;            // degrees
    int crosshair;      // 1 off, 2 and up: shape + 2
} mp_player_t;

extern mp_player_t mp_player[MAXHUMANS];

void MP_BindVariables(void);

// The menu's Start Game: a new game with these settings at the next tic.
void MP_StartGame(void);
// G_DoNewGame: apply a pending MP_StartGame, or go back to one player.
void MP_SetupNewGame(void);
// -splitscreen / -bots on the command line, before the game starts
void MP_CommandLine(void);

// saved games keep the local setup (p_extsaveg.c)
boolean MP_SaveInfo(int *humans, int *bots, int *mode, int *layout,
                    int *teams);
void MP_BeginLoad(void);
void MP_SetLoadInfo(int humans, int bots, int mode, int layout, int teams);
void MP_FinishLoad(void);

// LAN: start again as the host, or find a host on the LAN and join it
void MP_HostLAN(void);
void MP_JoinLAN(void);
// join the host at an address ("192.168.1.20", or with ":port")
void MP_JoinAddress(const char *address);
extern char *mp_address;

boolean MP_Active(void);        // a local multiplayer game is on
boolean MP_IsBot(int playernum);
const char *MP_PlayerName(int playernum);

// the score
void MP_ResetScores(void);
void MP_PlayerKilled(int victim, int killer);   // killer -1: the world
int MP_Frags(int playernum);    // kills of others minus suicides
int MP_Deaths(int playernum);
int MP_Suicides(int playernum);
int MP_Rank(int playernum);     // 1 = leading
void MP_Ticker(void);           // frag limit
void MP_SetNetFragLimit(int limit); // a LAN game's, from the host
// and its teams (1), friendly fire (2), exits do not end the match (4), and
// how many of its PLAYERS are bots, the last ones (bits 4 to 6)
void MP_SetNetGame(int flags, int total);
boolean MP_Hosting(void);       // this program runs the LAN game's server
boolean MP_HasBots(void);       // here or in a LAN game
boolean MP_ExitsOff(void);      // the map's exits do not end this game
boolean MP_FreshStart(void);    // each map starts with a pistol
// the campaign so far: every level finished since the game was started
typedef struct
{
    int kills, items, secrets, deaths, frags;
} mp_totals_t;
extern mp_totals_t mp_totals[MAXPLAYERS];
extern mp_totals_t mp_totals_max;   // what the levels held (kills, items, secrets)
extern int mp_totals_levels;
// how everyone shot and fared: this level, and the levels before it
typedef struct
{
    int shots, hits;    // attacks with ammunition, and those that hit a foe
    int dealt, taken;   // damage to foes; damage from anything
    int friendly;       // damage to one's own side
    int streak, best;   // kills since the last death, and the most so far
} mp_stats_t;
extern mp_stats_t mp_stats[MAXPLAYERS];
extern mp_stats_t mp_stats_before[MAXPLAYERS];
void MP_Shot(player_t *player);
void MP_Spray(mobj_t *ball);    // the BFG's rays: BALL's, until NULL
void MP_Damage(mobj_t *target, mobj_t *inflictor, mobj_t *source, int damage);
void MP_Killed(mobj_t *target, mobj_t *source);
int MP_HitRate(const mp_stats_t *s);    // percent, -1: no shots
void MP_AddStats(mp_stats_t *to, const mp_stats_t *from);
void MP_LevelStart(void);
void MP_LevelDone(void);
void MP_GetDeaths(int *out);        // for saved games
void MP_SetDeaths(const int *in);
// teams
boolean MP_Teams(void);         // a team game is on
int MP_Team(int playernum);     // 0 red, 1 blue
const char *MP_TeamName(int team);
int MP_TeamFrags(int team);
boolean MP_Allies(int a, int b);    // on the same side (co-op: always)
boolean MP_FriendlyFire(void);
int MP_ColorIndex(int playernum);   // the player's colour, 0 to 7
int MP_FragLimit(void);         // the one in force, 0 none

// the bots' ticcmds
void B_BuildTiccmd(ticcmd_t *cmd, int playernum);
void B_LevelStart(void);
void MP_HeardNoise(mobj_t *emitter); // a player fired: bots hear it

#endif
