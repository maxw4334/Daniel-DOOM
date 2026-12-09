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
//   [Daniel DOOM] SNES Doom: its 22 levels read from the cartridge ROM
//   and written out as Doom maps, in a WAD loaded over DOOM.WAD.
//
//   The ROM keeps each level in the Reality Engine's own form (the
//   format Sculptured Software's converter made from id's WADs): BSP
//   nodes, areas (subsectors), vertexes, lines, segments, reject and
//   faces in one block; sectors, objects, blockmap and the door, floor,
//   ceiling, stair and lift lists in another.  Most of it maps straight
//   back: line types and tags are Doom's own; faces become sidedefs;
//   areas, segments and nodes become SSECTORS, SEGS and NODES, so no
//   node builder is needed.  The SNES draws floors and ceilings in one
//   colour each, so each colour used becomes a flat of that colour.
//
//   Nothing here is copied from the DOOM-FX sources; their published
//   structure definitions were used as documentation of the formats.
//

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crispy.h"
#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"
#include "snes_conv.h"
#include "i_sound.h"
#include "snes_spc/snes_apu.h"
#include "m_config.h"
#include "z_zone.h"

boolean snesmode = false;

#define VERSION 7
#define NUM_LEVELS 27       // E1M1..E3M9; five have no data on the SNES
#define ROM_SIZE 0x200000
#define VERTEX_BASE 0x3bb6  // vertex references are RAM addresses

// The 63 wall textures the SNES carries, by number (a face stores 2n),
// named as the PC textures they were made from.
static const char *const snes_walls[63] = {
    "SKY1", "SKY2", "BIGDOOR2", "BIGDOOR7", "BROWN1", "COMP2",
    "COMPTILE", "COMPUTE1", "DOOR3", "DOORBLU", "DOORRED", "DOORTRAK",
    "DOORYEL", "EXITDOOR", "EXITSIGN", "FIREWALL", "GRAY4", "GRAYBIG",
    "GSTONE1", "GSTSATYR", "GSTVINE2", "ICKWALL1", "LITE5", "MARBFAC3",
    "MARBLE3", "METAL1", "PIPE4", "ROCKRED3", "SKINLOW", "SKULWAL3",
    "SLADWALL", "STARG2", "STARTAN2", "STARTAN3", "STEP2", "STEPLAD1",
    "STONE2", "SUPPORT2", "SW1BRN2", "SW1BRNGN", "SW1EXIT", "SW1GARG",
    "SW1GRAY", "SW1GSTON", "SW1HOT", "SW1PIPE", "SW1SLAD", "SW1WOOD",
    "SW2BRN2", "SW2BRNGN", "SW2EXIT", "SW2GARG", "SW2GRAY", "SW2GSTON",
    "SW2HOT", "SW2PIPE", "SW2SLAD", "SW2WOOD", "TEKWALL5", "WOOD3",
    "WOOD4", "WOOD5", "WOODSKUL",
};

// The 232 pictures of things, in the cartridge's order, by the PC sprite
// lump each was drawn from (the SNES keeps one view of most monsters).
static const char *const snes_images[232] = {
    "PLAYA1", "PLAYA3A7", "PLAYA5", "PLAYB1", "PLAYB3B7", "PLAYB5", "PLAYC1",
    "PLAYC3C7", "PLAYC5", "PLAYD1", "PLAYD3D7", "PLAYD5", "PLAYE1", "PLAYE3E7",
    "PLAYE5", "PLAYF1", "PLAYF3F7", "PLAYF5", "PLAYG1", "PLAYG3G7", "PLAYG5",
    "PLAYH0", "PLAYI0", "PLAYJ0", "PLAYK0", "PLAYN0", "POSSA1", "POSSB1",
    "POSSC1", "POSSD1", "POSSE1", "POSSF1", "POSSG1", "POSSH0", "POSSI0",
    "POSSJ0", "POSSK0", "POSSL0", "POSSU0", "SPOSA1", "SPOSB1", "SPOSC1",
    "SPOSD1", "SPOSE1", "SPOSF1", "SPOSG1", "SPOSH0", "SPOSI0", "SPOSJ0",
    "SPOSK0", "SPOSL0", "TROOA1", "TROOB1", "TROOC1", "TROOD1", "TROOE1",
    "TROOF1", "TROOG1", "TROOH1", "TROOI0", "TROOJ0", "TROOK0", "TROOL0",
    "TROOM0", "TROOU0", "SARGA1", "SARGB1", "SARGC1", "SARGD1", "SARGE1",
    "SARGF1", "SARGG1", "SARGH1", "SARGI0", "SARGK0", "SARGL0", "SARGN0",
    "HEADA1", "HEADB1", "HEADC1", "HEADD1", "HEADE1", "HEADF1", "HEADH0",
    "HEADJ0", "HEADK0", "HEADL0", "SKULA1", "SKULB1", "SKULC1", "SKULD1",
    "SKULE1", "SKULF0", "SKULH0", "SKULI0", "BOSSA1", "BOSSB1", "BOSSC1",
    "BOSSD1", "BOSSE1", "BOSSF1", "BOSSG1", "BOSSH1", "BOSSI0", "BOSSJ0",
    "BOSSK0", "BOSSL0", "BOSSM0", "CYBRA1", "CYBRB1", "CYBRC1", "CYBRD1",
    "CYBRE1", "CYBRF1", "CYBRG1", "CYBRI0", "CYBRJ0", "CYBRK0", "CYBRO0",
    "CYBRP0", "SPIDA1", "SPIDB1", "SPIDC1", "SPIDG1", "SPIDH1", "SPIDI1",
    "SPIDK0", "SPIDM0", "SPIDO0", "SPIDS0", "SHOTA0", "CSAWA0", "MGUNA0",
    "LAUNA0", "PLASA0", "BFUGA0", "RKEYA0", "BKEYA0", "YKEYA0", "RSKUA0",
    "BSKUA0", "YSKUA0", "BPAKA0", "CLIPA0", "AMMOA0", "SHELA0", "SBOXA0",
    "ROCKA0", "BROKA0", "CELLA0", "CELPA0", "STIMA0", "MEDIA0", "BON1B0",
    "BON1C0", "BON1D0", "BON1C0", "BON2A0", "BON2B0", "BON2D0", "BON2B0",
    "ARM1A0", "ARM2A0", "SOULA0", "SOULC0", "SOULD0", "SOULC0", "PINVA0",
    "PINVC0", "PINVD0", "PINVC0", "PSTRA0", "PINSA0", "PINSC0", "PINSD0",
    "PINSC0", "SUITA0", "PMAPA0", "PMAPB0", "PMAPC0", "PMAPB0", "PVISA0",
    "PVISB0", "BAR1A0", "BAR1B0", "BEXPC0", "BEXPD0", "BEXPE0", "COLUA0",
    "CBRAA0", "ELECA0", "FSKUA0", "FSKUB0", "FSKUC0", "FSKUB0", "TRE1A0",
    "CANDA0", "TREDA0", "TREDB0", "TREDC0", "TREDD0", "COL2A0", "SMITA0",
    "POL4A0", "SMBTA0", "SMBTB0", "SMBTC0", "SMBTD0", "BAL1A0", "BAL1B0",
    "BAL1C0", "BAL1D0", "BAL1E0", "BAL2A0", "BAL2B0", "BAL2C0", "BAL2D0",
    "BAL2E0", "BAL7A1A5", "BAL7B1B5", "BAL7C0", "BAL7D0", "BAL7E0", "MISLA5",
    "MISLB0", "MISLC0", "MISLD0", "PLSEA0", "PLSEB0", "PLSEC0", "PLSED0",
    "PLSEE0",
};

