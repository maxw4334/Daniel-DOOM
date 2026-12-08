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

#include "doomtype.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"
#include "snes_conv.h"
#include "m_config.h"
#include "z_zone.h"

boolean snesmode = false;

#define VERSION 1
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

// PLAYPAL from a WAD file, without the WAD system.
static byte *ReadPlaypal(const char *wad)
{
    byte *data = NULL, *pal = NULL;
    int size = M_ReadFile(wad, &data), n, dir, i;

    if (size < 12)
    {
        return NULL;
    }
    n = data[4] | (data[5] << 8) | (data[6] << 16) | (data[7] << 24);
    dir = data[8] | (data[9] << 8) | (data[10] << 16) | (data[11] << 24);
    for (i = 0; i < n && dir + 16 * i + 16 <= size; i++)
    {
        const byte *e = data + dir + 16 * i;
        const int pos = e[0] | (e[1] << 8) | (e[2] << 16) | (e[3] << 24);

        if (!strncasecmp((const char *) e + 8, "PLAYPAL", 8) && pos + 768 <= size)
        {
            pal = malloc(768);
            memcpy(pal, data + pos, 768);
            break;
        }
    }
    Z_Free(data);
    return pal;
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
    WriteWad(out);
    free(pal);
    Z_Free(data);
    printf("SNES Doom: wrote %s (%d levels)\n", out, count);
    return out;
}
