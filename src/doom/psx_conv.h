//
// Daniel DOOM: PlayStation Doom support.
//
// Converts the data on a PlayStation Doom disc (an extracted folder, a
// .cue/.bin image or an .iso) into a Doom-format IWAD cached in the
// config directory, built on top of the player's own DOOM2.WAD for the
// menus, status bar and sounds.  Nothing from either game is shipped.
//
// File formats follow PsyDoom by Darragh Coy (GPLv3),
// https://github.com/BodbDearg/PsyDoom
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//

#ifndef __PSX_CONV__
#define __PSX_CONV__

#include "doomtype.h"

#define PSX_NUMMAPS 59
#define PSX_NUMREGULAR 54

// COLORMAP rows brighter than row 0 (1.25x) in PSX mode, up to 2x.
#define PSX_OVERROWS 19

// The COLORMAP row for a light level (0-255) at a PSX light intensity
// (64-160, distance based); may be negative (overbright).
int PSX_LightRow(int lightlevel, int intensity);

// Bytes in one COLORMAP set: overbright rows, 32 rows, invulnerability
// and black.  PSXCMAPS holds 256 of them, one per light colour.
#define PSX_CMAPSIZE ((PSX_OVERROWS + 34) * 256)

// The coloured sets are loaded ('colormaps' points into the white one).
extern boolean psxcolored;

// Reads the map's sector colours from its PSXDATA lump (the lump after
// BLOCKMAP); call after P_LoadSectors.
void PSX_LoadSectorColors(int maplump);

// PlayStation line flag: the middle texture is drawn at 50%.  Copied into
// line_t flags (unused by Doom) after P_LoadLineDefs.
#define ML_PSXTRANSLUCENT 0x400
void PSX_LoadLineFlags(void);

// A map thing's full PlayStation flags (0x20-0x80: blend mode).
int PSX_ThingFlags(int index);

// Semi-transparency, as PSXBLEND tables [background * 256 + foreground]:
// 0 = 50%, 1 = additive, 2 = subtractive ("nightmare"), 3 = additive 25%.
#define PSX_BLEND_SUB 2
extern const byte *psxblend;
void PSX_LoadBlend(void);
struct mobj_s;
int PSX_BlendMode(const struct mobj_s *mo);    // -1: drawn solid

// Builds (or reuses) the converted IWAD.  'src' is the folder, .cue,
// .bin or .iso; 'doom2' is the path to DOOM2.WAD.  Returns the path of
// the converted WAD (malloc'd); calls I_Error on failure.
char *PSX_PrepareIWAD(const char *src, const char *doom2);

// A folder holding PlayStation Doom (extracted, or a disc image) beside
// the program or in the config folder: psx, psxdoom or iwads/psx.
// Returns NULL if there is none.
char *PSX_FindDisc(void);

// Per-map information from the PSXINFO lump, filled by PSX_LoadInfo().
typedef struct
{
    char name[32];
    char sky[9];
    int music;      // PSX music track (MUSLEVxx)
    int cluster;    // 1 = Ultimate Doom part, 2 = Doom II part
} psxmapinfo_t;

extern boolean psxmode;
extern psxmapinfo_t psxmaps[PSX_NUMMAPS + 1];
extern byte psxlights[256][3];

void PSX_LoadInfo(void);

// Level flow.  psxsecretmap is the tag of the secret exit line used.
extern int psxsecretmap;
int PSX_Cluster(int map);
int PSX_NextMap(int map, boolean secret);
boolean PSX_FinaleAfter(int map, int next);

// [Daniel DOOM] 0: not a converted PlayStation WAD; 1: one from this
// version of the converter; 2: one from an older version.
int PSX_ConvertedWad(const char *path);

// [Daniel DOOM] DOOM2.WAD's path, and a 64x64 flat from it (NULL if
// it is not there).
void PSX_SetDoom2Path(const char *path);
const byte *PSX_Doom2Flat(const char *name);

#endif