// SNES object type -> Doom thing type, and whether an angle is stored
static const struct { short doomednum; boolean angle; } snes_things[64] = {
    { 1, true },
    { 2, true },
    { 3, true },
    { 4, true },
    { 11, true },
    { 14, true },
    { 3004, false },
    { 9, false },
    { 3001, false },
    { 3002, false },
    { 3005, false },
    { 3006, false },
    { 3003, false },
    { 16, false },
    { 7, false },
    { 2001, false },
    { 2005, false },
    { 2002, false },
    { 2003, false },
    { 2004, false },
    { 2006, false },
    { 13, false },
    { 5, false },
    { 6, false },
    { 38, false },
    { 39, false },
    { 40, false },
    { 8, false },
    { 2007, false },
    { 2048, false },
    { 2008, false },
    { 2049, false },
    { 2010, false },
    { 2046, false },
    { 2047, false },
    { 17, false },
    { 2011, false },
    { 2012, false },
    { 2014, false },
    { 2015, false },
    { 2018, false },
    { 2019, false },
    { 2013, false },
    { 2022, false },
    { 2023, false },
    { 2024, false },
    { 2025, false },
    { 2026, false },
    { 2045, false },
    { 2035, false },
    { 2028, false },
    { 10, false },
    { 20, false },
    { 21, false },
    { 27, false },
    { 30, false },
    { 34, false },
    { 35, false },
    { 42, false },
    { 43, false },
    { 44, false },
    { 47, false },
    { 48, false },
    { 55, false },
};

typedef struct
{
    byte *data;
    int size, alloc;
} buf_t;

static void B_Add(buf_t *b, const void *p, int n)
{
    if (b->size + n > b->alloc)
    {
        b->alloc = (b->size + n) * 2 + 4096;
        b->data = I_Realloc(b->data, b->alloc);
    }
    memcpy(b->data + b->size, p, n);
    b->size += n;
}

static void B_Short(buf_t *b, int v)
{
    byte x[2] = { v & 0xff, (v >> 8) & 0xff };

    B_Add(b, x, 2);
}

static void B_Name(buf_t *b, const char *name)
{
    char n[8];

    memset(n, 0, 8);
    strncpy(n, name, 8);
    B_Add(b, n, 8);
}

typedef struct
{
    char name[9];
    buf_t b;
} lump_t;

static lump_t *lumps;
static int numlumps, alloclumps;

// Room for n more lumps, so pointers NewLump hands out stay valid until
// then.
static void ReserveLumps(int n)
{
    if (numlumps + n > alloclumps)
    {
        alloclumps = (numlumps + n) * 2 + 64;
        lumps = I_Realloc(lumps, alloclumps * sizeof(lump_t));
    }
}

static buf_t *NewLump(const char *name)
{
    ReserveLumps(1);
    memset(&lumps[numlumps], 0, sizeof(lump_t));
    M_StringCopy(lumps[numlumps].name, name, 9);
    return &lumps[numlumps++].b;
}

static const byte *rom;

static int U8(int at) { return rom[at]; }
static int U16(int at) { return rom[at] | (rom[at + 1] << 8); }
static int S16(int at) { return (short) U16(at); }
static int U24(int at) { return U16(at) | (rom[at + 2] << 16); }

// A ROM address in banks $40-$5F (the SuperFX's linear view) as a file
// offset.
static int FileOffset(int bank, int low)
{
    return ((bank - 0x40) << 16) | (low & 0xffff);
}

// The level tables, found by their shape: 27 four-byte BSP pointers in
// which the five missing levels share one dummy address.
static int FindLevelTables(void)
{
    int at;

    for (at = 0; at + 27 * 4 < ROM_SIZE; at += 2)
    {
        const int dummy = U24(at + 5 * 4);
        int i, ok = U8(at + 5 * 4 + 3) == 0;

        for (i = 0; ok && i < 27; i++)
        {
            const int v = U24(at + 4 * i), bank = v >> 16;
            const boolean missing = i == 5 || i == 10 || i == 13 || i == 15 || i == 22;

            ok = U8(at + 4 * i + 3) == 0 && bank >= 0x40 && bank < 0x60
              && (v == dummy) == missing;
        }
        if (ok)
        {
            return at;
        }
    }
    return -1;
}

// The palette: 14 blocks of 256 BGR555 colours, just before the table of
// palette animations (normal, radiation suit at +13 blocks, berserk...).
static int FindPalette(void)
{
    int at;

    for (at = 0; at + 12 < ROM_SIZE; at += 2)
    {
        if (U16(at + 2) == 0x7fff && U16(at + 4) == 0 && U16(at + 8) == 0x7fff
         && U16(at + 10) == 0 && ((U16(at + 6) - U16(at)) & 0xffff) == 13 * 512)
        {
            return at - 36 - 14 * 512;
        }
    }
    return -1;
}

typedef struct
{
    int bsp, root, areas, verts, nverts, lines, nlines, segs, nsegs;
    int reject, faces, sectors, nsectors, objects;
} level_t;

static boolean GetLevel(int table, int i, level_t *l)
{
    const int t = table;
    const int bsp = U24(t + 4 * i), sec = U24(t + 27 * 4 + 27 * 2 * 11 + 4 * i);
    const int ba = bsp >> 16, bb = sec >> 16;
    // the two-byte tables after the BSP pointers, in order
#define W(k) U16(t + 27 * 4 + 27 * 2 * (k) + 2 * i)
#define W2(k) U16(t + 27 * 4 + 27 * 2 * 11 + 27 * 4 + 27 * 2 * ((k) - 11) + 2 * i)

    if (bsp == U24(t + 5 * 4))
    {
        return false;
    }
    l->bsp = FileOffset(ba, bsp);
    l->root = W(0);
    l->areas = FileOffset(ba, W(1) + 0x8000);
    l->nverts = W(3);
    l->lines = FileOffset(ba, W(4));
    l->verts = l->lines - 4 * l->nverts;
    l->nlines = W(5);
    l->segs = FileOffset(ba, W(6) + 11);
    l->nsegs = W(8);
    l->reject = FileOffset(ba, W(9));
    l->faces = FileOffset(ba, W(10));
    l->sectors = FileOffset(bb, sec);
    l->nsectors = W2(11);
    l->objects = FileOffset(bb, W2(12));
#undef W
#undef W2
    return l->nverts > 0 && l->nverts < 4096 && l->nlines > 0
        && l->nlines < 4096 && l->nsectors > 0 && l->nsectors < 256;
}

