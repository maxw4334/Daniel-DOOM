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
//    [Daniel DOOM] Change Game: pick the game, version and mods, then the
//    game starts again with them.  The choice is kept in the config, and
//    a start without -iwad uses it.
//

#ifndef __D_LAUNCH__
#define __D_LAUNCH__

#include "doomtype.h"

#define LAUNCH_MAX_MODS 8

// Config variables.
extern char *launcher_game;     // IWAD path, "" for the usual search
extern char *launcher_version;  // -gameversion name, "" for automatic
extern char *launcher_mods;     // mod file names, separated by '|'

void D_BindLauncherVariables(void);

// At start-up, before the IWAD is looked for: with no -iwad given, add
// the arguments for the saved choice.
void D_ApplyLauncherChoice(void);

// True where the game can start itself again (desktop builds).
boolean D_CanRelaunch(void);

// The menu page's state.
void D_LauncherOpen(void);              // scan games and mods
int D_LauncherNumGames(void);
const char *D_LauncherGameName(int i);
int D_LauncherGame(void);
void D_LauncherCycleGame(int dir);
const char *D_LauncherVersionName(void);
void D_LauncherCycleVersion(int dir);
int D_LauncherNumMods(void);
const char *D_LauncherModName(int i);
boolean D_LauncherModOn(int i);
void D_LauncherToggleMod(int i);

// Save the choice and start again (or, on phones and the web, go back to
// the game picker).
void D_LauncherStart(void);

#endif
