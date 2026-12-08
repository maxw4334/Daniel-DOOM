//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//   [Daniel DOOM] SNES Doom from its cartridge ROM.
//

#ifndef __SNES_CONV__
#define __SNES_CONV__

#include "doomtype.h"

extern boolean snesmode;

// Whether PATH is a SNES Doom ROM (.sfc/.smc, with or without a copier
// header).
boolean SNES_IsRom(const char *path);

// The ROM's levels as a WAD to load over DOOM.WAD (written to the config
// folder once, then reused); DOOMWAD gives the palette for the floors.
char *SNES_PrepareWad(const char *rompath, const char *doomwad);

// Whether SNES Doom has ExMy (it left out five levels and episode 4).
boolean SNES_HasMap(int episode, int map);

#endif