static int Vert(int ref)
{
    return (ref - VERTEX_BASE) / 4;
}

static const byte *playpal;
static int palette;
static byte flatcolour[256];
static boolean flatused[256];

static int Nearest(int c)
{
    const int v = U16(palette + 2 * c);
    const int r = (v & 31) * 255 / 31, g = ((v >> 5) & 31) * 255 / 31,
              b = ((v >> 10) & 31) * 255 / 31;
    int k, best = 0, bestd = 1 << 30;

    for (k = 0; k < 256; k++)
    {
        const int dr = playpal[3 * k] - r, dg = playpal[3 * k + 1] - g,
                  db = playpal[3 * k + 2] - b;
        const int dd = dr * dr + dg * dg + db * db;

        if (dd < bestd)
        {
            bestd = dd;
            best = k;
        }
    }
    return best;
}

// The wall table: 63 offsets into the wall records that follow it.  A
// record holds the height, the width less one and, per column, a 24-bit
// pointer to the column's pixels (LoROM: bank, then $8000-$FFFF), stored
// bottom up and run-length coded (n < $80: n literal bytes; otherwise
// 256-n copies of the next byte); the two skies are stored raw.
static int FindWalls(void)
{
    const int n = arrlen(snes_walls);
    int at, i;

    for (at = 0; at + 2 * n < ROM_SIZE; at += 2)
    {
        boolean ok = U16(at) == 0;

        for (i = 0; ok && i < n - 1; i++)
        {
            const int e = at + 2 * n + U16(at + 2 * i);

            ok = U16(at + 2 * i + 2) > U16(at + 2 * i) && e + 2 < ROM_SIZE
              && U16(at + 2 * i + 2) - U16(at + 2 * i) == 2 + 3 * (U8(e + 1) + 1);
        }
        if (ok)
        {
            return at;
        }
    }
    return -1;
}

static void WallColumn(int ptr, int h, boolean raw, byte *out)
{
    int at = (ptr >> 16) * 0x8000 + (ptr & 0x7fff), y = 0;

    while (y < h && at < ROM_SIZE)
    {
        const int n = U8(at++);

        if (raw)
        {
            out[h - 1 - y++] = U8(at - 1);
        }
        else if (n < 0x80)
        {
            int k;

            for (k = 0; k < n && y < h; k++)
            {
                out[h - 1 - y++] = U8(at++);
            }
        }
        else
        {
            const int c = U8(at++);
            int k;

            for (k = 0; k < 256 - n && y < h; k++)
            {
                out[h - 1 - y++] = c;
            }
        }
    }
}

// The SNES walls as patches SNW00-SNW62 and one-patch textures under the
// PC names; this TEXTURE1 loads last, so its textures win.  The skies are
// widened to 256 columns: the SNES spreads 128 over a quarter turn.
static void AddWalls(int table)
{
    const int n = arrlen(snes_walls);
    byte map[256];
    buf_t *pnames, *texture;
    int i, numtex = n + 2, pos;

    for (i = 0; i < 256; i++)
    {
        map[i] = Nearest(i);
    }

    pnames = NewLump("PNAMES");
    {
        byte c[4] = { n, 0, 0, 0 };

        B_Add(pnames, c, 4);
    }
    for (i = 0; i < n; i++)
    {
        char name[9];

        M_snprintf(name, sizeof(name), "SNW%02d", i);
        B_Name(pnames, name);
    }

    // texture directory, then one maptexture_t of one patch each
    texture = NewLump("TEXTURE1");
    {
        byte c[4] = { numtex, 0, 0, 0 };

        B_Add(texture, c, 4);
    }
    pos = 4 + 4 * numtex;
    for (i = 0; i < numtex; i++)
    {
        byte c[4] = { pos & 0xff, pos >> 8, 0, 0 };

        B_Add(texture, c, 4);
        pos += 22 + 10;
    }
    // Texture 0 means "no texture" to the engine (the software sky
    // happens not to mind, the hardware renderer and walls do), so a
    // dummy goes first and SKY1 is texture 1.
    for (i = 0; i < numtex; i++)
    {
        const int t = i - 1;
        const int w = i == 0 ? 2 : t < n ? t : 1;  // SKY3 is SKY2's picture
        const int e = table + 2 * n + U16(table + 2 * w);
        const int width = (U8(e + 1) + 1) * (w < 2 ? 2 : 1);

        B_Name(texture, i == 0 ? "SNDUMMY" : t < n ? snes_walls[t] : "SKY3");
        B_Short(texture, 0);
        B_Short(texture, 0);
        B_Short(texture, width);
        B_Short(texture, U8(e));
        B_Short(texture, 0);
        B_Short(texture, 0);
        B_Short(texture, 1);
        B_Short(texture, 0);    // the patch at 0,0
        B_Short(texture, 0);
        B_Short(texture, w);
        B_Short(texture, 1);
        B_Short(texture, 0);
    }

    NewLump("PP_START");
    for (i = 0; i < n; i++)
    {
        const int e = table + 2 * n + U16(table + 2 * i);
        const int h = MIN(U8(e), 254), cols = U8(e + 1) + 1;
        const int width = cols * (i < 2 ? 2 : 1);
        char name[9];
        buf_t *b;
        byte col[256];
        int x, ofs = 8 + 4 * width;

        M_snprintf(name, sizeof(name), "SNW%02d", i);
        b = NewLump(name);
        B_Short(b, width);
        B_Short(b, h);
        B_Short(b, 0);
        B_Short(b, 0);
        for (x = 0; x < width; x++)
        {
            byte c[4] = { ofs & 0xff, (ofs >> 8) & 0xff, ofs >> 16, 0 };

            B_Add(b, c, 4);
            ofs += 4 + h + ((h + 127) / 128 - 1) * 4 + 1;
        }
        for (x = 0; x < width; x++)
        {
            const int src = i < 2 ? x / 2 : x;
            int y, k;

            WallColumn(U24(e + 2 + 3 * src), h, i < 2, col);
            for (y = 0; y < h; y += 128)
            {
                const int len = MIN(128, h - y);
                byte post[3] = { y, len, 0 };

                B_Add(b, post, 3);
                for (k = 0; k < len; k++)
                {
                    post[0] = map[col[y + k]];
                    B_Add(b, post, 1);
                }
                post[0] = 0;
                B_Add(b, post, 1);
            }
            {
                const byte end = 0xff;

                B_Add(b, &end, 1);
            }
        }
    }
    NewLump("PP_END");
}

// The table of pictures: offsets into records of height, width and one
// 24-bit column pointer per column.  A column runs bottom up: a non-zero
// byte is a pixel; 0 then n < $80 skips n pixels (0 ends the column); 0
// then n >= $80 then c repeats c 256-n times.
static int FindImages(void)
{
    const int n = arrlen(snes_images);
    int at, i;

    for (at = 0; at + 2 * n < ROM_SIZE; at += 2)
    {
        boolean ok = U16(at) == 0;

        for (i = 0; ok && i < n - 1; i++)
        {
            const int e = at + 2 * n + U16(at + 2 * i);

            ok = U16(at + 2 * i + 2) > U16(at + 2 * i) && e + 2 < ROM_SIZE
              && U16(at + 2 * i + 2) - U16(at + 2 * i) == 2 + 3 * U8(e + 1);
        }
        if (ok)
        {
            return at;
        }
    }
    return -1;
}

