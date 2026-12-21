//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//    [Daniel DOOM] The launcher window (Windows).
//

#ifndef __LAUNCHER_H__
#define __LAUNCHER_H__

// Show the launcher until it is closed or has started a game.
int Launcher_Main(void);

// Provided by the game (d_launch.c): every IWAD found, one a line as
// path, mission and name with tabs between, UTF-8; to be freed.
char *D_ListIWADs(void);

#endif
