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
//  [Daniel DOOM] The 1993 alphas' maps (0.3, 0.4, 0.5) played in this
//  engine: their DOOM.WAD is converted into a PWAD of release-format
//  maps (with nodes built here), wall textures and flats, loaded over a
//  Doom IWAD.
//

#ifndef __ALPHA_CONV__
#define __ALPHA_CONV__

#include "doomtype.h"

// Set while the alpha maps are being played.
extern boolean alphamaps;

// Convert the alpha's DOOM.WAD (after the IWAD has been loaded: its
// palette is used) into a PWAD in the config folder; returns its path,
// or NULL with a message printed.
char *ALPHA_Convert(const char *alphawad);

// The map after episode/map in the alpha's own order: false after the
// last one.
boolean ALPHA_NextMap(int episode, int map, int *nextepisode, int *nextmap);

// The alpha's own name for the map in this slot ("E1M10", "MENUMAP"),
// or NULL.
const char *ALPHA_MapName(int episode, int map);

// The alpha's version: 3, 4 or 5 (0 when not playing the alphas).
int ALPHA_Version(void);

#endif