static void ImageColumn(int ptr, int h, byte *out)
{
    int at = (ptr >> 16) * 0x8000 + (ptr & 0x7fff), y = 0;

    memset(out, 0, h);
    while (y < h && at + 2 < ROM_SIZE)
    {
        const int c = U8(at++);
        int n;

        if (c != 0)
        {
            out[h - 1 - y++] = c;
            continue;
        }
        n = U8(at++);
        if (n == 0)
        {
            break;
        }
        if (n < 0x80)
        {
            y += n;
        }
        else
        {
            const int v = U8(at++);

            for (; n < 256 && y < h; n++)
            {
                out[h - 1 - y++] = v;
            }
        }
    }
}

// DOOM.WAD, read whole: its sprites give the names and offsets.
static byte *pcwad;
static int pcwadsize;

static int PcInt(int at)
{
    return pcwad[at] | (pcwad[at + 1] << 8) | (pcwad[at + 2] << 16) | (pcwad[at + 3] << 24);
}

// Picture i under the name of a PC sprite lump; the offsets follow the PC
// sprite's, scaled where the SNES picture is smaller.
static void AddImage(int table, int i, const char *name, const byte *pc,
                     const byte *map)
{
    const int n = arrlen(snes_images);
    const int e = table + 2 * n + U16(table + 2 * i);
    const int h = U8(e), w = U8(e + 1);
    const int pw = (short) (pc[0] | (pc[1] << 8)), ph = (short) (pc[2] | (pc[3] << 8));
    const int pl = (short) (pc[4] | (pc[5] << 8)), pt = (short) (pc[6] | (pc[7] << 8));
    buf_t *b = NewLump(name);
    byte col[256];
    int x, y, start;

    B_Short(b, w);
    B_Short(b, h);
    B_Short(b, pw > 0 ? (pl * w + pw / 2) / pw : w / 2);
    B_Short(b, ph > 0 ? (pt * h + ph / 2) / ph : h);
    start = b->size;
    for (x = 0; x < w; x++)
    {
        B_Add(b, "\0\0\0\0", 4);    // filled in below
    }
    for (x = 0; x < w; x++)
    {
        const int ofs = b->size;

        b->data[start + 4 * x] = ofs & 0xff;
        b->data[start + 4 * x + 1] = (ofs >> 8) & 0xff;
        b->data[start + 4 * x + 2] = (ofs >> 16) & 0xff;
        ImageColumn(U24(e + 2 + 3 * x), h, col);
        for (y = 0; y < h; )
        {
            int len = 0, k;
            byte post[3];

            if (col[y] == 0)
            {
                y++;
                continue;
            }
            while (y + len < h && col[y + len] != 0 && len < 128)
            {
                len++;
            }
            post[0] = y; post[1] = len; post[2] = 0;
            B_Add(b, post, 3);
            for (k = 0; k < len; k++)
            {
                post[0] = map[col[y + k]];
                B_Add(b, post, 1);
            }
            post[0] = 0;
            B_Add(b, post, 1);
            y += len;
        }
        {
            const byte end = 0xff;

            B_Add(b, &end, 1);
        }
    }
}

static void AddWeapons(const byte *map);

// Each PC sprite lump of a frame the SNES has gets the SNES picture of the
// nearest view (most monsters: the front, from every side).
static void AddSprites(int table)
{
    const int n = arrlen(snes_images);
    const int count = PcInt(4), dir = PcInt(8);
    byte map[256];
    boolean inside = false;
    int i, k;

    for (i = 0; i < 256; i++)
    {
        map[i] = Nearest(i);
    }
    NewLump("SS_START");
    for (i = 0; i < count && dir + 16 * i + 16 <= pcwadsize; i++)
    {
        const byte *e = pcwad + dir + 16 * i;
        const int pos = PcInt(dir + 16 * i);
        char name[9];
        int best = -1, bestd = 99;

        memcpy(name, e + 8, 8);
        name[8] = 0;
        if (!strcasecmp(name, "S_START") || !strcasecmp(name, "SS_START"))
        {
            inside = true;
            continue;
        }
        if (!strcasecmp(name, "S_END") || !strcasecmp(name, "SS_END"))
        {
            inside = false;
            continue;
        }
        if (!inside || strlen(name) < 6 || pos + 8 > pcwadsize)
        {
            continue;
        }
        for (k = 0; k < n; k++)
        {
            const char *s = snes_images[k];
            int d;

            if (strncasecmp(s, name, 5))
            {
                continue;
            }
            d = s[5] == '0' || name[5] == '0' ? 0 : abs(s[5] - name[5]);
            d = MIN(d, 8 - d);
            if (d < bestd)
            {
                bestd = d;
                best = k;
            }
        }
        if (best >= 0)
        {
            AddImage(table, best, name, pcwad + pos, map);
        }
    }
    AddWeapons(map);
    NewLump("SS_END");
}

// The weapons are SNES hardware sprites: per weapon a table of frames
// (character-stream offset, OAM-list offset), the OAM lists (count, then
// flags %vhppccc1, x, y per 8x8 tile), a stream of tile numbers with
// runs and back references, and the 4bpp tiles, coloured by the object
// half of the palette.  Addresses as on the USA cartridge; each is
// checked before use.
static const struct
{
    int tiles, cut, frames;
    const char *names[6];
} snes_weapons[] = {
    { 0x1df63f, 0x1ffbe1, 4, { "PUNGA0", "PUNGB0", "PUNGC0", "PUNGD0" } },
    { 0x1f711d, 0x15feac, 4, { "PISGA0", "PISGB0", "PISGC0", "PISFA0" } },
    { 0x1ecaed, 0x14fd54, 6, { "SHTGA0", "SHTGB0", "SHTGC0", "SHTGD0", "SHTFA0", "SHTFB0" } },
    { 0x1f238e, 0x18fe8e, 4, { "SAWGC0", "SAWGD0", "SAWGA0", "SAWGB0" } },
    { 0x1fbe88, 0x1ffce8, 4, { "CHGGA0", "CHGGB0", "CHGFA0", "CHGFB0" } },
    { 0x1f4b66, 0x1ff7d7, 6, { "MISGA0", "MISGB0", "MISFA0", "MISFB0", "MISFC0", "MISFD0" } },
    { 0x1f649d, 0x11fe29, 4, { "PLSGA0", "PLSGB0", "PLSFA0", "PLSFB0" } },
    { 0x1fb468, 0x17febf, 3, { "BFGGA0", "BFGFA0", "BFGFB0" } },
};

#define MAX_OAMS 64
#define PIX(x, y) pix[((y) * 6 / 7) * 256 + (x) * 2 / 3]

