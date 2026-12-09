//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//   [Daniel DOOM] Atari Jaguar, Sega 32X and Game Boy Advance Doom from
//   their cartridge ROMs.
//

#ifndef __JAG_CONV__
#define __JAG_CONV__

#include "doomtype.h"

typedef enum
{
    JAG_NONE,
    JAG_JAGUAR,
    JAG_32X,
    JAG_GBA,
} jagconsole_t;

// Which console's Doom is being played (JAG_NONE: none of them).
extern jagconsole_t jagmode;

// The Jaguar and GBA carts hold the Jaguar's status bar (40 rows).
#define JAG_OWNBAR (jagmode == JAG_JAGUAR || jagmode == JAG_GBA)

// Which console's Doom ROM PATH is, if any.
jagconsole_t JAG_RomType(const char *path);

// The ROM's levels and art as a WAD to load over DOOM2.WAD (written to
// the config folder once, then reused).  DOOM2WAD lends the font the
// intermission level names are drawn in.
char *JAG_PrepareWad(const char *rompath, const char *doom2wad);

// The console's name, for messages ("Atari Jaguar").
const char *JAG_ConsoleName(jagconsole_t c);

// Level names, the next map, the sky and where the game ends.
void JAG_SetLevelNames(void);
boolean JAG_HasMap(int map);
int JAG_NextMap(int map, boolean secret);
boolean JAG_FinaleAfter(int map);
const char *JAG_Sky(int map);
const char *JAG_FinaleText(void);

#endif
