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
extern int mp_mode;         // 0 co-op, 1 deathmatch, 2 altdeath
extern int mp_humans;       // players at this PC, 1 or 2 (split screen)
extern int mp_bots;         // 0 .. MAXPLAYERS - mp_humans
extern int mp_botskill;     // 0 easy .. 3 nightmare
extern int mp_fraglimit;    // 0 none
extern int mp_timelimit;    // minutes, 0 none (deathmatch)
extern int mp_monsters;     // monsters in deathmatch
extern int mp_skill;        // sk_baby .. sk_nightmare
extern int mp_map;          // episode * 100 + map

void MP_BindVariables(void);

// The menu's Start Game: a new game with these settings at the next tic.
void MP_StartGame(void);
// G_DoNewGame: apply a pending MP_StartGame, or go back to one player.
void MP_SetupNewGame(void);
// -splitscreen / -bots on the command line, before the game starts
void MP_CommandLine(void);

// LAN: start again as the host, or find a host on the LAN and join it
void MP_HostLAN(void);
void MP_JoinLAN(void);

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

// the bots' ticcmds
void B_BuildTiccmd(ticcmd_t *cmd, int playernum);
void B_LevelStart(void);

#endif