// The tile numbers of n OAMs, from the stream at cd + at.
static boolean WeaponTiles(int cd, int at, int n, int *out)
{
    int mode = 0, reps = 0, dups = -1, last = 0, got = 0, sp = 0, guard = 0;
    int stack[32][2];

    while (got < n)
    {
        int code, a;

        if (++guard > 4096 || cd + at + 2 >= ROM_SIZE)
        {
            return false;
        }
        if (mode != 0)
        {
            if (reps == 0)
            {
                mode = 0;
                continue;
            }
            reps--;
            out[got++] = mode == 1 ? ++last : mode == 2 ? last : 0;
            continue;
        }
        if (dups == 0)
        {
            if (sp == 0)
            {
                return false;
            }
            sp--;
            at = stack[sp][0];
            dups = stack[sp][1];
            continue;
        }
        code = U8(cd + at);
        if (code < 0xc0)                        // one tile
        {
            last = (code << 8) | U8(cd + at + 1);
            if (dups >= 0)
            {
                dups--;
            }
            at += 2;
            out[got++] = last;
            continue;
        }
        if (code < 0xe0 || code >= 0xfc)        // repeat earlier tiles
        {
            if (code < 0xe0)
            {
                a = (code & 0x1f) + 2;
                at += 1;
            }
            else
            {
                a = (((code & 3) << 8) | U8(cd + at + 1)) + 34;
                at += 2;
            }
            if (dups >= 0)
            {
                a = MIN(a, dups);
                dups -= a;
            }
            if (sp == 32)
            {
                return false;
            }
            stack[sp][0] = at + 2;
            stack[sp][1] = dups;
            sp++;
            dups = a;
            at = U16(cd + at);
            continue;
        }
        // a run: the next tiles in order, the last tile again, or blanks
        mode = code < 0xf0 ? 1 : code < 0xf8 ? 2 : 3;
        a = (code & (mode == 1 ? 0xf : mode == 2 ? 7 : 3)) + 1;
        if (dups >= 0)
        {
            a = MIN(a, dups);
            dups -= a;
        }
        reps = a;
        at++;
    }
    return true;
}

static void AddWeapons(const byte *map)
{
    int w, f;

    for (w = 0; w < (int) arrlen(snes_weapons); w++)
    {
        const int cut = snes_weapons[w].cut, tiles = snes_weapons[w].tiles;
        const int n = snes_weapons[w].frames, misc = cut + 4 * n;
        int lastmisc = 0, cd;

        if (U16(cut) != 0 || U16(cut + 2) != 0)
        {
            continue;   // not this cartridge's layout
        }
        for (f = 0; f < n; f++)
        {
            lastmisc = MAX(lastmisc, U16(cut + 4 * f + 2));
        }
        cd = misc + lastmisc + 1 + 3 * U8(misc + lastmisc);

        for (f = 0; f < n; f++)
        {
            const int m = misc + U16(cut + 4 * f + 2);
            const int count = MIN(U8(m), MAX_OAMS);
            int num[MAX_OAMS], k, x0 = 999, y0 = 999, x1 = -999, y1 = -999;
            int width, height, sw, sh, x, y, start;
            static byte pix[256 * 256];
            buf_t *b;

            if (count == 0 || !WeaponTiles(cd, U16(cut + 4 * f), count, num))
            {
                break;
            }
            for (k = 0; k < count; k++)
            {
                const int ox = (signed char) U8(m + 2 + 3 * k);
                const int oy = (signed char) U8(m + 3 + 3 * k);

                x0 = MIN(x0, ox); y0 = MIN(y0, oy);
                x1 = MAX(x1, ox + 8); y1 = MAX(y1, oy + 8);
            }
            width = x1 - x0;
            height = y1 - y0;
            memset(pix, 0, sizeof(pix));
            for (k = 0; k < count; k++)
            {
                const int fl = U8(m + 1 + 3 * k);
                const int ox = (signed char) U8(m + 2 + 3 * k) - x0;
                const int oy = (signed char) U8(m + 3 + 3 * k) - y0;
                const int t = tiles + 32 * num[k], pl = (fl >> 1) & 7;

                if (t + 32 > ROM_SIZE)
                {
                    continue;
                }
                for (y = 0; y < 8; y++)
                {
                    for (x = 0; x < 8; x++)
                    {
                        const int s = 7 - x;
                        const int v = ((U8(t + 2 * y) >> s) & 1)
                                    | (((U8(t + 2 * y + 1) >> s) & 1) << 1)
                                    | (((U8(t + 16 + 2 * y) >> s) & 1) << 2)
                                    | (((U8(t + 16 + 2 * y + 1) >> s) & 1) << 3);
                        const int dx = fl & 0x40 ? 7 - x : x;
                        const int dy = fl & 0x80 ? 7 - y : y;

                        if (v != 0)
                        {
                            pix[(oy + dy) * 256 + ox + dx] = 128 + 16 * pl + v;
                        }
                    }
                }
            }

            // the SNES puts the OAM origin at the centre of its 216x144
            // view; scaled 3/2 across and 7/6 down, the weapon fills the
            // same share of Doom's 320x168 view (a psprite's top-left is
            // at 1 - left, 32 - top)
            sw = (width * 3 + 1) / 2;
            sh = (height * 7 + 5) / 6;
            b = NewLump(snes_weapons[w].names[f]);
            B_Short(b, sw);
            B_Short(b, sh);
            B_Short(b, 1 - (160 + (x0 * 3) / 2));
            B_Short(b, 32 - (84 + (y0 * 7) / 6));
            start = b->size;
            for (x = 0; x < sw; x++)
            {
                B_Add(b, "\0\0\0\0", 4);
            }
            for (x = 0; x < sw; x++)
            {
                const int ofs = b->size;

                b->data[start + 4 * x] = ofs & 0xff;
                b->data[start + 4 * x + 1] = (ofs >> 8) & 0xff;
                b->data[start + 4 * x + 2] = (ofs >> 16) & 0xff;
                for (y = 0; y < sh; )
                {
                    int len = 0;
                    byte post[3];

                    if (PIX(x, y) == 0)
                    {
                        y++;
                        continue;
                    }
                    while (y + len < sh && PIX(x, y + len) != 0 && len < 128)
                    {
                        len++;
                    }
                    post[0] = y; post[1] = len; post[2] = 0;
                    B_Add(b, post, 3);
                    for (k = 0; k < len; k++)
                    {
                        post[0] = map[PIX(x, y + k)];
                        B_Add(b, post, 1);
                    }
                    post[0] = 0;
                    B_Add(b, post, 1);
                    y += len;
                }
                {
                    const byte end = 0xff;

                    B_Add(b, &end, 1);
                }
            }
        }
    }
}

static const char *FlatName(int c)
{
    static char name[2][9];
    static int which;

    if (c == 0xff)
    {
        return "F_SKY1";
    }
    flatused[c] = true;
    which ^= 1;
    M_snprintf(name[which], 9, "SNF%03d", c);
    return name[which];
}

static const char *WallName(int t)
{
    return t / 2 < (int) arrlen(snes_walls) ? snes_walls[t / 2] : "-";
}

typedef struct
{
    int x, y;
} vert_t;

static vert_t *verts;

static int SegDir(const level_t *l, int k)
{
    const int s = l->segs + 11 * k;
    const int ln = l->lines + 12 * U16(s + 9);
    const vert_t a = verts[Vert(U16(s))], b = verts[Vert(U16(s + 2))];
    const vert_t c = verts[Vert(U16(ln))], e = verts[Vert(U16(ln + 2))];

    return (b.x - a.x) * (e.x - c.x) + (b.y - a.y) * (e.y - c.y) > 0 ? 0 : 1;
}

static int Dist(vert_t a, vert_t b)
{
    return (int) floor(sqrt((double) (a.x - b.x) * (a.x - b.x)
                            + (double) (a.y - b.y) * (a.y - b.y)) + 0.5);
}

// One sidedef from a segment's face; its x offset was stored added to the
// segment's offset along the line (both mod 256).
static void AddSide(buf_t *sd, const level_t *l, int seg, int face,
                    boolean solid, boolean back)
{
    int xoff = 0, yoff = 0;
    const int f = l->faces + face;

    if (seg >= 0)
    {
        const int s = l->segs + 11 * seg;
        const int ln = l->lines + 12 * U16(s + 9);
        const vert_t start = verts[Vert(U16(ln + (back ? 2 : 0)))];

        xoff = (U8(s + 5) - Dist(verts[Vert(U16(s))], start)) & 0xff;
        yoff = U8(s + 6);
    }
    B_Short(sd, xoff);
    B_Short(sd, yoff);
    if (solid)
    {
        B_Name(sd, "-");
        B_Name(sd, "-");
        B_Name(sd, WallName(U8(f + 1)));
    }
    else
    {
        B_Name(sd, WallName(U8(f + 2)));
        B_Name(sd, WallName(U8(f + 3)));
        B_Name(sd, "-");
    }
    B_Short(sd, U8(f));
}

static void ConvertLevel(const level_t *l, const char *mapname)
{
    buf_t *things, *linedefs, *sidedefs, *vertexes, *segs, *ssectors;
    buf_t *nodes, *sectors, *reject;
    int *front, *back;
    int i, k, numareas, numnodes, at;

    ReserveLumps(11);   // the pointers below must survive the next ten calls
    NewLump(mapname);
    things = NewLump("THINGS");
    linedefs = NewLump("LINEDEFS");
    sidedefs = NewLump("SIDEDEFS");
    vertexes = NewLump("VERTEXES");
    segs = NewLump("SEGS");
    ssectors = NewLump("SSECTORS");
    nodes = NewLump("NODES");
    sectors = NewLump("SECTORS");
    reject = NewLump("REJECT");
    NewLump("BLOCKMAP");    // empty: the engine builds one

    verts = malloc(l->nverts * sizeof(vert_t));
    for (i = 0; i < l->nverts; i++)
    {
        verts[i].x = S16(l->verts + 4 * i);
        verts[i].y = S16(l->verts + 4 * i + 2);
        B_Short(vertexes, verts[i].x);
        B_Short(vertexes, verts[i].y);
    }

    // each line's first segment on either side (nearest its start)
    front = malloc(l->nlines * sizeof(int));
    back = malloc(l->nlines * sizeof(int));
    for (i = 0; i < l->nlines; i++)
    {
        front[i] = back[i] = -1;
    }
    for (k = 0; k < l->nsegs; k++)
    {
        const int s = l->segs + 11 * k, ln = U16(s + 9);
        const int dir = SegDir(l, k);
        int *const side = dir == 0 ? front : back;
        const int lv = l->lines + 12 * ln + (dir == 0 ? 0 : 2);

        if (ln >= l->nlines)
        {
            continue;
        }
        if (side[ln] < 0
         || Dist(verts[Vert(U16(s))], verts[Vert(U16(lv))])
          < Dist(verts[Vert(U16(l->segs + 11 * side[ln]))], verts[Vert(U16(lv))]))
        {
            side[ln] = k;
        }
    }

    for (i = 0, k = 0; i < l->nlines; i++)
    {
        const int ln = l->lines + 12 * i;
        const int fl = U16(ln + 4);
        const boolean solid = (fl & 1) != 0;
        int flags = solid ? 1 : 4, s2 = 0xffff;

        if (fl & 8) flags |= 1;         // impassable
        if (fl & 4) flags |= 0x20;      // secret
        if (fl & 0x20) flags |= 0x80;   // not on the automap
        if (front[i] >= 0)
        {
            const int sf = U8(l->segs + 11 * front[i] + 4);

            if (sf & 0x20) flags |= 8;      // upper unpegged
            if (sf & 0x40) flags |= 0x10;   // lower unpegged
        }
        AddSide(sidedefs, l, front[i], U16(ln + 8), solid, false);
        if (!solid)
        {
            s2 = k + 1;
            if (back[i] >= 0)
            {
                AddSide(sidedefs, l, back[i],
                        U16(l->segs + 11 * back[i] + 7), false, true);
            }
            else
            {
                // no segment on the back: its sector is the face's far one
                B_Short(sidedefs, 0);
                B_Short(sidedefs, 0);
                B_Name(sidedefs, "-");
                B_Name(sidedefs, "-");
                B_Name(sidedefs, "-");
                B_Short(sidedefs, U8(l->faces + U16(ln + 8) + 1));
            }
        }
        B_Short(linedefs, Vert(U16(ln)));
        B_Short(linedefs, Vert(U16(ln + 2)));
        B_Short(linedefs, flags);
        B_Short(linedefs, U8(ln + 10));
        B_Short(linedefs, U8(ln + 11));
        B_Short(linedefs, k);
        B_Short(linedefs, s2);
        k += solid ? 1 : 2;
    }

    for (i = 0; i < l->nsectors; i++)
    {
        const int s = l->sectors + 10 * i;

        B_Short(sectors, S16(s + 3));
        B_Short(sectors, S16(s + 5));
        B_Name(sectors, FlatName(U8(s + 7)));
        B_Name(sectors, FlatName(U8(s + 8)));
        B_Short(sectors, 255 - U8(s + 1));
        B_Short(sectors, U8(s) >> 2);
        B_Short(sectors, U8(s + 9));
    }

    // objects: flags, type, x, y and, for some types, an angle
    for (at = l->objects; at + 6 <= ROM_SIZE && (U8(at) || U8(at + 1)); )
    {
        const int flags = U8(at), type = U8(at + 1);
        const int x = S16(at + 2), y = S16(at + 4);
        int angle = 0, doomednum = 0;

        at += 6;
        if (type < (int) arrlen(snes_things))
        {
            doomednum = snes_things[type].doomednum;
            if (snes_things[type].angle)
            {
                angle = U16(at) * 360 / 65536;
                at += 2;
            }
        }
        if (doomednum > 0)
        {
            B_Short(things, x);
            B_Short(things, y);
            B_Short(things, angle);
            B_Short(things, doomednum);
            B_Short(things, flags & 0x17);
        }
    }

    for (k = 0; k < l->nsegs; k++)
    {
        const int s = l->segs + 11 * k, ln = U16(s + 9);
        const vert_t a = verts[Vert(U16(s))], b = verts[Vert(U16(s + 2))];
        const int dir = SegDir(l, k);
        const vert_t start = verts[Vert(U16(l->lines + 12 * ln + (dir ? 2 : 0)))];
        const int angle = (int) (atan2(b.y - a.y, b.x - a.x) * 32768.0 / 3.14159265358979);

        B_Short(segs, Vert(U16(s)));
        B_Short(segs, Vert(U16(s + 2)));
        B_Short(segs, angle);
        B_Short(segs, ln);
        B_Short(segs, dir);
        B_Short(segs, Dist(a, start));
    }

    numareas = (l->verts - l->areas) / 4;
    for (i = 0; i < numareas; i++)
    {
        B_Short(ssectors, U8(l->areas + 4 * i));
        B_Short(ssectors, U16(l->areas + 4 * i + 1) / 11);
    }

    // nodes: the SNES keeps y, dx, x, dy; the left box and child first
    numnodes = l->root / 28 + 1;
    for (i = 0; i < numnodes; i++)
    {
        const int n = l->bsp + 28 * i;
        int j;

        B_Short(nodes, S16(n + 4));
        B_Short(nodes, S16(n + 0));
        B_Short(nodes, S16(n + 2));
        B_Short(nodes, S16(n + 6));
        for (j = 0; j < 4; j++)
        {
            B_Short(nodes, S16(n + 18 + 2 * j));
        }
        for (j = 0; j < 4; j++)
        {
            B_Short(nodes, S16(n + 8 + 2 * j));
        }
        for (j = 0; j < 2; j++)
        {
            const int c = U16(n + (j == 0 ? 26 : 16));

            B_Short(nodes, c & 0x8000 ? 0x8000 | ((c & 0x7fff) / 4) : c / 28);
        }
    }

    B_Add(reject, rom + l->reject, (l->nsectors * l->nsectors + 7) / 8);

    free(front);
    free(back);
    free(verts);
}

static void WriteWad(const char *path)
{
    FILE *f = M_fopen(path, "wb");
    int i, pos = 12;
    byte head[12];

    if (f == NULL)
    {
        I_Error("SNES Doom: could not write %s", path);
    }
    for (i = 0; i < numlumps; i++)
    {
        pos += lumps[i].b.size;
    }
    memcpy(head, "PWAD", 4);
    head[4] = numlumps; head[5] = numlumps >> 8; head[6] = head[7] = 0;
    head[8] = pos; head[9] = pos >> 8; head[10] = pos >> 16; head[11] = pos >> 24;
    fwrite(head, 1, 12, f);
    for (i = 0; i < numlumps; i++)
    {
        if (lumps[i].b.size > 0)
        {
            fwrite(lumps[i].b.data, 1, lumps[i].b.size, f);
        }
    }
    for (i = 0, pos = 12; i < numlumps; i++)
    {
        byte e[16];

        e[0] = pos; e[1] = pos >> 8; e[2] = pos >> 16; e[3] = pos >> 24;
        e[4] = lumps[i].b.size; e[5] = lumps[i].b.size >> 8;
        e[6] = lumps[i].b.size >> 16; e[7] = lumps[i].b.size >> 24;
        memset(e + 8, 0, 8);
        memcpy(e + 8, lumps[i].name, strlen(lumps[i].name));
        fwrite(e, 1, 16, f);
        pos += lumps[i].b.size;
    }
    fclose(f);
    for (i = 0; i < numlumps; i++)
    {
        free(lumps[i].b.data);
    }
    free(lumps);
    lumps = NULL;
    numlumps = alloclumps = 0;
}

// DOOM.WAD read whole, and its PLAYPAL, without the WAD system.
static byte *ReadPlaypal(const char *wad)
{
    byte *pal = NULL;
    int n, dir, i;

    pcwadsize = M_ReadFile(wad, &pcwad);
    if (pcwadsize < 12)
    {
        return NULL;
    }
    n = PcInt(4);
    dir = PcInt(8);
    for (i = 0; i < n && dir + 16 * i + 16 <= pcwadsize; i++)
    {
        const byte *e = pcwad + dir + 16 * i;
        const int pos = PcInt(dir + 16 * i);

        if (!strncasecmp((const char *) e + 8, "PLAYPAL", 8) && pos + 768 <= pcwadsize)
        {
            pal = malloc(768);
            memcpy(pal, pcwad + pos, 768);
            break;
        }
    }
    return pal;
}

// ---------------------------------------------------------------------
// Sound: the cartridge's own effects, played on an emulated SPC700 with
// the cartridge's sound driver and written out as WAV lumps; its songs as
// lumps naming the song, which the SNES music module plays.

#define SONG_TABLE 0x1f3782    // 27 words: (module << 8) | song, by level

// Doom's sound -> the cartridge's effect (the near version of each).
// Sounds the cartridge has nothing for keep DOOM.WAD's.
static const struct { const char *lump; short effect; } snes_sounds[] = {
    { "DSPISTOL", 25 }, { "DSSHOTGN", 49 },
    { "DSSAWUP", 23 }, { "DSSAWIDL", 23 }, { "DSSAWFUL", 24 }, { "DSSAWHIT", 24 },
    { "DSRLAUNC", 39 }, { "DSFIRSHT", 39 }, { "DSPLASMA", 39 }, { "DSBFG", 39 },
    { "DSFIRXPL", 40 }, { "DSRXPLOD", 47 }, { "DSBAREXP", 28 },
    { "DSPSTART", 45 }, { "DSPSTOP", 46 }, { "DSSTNMOV", 52 },
    { "DSDOROPN", 14 }, { "DSBDOPN", 14 }, { "DSDORCLS", 15 }, { "DSBDCLS", 15 },
    { "DSSWTCHN", 3 }, { "DSSWTCHX", 4 },
    { "DSPLPAIN", 8 }, { "DSPLDETH", 41 }, { "DSNOWAY", 0 },
    { "DSITEMUP", 5 }, { "DSWPNUP", 5 }, { "DSGETPOW", 5 },
    { "DSTELEPT", 53 },
    { "DSPOSIT1", 44 }, { "DSPOSIT2", 44 }, { "DSPOSIT3", 44 },
    { "DSBGSIT1", 32 }, { "DSBGSIT2", 32 }, { "DSSGTSIT", 48 },
    { "DSCACSIT", 34 }, { "DSBRSSIT", 31 }, { "DSCYBSIT", 35 }, { "DSSPISIT", 51 },
    { "DSSKLATK", 50 }, { "DSPOPAIN", 43 }, { "DSDMPAIN", 38 },
    { "DSPODTH1", 42 }, { "DSPODTH2", 42 }, { "DSPODTH3", 42 },
    { "DSBGDTH1", 29 }, { "DSBGDTH2", 29 },
    { "DSCACDTH", 33 }, { "DSSKLDTH", 11 }, { "DSBRSDTH", 30 },
    { "DSCLAW", 36 }, { "DSDMACT", 37 }, { "DSPUNCH", 20 },
};

static void B_Long(buf_t *b, int v)
{
    byte x[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };

    B_Add(b, x, 4);
}

// Stereo frames as a mono 16-bit RIFF WAV at 32 kHz.
static void AddWav(const char *name, const int16_t *st, long frames)
{
    buf_t *b = NewLump(name);
    long i;

    B_Add(b, "RIFF", 4);
    B_Long(b, 36 + frames * 2);
    B_Add(b, "WAVEfmt ", 8);
    B_Long(b, 16);
    B_Short(b, 1);          // PCM
    B_Short(b, 1);          // mono
    B_Long(b, 32000);
    B_Long(b, 64000);
    B_Short(b, 2);
    B_Short(b, 16);
    B_Add(b, "data", 4);
    B_Long(b, frames * 2);
    for (i = 0; i < frames; i++)
    {
        B_Short(b, (st[2 * i] + st[2 * i + 1]) / 2);
    }
}

static void AddSounds(void)
{
    snes_apu_t *a = SAPU_Open(rom, ROM_SIZE);
    int i, n = 0;

    if (a == NULL)
    {
        printf("SNES Doom: the cartridge's sound driver did not start; "
               "DOOM.WAD's sounds play.\n");
        return;
    }
    for (i = 0; i < arrlen(snes_sounds); i++)
    {
        long frames = 0;
        int16_t *st = SAPU_RenderEffect(a, snes_sounds[i].effect, 0xfe, &frames);

        if (st != NULL && frames > 0)
        {
            AddWav(snes_sounds[i].lump, st, frames);
            n++;
        }
        free(st);
    }
    SAPU_Close(a);
    printf("SNES Doom: %d sounds from the cartridge\n", n);
}

static void AddSongLump(const char *name, int song)
{
    buf_t *b = NewLump(name);

    B_Add(b, "SNESSONG", 8);
    B_Short(b, song);
}

static void AddSongs(void)
{
    static const char *const doomsongs[27] = {
        "D_E1M1", "D_E1M2", "D_E1M3", "D_E1M4", "D_E1M5", "D_E1M6", "D_E1M7", "D_E1M8", "D_E1M9",
        "D_E2M1", "D_E2M2", "D_E2M3", "D_E2M4", "D_E2M5", "D_E2M6", "D_E2M7", "D_E2M8", "D_E2M9",
        "D_E3M1", "D_E3M2", "D_E3M3", "D_E3M4", "D_E3M5", "D_E3M6", "D_E3M7", "D_E3M8", "D_E3M9",
    };
    int i;

    for (i = 0; i < 27; i++)
    {
        AddSongLump(doomsongs[i], U16(SONG_TABLE + 2 * i));
    }
    AddSongLump("D_INTRO", 0x0301);
    AddSongLump("D_INTER", 0x0200);
}

boolean SNES_HasMap(int episode, int map)
{
    return !((episode == 1 && map == 6) || (episode == 2 && (map == 2 || map == 5 || map == 7))
          || (episode == 3 && map == 5) || episode > 3);
}

boolean SNES_IsRom(const char *path)
{
    FILE *f = M_fopen(path, "rb");
    long size;
    byte title[21];
    int skip;

    if (f == NULL)
    {
        return false;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    skip = (size % 1024) == 512 ? 512 : 0;   // a copier header
    if (size - skip != ROM_SIZE)
    {
        fclose(f);
        return false;
    }
    fseek(f, skip + 0x7fc0, SEEK_SET);
    if (fread(title, 1, 21, f) != 21)
    {
        fclose(f);
        return false;
    }
    fclose(f);
    return !memcmp(title, "DOOM                 ", 21);
}

char *SNES_PrepareWad(const char *rompath, const char *doomwad)
{
    static const char *const maps[NUM_LEVELS] = {
        "E1M1", "E1M2", "E1M3", "E1M4", "E1M5", "E1M6", "E1M7", "E1M8", "E1M9",
        "E2M1", "E2M2", "E2M3", "E2M4", "E2M5", "E2M6", "E2M7", "E2M8", "E2M9",
        "E3M1", "E3M2", "E3M3", "E3M4", "E3M5", "E3M6", "E3M7", "E3M8", "E3M9",
    };
    char *out = M_StringJoin(configdir, "snesdoom-converted.wad", NULL);
    byte *data = NULL, *pal;
    int size, table, i, count = 0, skip;
    char stamp[64];
    buf_t *b;

    size = M_ReadFile(rompath, &data);
    skip = (size % 1024) == 512 ? 512 : 0;
    if (size - skip != ROM_SIZE)
    {
        I_Error("SNES Doom: %s is not a 2 MB SNES Doom ROM.", rompath);
    }
    rom = data + skip;

    // the music module plays from the cartridge (kept for the whole run)
    {
        byte *keep = malloc(ROM_SIZE);

        memcpy(keep, rom, ROM_SIZE);
        I_SNES_SetRom(keep, ROM_SIZE);
    }

    // the same ROM and this version made it already?
    M_snprintf(stamp, sizeof(stamp), "SNESCONV %d %08x", VERSION, size);
    {
        byte *old = NULL;
        const int oldsize = M_FileExists(out) ? M_ReadFile(out, &old) : 0;

        if (oldsize > 64 && !memcmp(old + 12, stamp, strlen(stamp)))
        {
            Z_Free(old);
            Z_Free(data);
            printf("SNES Doom: using %s\n", out);
            return out;
        }
        if (old != NULL)
        {
            Z_Free(old);
        }
    }

    table = FindLevelTables();
    palette = FindPalette();
    pal = ReadPlaypal(doomwad);
    if (table < 0 || palette < 0 || pal == NULL)
    {
        I_Error("SNES Doom: could not find the levels in %s.", rompath);
    }
    playpal = pal;
    memset(flatused, 0, sizeof(flatused));

    b = NewLump("SNESCONV");
    B_Add(b, stamp, strlen(stamp) + 1);
    for (i = 0; i < NUM_LEVELS; i++)
    {
        level_t l;

        if (GetLevel(table, i, &l))
        {
            ConvertLevel(&l, maps[i]);
            count++;
        }
    }
    {
        const int walls = FindWalls();

        if (walls >= 0)
        {
            AddWalls(walls);
        }
    }
    {
        const int images = FindImages();

        if (images >= 0)
        {
            AddSprites(images);
        }
    }
    NewLump("FF_START");
    for (i = 0; i < 256; i++)
    {
        if (flatused[i])
        {
            char name[9];

            M_snprintf(name, 9, "SNF%03d", i);
            b = NewLump(name);
            flatcolour[i] = Nearest(i);
            {
                byte flat[4096];

                memset(flat, flatcolour[i], sizeof(flat));
                B_Add(b, flat, sizeof(flat));
            }
        }
    }
    NewLump("FF_END");
    AddSounds();
    AddSongs();
    WriteWad(out);
    free(pal);
    Z_Free(pcwad);
    pcwad = NULL;
    Z_Free(data);
    printf("SNES Doom: wrote %s (%d levels)\n", out, count);
    return out;
}
