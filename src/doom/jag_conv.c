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
//   [Daniel DOOM] Atari Jaguar, Sega 32X and Game Boy Advance Doom: their
//   levels and art read from the cartridge ROM and written out as a WAD
//   loaded over DOOM2.WAD.
//
//   All three carts hold a WAD of the Jaguar's own kind (the 32X and GBA
//   versions were ported from the Jaguar code): a big-endian directory
//   whose lumps may be LZSS-packed (the high bit of a name's first letter
//   says so), map lumps as on the PC, wall textures as raw columns, flats
//   as on the PC, sprites as a header lump of posts with the pixels in
//   the lump after it, and pictures as raw rows behind a 16-byte header.
//   The 32X keeps its vertexes and nodes in fixed point and its blockmap
//   big-endian; those are turned back into the PC's form here.
//

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crispy.h"
#include "deh_str.h"
#include "doomtype.h"
#include "dstrings.h"
#include "i_system.h"
#include "jag_conv.h"
#include "m_config.h"
#include "m_misc.h"
#include "z_zone.h"

jagconsole_t jagmode = JAG_NONE;

#define VERSION 9
#define MAXMAPS 32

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

static void B_Byte(buf_t *b, int v)
{
    byte c = v;

    B_Add(b, &c, 1);
}

static void B_Short(buf_t *b, int v)
{
    byte x[2] = { v & 0xff, (v >> 8) & 0xff };

    B_Add(b, x, 2);
}

static void B_Long(buf_t *b, int v)
{
    byte x[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };

    B_Add(b, x, 4);
}

static void B_Name(buf_t *b, const char *name)
{
    char n[8];

    memset(n, 0, 8);
    memcpy(n, name, MIN(strlen(name), 8));
    B_Add(b, n, 8);
}

typedef struct
{
    char name[9];
    buf_t b;
} lump_t;

static lump_t *lumps;
static int numlumps, alloclumps;

static buf_t *NewLump(const char *name)
{
    if (numlumps + 1 > alloclumps)
    {
        alloclumps = alloclumps * 2 + 256;
        lumps = I_Realloc(lumps, alloclumps * sizeof(lump_t));
    }
    memset(&lumps[numlumps], 0, sizeof(lump_t));
    M_StringCopy(lumps[numlumps].name, name, 9);
    return &lumps[numlumps++].b;
}

static void WriteWad(const char *path)
{
    FILE *f = M_fopen(path, "wb");
    int i, pos = 12;
    buf_t head = { 0 };

    if (f == NULL)
    {
        I_Error("Console Doom: could not write %s", path);
    }
    for (i = 0; i < numlumps; i++)
    {
        pos += lumps[i].b.size;
    }
    B_Add(&head, "PWAD", 4);
    B_Long(&head, numlumps);
    B_Long(&head, pos);
    fwrite(head.data, 1, head.size, f);
    for (i = 0; i < numlumps; i++)
    {
        if (lumps[i].b.size > 0)
        {
            fwrite(lumps[i].b.data, 1, lumps[i].b.size, f);
        }
    }
    head.size = 0;
    for (i = 0, pos = 12; i < numlumps; i++)
    {
        B_Long(&head, pos);
        B_Long(&head, lumps[i].b.size);
        B_Name(&head, lumps[i].name);
        pos += lumps[i].b.size;
    }
    fwrite(head.data, 1, head.size, f);
    fclose(f);
    free(head.data);
    for (i = 0; i < numlumps; i++)
    {
        free(lumps[i].b.data);
    }
    free(lumps);
    lumps = NULL;
    numlumps = alloclumps = 0;
}

// ---------------------------------------------------------------------
// The cartridge's WAD

static const byte *rom;
static int romsize;
static int wadbase;      // file offset of the WAD's "IWAD"

typedef struct
{
    char name[9];
    int pos, size;
    boolean packed;
} jlump_t;

static jlump_t *dir;
static int numdir;

static int BE16(const byte *p) { return (short) ((p[0] << 8) | p[1]); }
static int BEU16(const byte *p) { return (p[0] << 8) | p[1]; }
static int BE32(const byte *p) { return (int) (((unsigned) p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]); }
static int LE16(const byte *p) { return (short) (p[0] | (p[1] << 8)); }
static int LE32(const byte *p) { return (int) (p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned) p[3] << 24)); }

// A plausible directory at OFS: how many lumps, or 0.
static int WadAt(const byte *f, int size, int ofs)
{
    int n, d, i;

    if (ofs + 12 > size || memcmp(f + ofs, "IWAD", 4))
    {
        return 0;
    }
    n = BE32(f + ofs + 4);
    d = BE32(f + ofs + 8);
    if (n < 100 || n > 10000 || d < 12 || ofs + d + 16 * n > size)
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        const byte *e = f + ofs + d + 16 * i;
        const int p = BE32(e), s = BE32(e + 4);
        int k;

        if (p < 0 || s < 0 || ofs + p > size)
        {
            return 0;
        }
        for (k = 0; k < 8 && e[8 + k]; k++)
        {
            const int c = e[8 + k] & (k == 0 ? 0x7f : 0xff);

            if (c < 32 || c > 126)
            {
                return 0;
            }
        }
    }
    return n;
}

static int FindWad(const byte *f, int size)
{
    int ofs, best = -1, bestn = 0;

    for (ofs = 0; ofs + 12 <= size; ofs += 4)
    {
        const int n = WadAt(f, size, ofs);

        if (n > bestn)
        {
            bestn = n;
            best = ofs;
        }
    }
    return best;
}

static void ReadDirectory(void)
{
    const int n = BE32(rom + wadbase + 4), d = BE32(rom + wadbase + 8);
    int i;

    dir = malloc(n * sizeof(jlump_t));
    numdir = n;
    for (i = 0; i < n; i++)
    {
        const byte *e = rom + wadbase + d + 16 * i;

        memcpy(dir[i].name, e + 8, 8);
        dir[i].name[8] = 0;
        dir[i].packed = (dir[i].name[0] & 0x80) != 0;
        dir[i].name[0] &= 0x7f;
        dir[i].pos = wadbase + BE32(e);
        dir[i].size = BE32(e + 4);
    }
}

static int FindLump(const char *name, int start)
{
    int i;

    for (i = start; i < numdir; i++)
    {
        if (!strcasecmp(dir[i].name, name))
        {
            return i;
        }
    }
    return -1;
}

// The Jaguar's LZSS: a flag byte for each eight items, low bit first; a
// set bit is a 12-bit distance and a 4-bit length (plus one) back into
// the output, a clear one a literal.  A length of one ends it.
static void Unpack(const byte *src, const byte *end, byte *out, int size)
{
    int n = 0;

    while (n < size && src < end)
    {
        int flags = *src++, bit;

        for (bit = 0; bit < 8 && n < size && src < end; bit++, flags >>= 1)
        {
            if (flags & 1)
            {
                const int pos = (src[0] << 4) | (src[1] >> 4);
                const int len = (src[1] & 15) + 1;
                int k, from;

                src += 2;
                if (len == 1)
                {
                    return;
                }
                from = n - pos - 1;
                for (k = 0; k < len && n < size; k++, n++)
                {
                    out[n] = from + k >= 0 ? out[from + k] : 0;
                }
            }
            else
            {
                out[n++] = *src++;
            }
        }
    }
}

// Lump I's data (malloc'd), unpacked; its size in *size.
static byte *LumpData(int i, int *size)
{
    byte *out = calloc(dir[i].size + 1, 1);

    *size = dir[i].size;
    if (dir[i].pos >= romsize)
    {
        *size = 0;
        return out;
    }
    if (dir[i].packed)
    {
        Unpack(rom + dir[i].pos, rom + romsize, out, dir[i].size);
    }
    else
    {
        memcpy(out, rom + dir[i].pos, MIN(dir[i].size, romsize - dir[i].pos));
    }
    return out;
}

// ---------------------------------------------------------------------
// Pictures as Doom patches

// PIX is W x H, row-major; colour 0 is see-through when MASKED.
static void MakePatch(buf_t *b, const byte *pix, int w, int h, int left,
                      int top, boolean masked)
{
    buf_t cols = { 0 };
    int x, *ofs = malloc(w * sizeof(int));

    for (x = 0; x < w; x++)
    {
        int y = 0;

        ofs[x] = 8 + 4 * w + cols.size;
        while (y < h)
        {
            int start, k;

            while (masked && y < h && pix[y * w + x] == 0)
            {
                y++;
            }
            if (y >= h || y > 254)
            {
                break;
            }
            start = y;
            while (y < h && (!masked || pix[y * w + x] != 0) && y - start < 128)
            {
                y++;
            }
            B_Byte(&cols, start);
            B_Byte(&cols, y - start);
            B_Byte(&cols, 0);
            for (k = start; k < y; k++)
            {
                B_Byte(&cols, pix[k * w + x]);
            }
            B_Byte(&cols, 0);
        }
        B_Byte(&cols, 0xff);
    }
    B_Short(b, w);
    B_Short(b, h);
    B_Short(b, left);
    B_Short(b, top);
    for (x = 0; x < w; x++)
    {
        B_Long(b, ofs[x]);
    }
    B_Add(b, cols.data, cols.size);
    free(cols.data);
    free(ofs);
}

// A Jaguar sprite: header lump I (width, height, offsets, then a column
// table of posts: top, length, offset into the next lump's pixels) as a
// Doom patch.  Posts keep their own runs, so colour 0 stays opaque.
// The weapon in the player's hands: kept at half width on the carts,
// whose screens show it with pixels twice as wide.
static boolean IsWeaponSprite(const char *name)
{
    static const char *const weapons[] = {
        "PUNG", "PISG", "PISF", "SHTG", "SHTF", "SHT2", "CHGG",
        "CHGF", "MISG", "MISF", "SAWG", "PLSG", "PLSF", "BFGG", "BFGF",
    };
    int i;

    for (i = 0; i < (int) arrlen(weapons); i++)
    {
        if (!strncmp(name, weapons[i], 4))
        {
            return true;
        }
    }
    return false;
}

static boolean AddSprite(int i, const char *name)
{
    const int sx = IsWeaponSprite(name) ? 2 : 1;
    int hs, ds, w, h, x;
    byte *head, *pix;
    buf_t cols = { 0 }, *b;
    int *ofs;

    if (i + 1 >= numdir || strcmp(dir[i + 1].name, "."))
    {
        return false;
    }
    head = LumpData(i, &hs);
    pix = LumpData(i + 1, &ds);
    w = BE16(head);
    h = BE16(head + 2);
    if (w <= 0 || w > 1024 || h <= 0 || 8 + 2 * w > hs)
    {
        free(head);
        free(pix);
        return false;
    }
    ofs = malloc(w * sizeof(int));
    for (x = 0; x < w; x++)
    {
        int p = BEU16(head + 8 + 2 * x);

        ofs[x] = 8 + 4 * w + cols.size;
        while (p + 4 <= hs && head[p] != 0xff)
        {
            const int top = head[p], len = head[p + 1];
            const int at = BEU16(head + p + 2);
            int k;

            B_Byte(&cols, top);
            B_Byte(&cols, len);
            B_Byte(&cols, 0);
            for (k = 0; k < len; k++)
            {
                B_Byte(&cols, at + k < ds ? pix[at + k] : 0);
            }
            B_Byte(&cols, 0);
            p += 4;
        }
        B_Byte(&cols, 0xff);
    }
    // (a doubled column is the same post data listed twice)
    b = NewLump(name);
    B_Short(b, w * sx);
    B_Short(b, h);
    B_Short(b, BE16(head + 4) * sx);
    B_Short(b, BE16(head + 6));
    for (x = 0; x < w * sx; x++)
    {
        B_Long(b, ofs[x / sx] + 4 * w * (sx - 1));
    }
    B_Add(b, cols.data, cols.size);
    free(cols.data);
    free(ofs);
    free(head);
    free(pix);
    return true;
}

// Sprites made for multiplayer colours (GBA) that Doom has no use for, and
// two of the 32X's: a game for one player, it has an 8x8 dummy for the
// player and for the fog of returning items.  DOOM2.WAD's stand in (hits
// are judged by the sprite's height, so nobody could be shot either).
static boolean SkipSprite(const char *name)
{
    if (jagmode == JAG_32X
     && (!strcmp(name, "PLAYA0") || !strcmp(name, "IFOGA0")))
    {
        return true;
    }
    return !strncmp(name, "RLAY", 4) || !strncmp(name, "BLAY", 4)
        || !strncmp(name, "YLAY", 4);
}

static void AddSprites(void)
{
    const int end = FindLump("T_START", 0);
    int i;

    NewLump("SS_START");
    for (i = 0; i < end; i++)
    {
        if (strcmp(dir[i].name, ".") && strlen(dir[i].name) >= 6
         && !SkipSprite(dir[i].name))
        {
            AddSprite(i, dir[i].name);
        }
    }
    NewLump("SS_END");
}

// ---------------------------------------------------------------------
// Walls and flats

// TEXTURE1 is the PC's own layout (little-endian, one patch each); each
// texture's lump is its columns, top to bottom, left to right.  A dummy
// goes first, since texture 0 means "no texture".
static void AddTextures(void)
{
    const int t1 = FindLump("TEXTURE1", 0);
    int size, n, i;
    byte *t;
    buf_t *pn, *tx;
    buf_t list = { 0 };

    if (t1 < 0)
    {
        return;
    }
    t = LumpData(t1, &size);
    n = size >= 4 ? LE32(t) : 0;
    if (n <= 0 || 4 + 4 * n > size)
    {
        free(t);
        return;
    }

    pn = NewLump("PNAMES");
    B_Long(pn, n + 1);
    B_Name(pn, "JPAT000");
    for (i = 0; i < n; i++)
    {
        char name[9];

        M_snprintf(name, 9, "JPAT%03d", i + 1);
        B_Name(pn, name);
    }

    tx = NewLump("TEXTURE1");
    B_Long(tx, n + 1);
    for (i = 0; i < n + 1; i++)
    {
        B_Long(tx, 4 + 4 * (n + 1) + 32 * i);
    }
    for (i = 0; i < n + 1; i++)
    {
        const byte *e = i ? t + LE32(t + 4 + 4 * (i - 1)) : NULL;
        char name[9];
        int k;

        if (e != NULL && (e < t || e + 22 > t + size))
        {
            e = NULL;
        }
        memset(name, 0, 9);
        if (e != NULL)
        {
            memcpy(name, e, 8);
            for (k = 0; k < 8; k++)
            {
                name[k] = toupper((unsigned char) name[k]);
            }
        }
        else
        {
            M_StringCopy(name, "JDUMMY", 9);
        }
        B_Name(tx, name);
        B_Long(tx, 0);
        B_Short(tx, e ? LE16(e + 12) : 8);
        B_Short(tx, e ? LE16(e + 14) : 8);
        B_Long(tx, 0);
        B_Short(tx, 1);
        B_Short(tx, 0);
        B_Short(tx, 0);
        B_Short(tx, i);
        B_Short(tx, 1);
        B_Short(tx, 0);
        B_Add(&list, name, 9);
    }

    for (i = 0; i < n + 1; i++)
    {
        const char *name = (const char *) list.data + 9 * i;
        const int j = i ? FindLump(name, FindLump("T_START", 0)) : -1;
        const byte *e = i ? t + LE32(t + 4 + 4 * (i - 1)) : NULL;
        const int w = e ? LE16(e + 12) : 8, h = e ? LE16(e + 14) : 8;
        char pname[9];
        byte *pix = calloc(w * h, 1), *raw;
        int rs, x, y;

        M_snprintf(pname, 9, "JPAT%03d", i);
        if (j >= 0)
        {
            raw = LumpData(j, &rs);
            for (x = 0; x < w; x++)
            {
                for (y = 0; y < h; y++)
                {
                    if (x * h + y < rs)
                    {
                        pix[y * w + x] = raw[x * h + y];
                    }
                }
            }
            free(raw);
        }
        MakePatch(NewLump(pname), pix, w, h, 0, 0, false);
        free(pix);
    }
    free(list.data);
    free(t);
}

static void AddFlats(void)
{
    const int start = FindLump("F_START", 0), end = FindLump("F_END", 0);
    int i;

    if (start < 0 || end < start)
    {
        return;
    }
    NewLump("FF_START");
    for (i = start + 1; i < end; i++)
    {
        int size;
        byte *d = LumpData(i, &size);

        if (size >= 4096)
        {
            B_Add(NewLump(dir[i].name), d, 4096);
        }
        free(d);
    }
    NewLump("FF_END");
}

// ---------------------------------------------------------------------
// Pictures

// A picture lump: width, height, depth (3: 8 bits), then rows.
static byte *Picture(const char *name, int *w, int *h)
{
    const int i = FindLump(name, 0);
    int size;
    byte *d, *pix;

    if (i < 0)
    {
        return NULL;
    }
    d = LumpData(i, &size);
    *w = BE16(d);
    *h = BE16(d + 2);
    if (size < 16 || BE16(d + 4) != 3 || *w <= 0 || *h <= 0
     || 16 + *w * *h > size)
    {
        free(d);
        return NULL;
    }
    pix = malloc(*w * *h);
    memcpy(pix, d + 16, *w * *h);
    free(d);
    return pix;
}

static void AddTitle(void)
{
    int w, h;
    byte *pix = Picture("TITLE", &w, &h);

    if (pix == NULL)
    {
        return;
    }
    if (w != 320 || h != 200)
    {
        // the GBA's 240x160 screen, centred on black
        byte *big = calloc(320 * 200, 1);
        const int ox = (320 - MIN(w, 320)) / 2, oy = (200 - MIN(h, 200)) / 2;
        int y;

        for (y = 0; y < MIN(h, 200); y++)
        {
            memcpy(big + (oy + y) * 320 + ox, pix + y * w, MIN(w, 320));
        }
        free(pix);
        pix = big;
        w = 320;
        h = 200;
    }
    MakePatch(NewLump("TITLEPIC"), pix, w, h, 0, 0, false);
    free(pix);
}

// The status bar's art, under names of its own (J...) so the PC's bar,
// still used by the fullscreen HUD, keeps its own.  Colour 0 is see-
// through except in the bar itself.
static void AddPic(const char *from, const char *to, boolean masked)
{
    int w, h;
    byte *pix = Picture(from, &w, &h);

    if (pix != NULL)
    {
        MakePatch(NewLump(to), pix, w, h, 0, 0, masked);
        free(pix);
    }
}

static void AddStatusBar(void)
{
    static const char *const keys[6] = {
        "CKEY_B", "CKEY_Y", "CKEY_R", "SKEY_B", "SKEY_Y", "SKEY_R",
    };
    char from[9], to[9];
    int i;

    if (FindLump("STBAR", 0) < 0 || FindLump("FACE00", 0) < 0)
    {
        return;
    }
    AddPic("STBAR", "JSTBAR", false);
    AddPic("MINUS", "JMINUS", true);
    AddPic("PERCENT", "JPRCNT", true);
    for (i = 0; i < 10; i++)
    {
        M_snprintf(from, sizeof(from), "NUM_%d", i);
        M_snprintf(to, sizeof(to), "JNUM%d", i);
        AddPic(from, to, true);
    }
    for (i = 0; i < 6; i++)
    {
        M_snprintf(to, sizeof(to), "JKEY%d", i);
        AddPic(keys[i], to, true);
        M_snprintf(from, sizeof(from), "MICRO_%d", i + 2);
        M_snprintf(to, sizeof(to), "JMICRO%d", i + 2);
        AddPic(from, to, true);
    }
    for (i = 0; i < 42; i++)
    {
        M_snprintf(from, sizeof(from), "FACE%02d", i);
        M_snprintf(to, sizeof(to), "JFACE%02d", i);
        AddPic(from, to, false);
    }
}

// The menus: the Jaguar's logo, skull, skill names, slider and "Paused",
// and the PC menu's other entries written in its menu font.  Capitals
// are 16 rows, small letters 12 (their tops level with a capital's
// fifth row); from b on, a small letter's lump is one past its code,
// and the two after z are the full stop and the exclamation mark.

static const char *GlyphName(int c, char *name)
{
    if (c >= 'A' && c <= 'Z')
    {
        M_snprintf(name, 9, "CHAR_%03d", c);
    }
    else if (c == 'a')
    {
        M_snprintf(name, 9, "CHAR_097");
    }
    else if (c > 'a' && c <= 'z')
    {
        M_snprintf(name, 9, "CHAR_%03d", c + 1);
    }
    else if (c == '.')
    {
        M_snprintf(name, 9, "CHAR_124");
    }
    else if (c == '!')
    {
        M_snprintf(name, 9, "CHAR_125");
    }
    else
    {
        return NULL;
    }
    return name;
}

// MAXW > 0 narrows wider text to fit (the PC menu puts values beside some
// entries at fixed places).
static void AddMenuText(const char *lump, const char *text, int maxw)
{
    const int h = 18;
    int width = 0, pass, x;
    byte *pix = NULL;
    const char *t;

    // measure, then draw
    for (pass = 0; pass < 2; pass++)
    {
        x = 0;
        for (t = text; *t; t++)
        {
            char name[9];
            int w, gh, y;
            byte *g;

            if (*t == ' ' || GlyphName(*t, name) == NULL
             || (g = Picture(name, &w, &gh)) == NULL)
            {
                x += 8;
                continue;
            }
            if (pass)
            {
                const int top = *t >= 'A' && *t <= 'Z' ? 0 : 4;

                for (y = 0; y < gh && top + y < h; y++)
                {
                    int k;

                    for (k = 0; k < w; k++)
                    {
                        if (g[y * w + k])
                        {
                            pix[(top + y) * width + x + k] = g[y * w + k];
                        }
                    }
                }
            }
            free(g);
            x += w + 1;
        }
        if (!pass)
        {
            width = MAX(x, 1);
            pix = calloc(width * h, 1);
        }
    }
    if (maxw > 0 && width > maxw)
    {
        byte *narrow = malloc(maxw * h);
        int y;

        for (y = 0; y < h; y++)
        {
            for (x = 0; x < maxw; x++)
            {
                narrow[y * maxw + x] = pix[y * width + x * width / maxw];
            }
        }
        free(pix);
        pix = narrow;
        width = maxw;
    }
    MakePatch(NewLump(lump), pix, width, h, 0, 0, true);
    free(pix);
}

static void AddMenus(void)
{
    static const char *const text[][2] = {
        { "M_NGAME", "New Game" },      { "M_NEWG", "New Game" },
        { "M_OPTION", "Options" },      { "M_OPTTTL", "Options" },
        { "M_LOADG", "Load Game" },     { "M_LGTTL", "Load Game" },
        { "M_SAVEG", "Save Game" },     { "M_SGTTL", "Save Game" },
        { "M_QUITG", "Quit Game" },     { "M_ENDGAM", "End Game" },
        { "M_RDTHIS", "Read This!" },   { "M_MESSG", "Messages" },
        { "M_DETAIL", "Detail" },       { "M_SCRNSZ", "Screen Size" },
        { "M_MSENS", "Mouse Speed" },   { "M_SVOL", "Sound Volume" },
        { "M_SFXVOL", "Effects" },      { "M_MUSVOL", "Music" },
        { "M_MSGON", "On" },            { "M_MSGOFF", "Off" },
        { "M_GDHIGH", "High" },         { "M_GDLOW", "Low" },
        { "M_CRISPY", "Crispness" },
    };
    static const char *const skills[5] = {
        "M_JKILL", "M_ROUGH", "M_HURT", "M_ULTRA", "M_NMARE",
    };
    char from[9];
    int i, w, h;
    byte *pix;

    if (FindLump("CHAR_065", 0) < 0 || FindLump("M_DOOM", 0) < 0)
    {
        return;
    }
    for (i = 0; i < (int) arrlen(text); i++)
    {
        // "Messages" ends before its value at x + 120
        AddMenuText(text[i][0], text[i][1],
                    !strcmp(text[i][0], "M_MESSG") ? 112 : 0);
    }
    for (i = 0; i < 5; i++)
    {
        M_snprintf(from, sizeof(from), "SKILL%d", i);
        AddPic(from, skills[i], true);
    }
    AddPic("M_DIFF", "M_SKILL", true);
    AddPic("PAUSED", "M_PAUSE", true);
    AddPic("M_SKULL1", "M_SKULL1", true);
    AddPic("M_SKULL2", "M_SKULL2", true);

    // the logo, centred where the PC menu puts its own (x 94)
    if ((pix = Picture("M_DOOM", &w, &h)) != NULL)
    {
        MakePatch(NewLump("M_DOOM"), pix, w, h, 94 - (320 - w) / 2, 0, true);
        free(pix);
    }

    // the slider: the track's ends and a middle cell, and the knob
    if ((pix = Picture("O_STRACK", &w, &h)) != NULL && w >= 24)
    {
        static const char *const parts[3] = { "M_THERML", "M_THERMM", "M_THERMR" };
        const int from_x[3] = { 0, w / 2 - 4, w - 8 };
        byte cell[8 * 16];
        int k, y;

        for (k = 0; k < 3; k++)
        {
            for (y = 0; y < 16; y++)
            {
                memcpy(cell + y * 8, pix + MIN(y, h - 1) * w + from_x[k], 8);
            }
            MakePatch(NewLump(parts[k]), cell, 8, MIN(h, 16), 0, 0, true);
        }
        free(pix);
    }
    AddPic("O_SLIDER", "M_THERMO", true);

    // the credits page in DOOM2's demo loop
    AddPic("CREDITS", "CREDIT", false);

    // the intermission: its own labels and big numbers (each digit
    // right-aligned in a cell as wide as a 0, as DOOM's counters expect)
    AddPic("I_KILLS", "WIOSTK", true);
    AddPic("I_ITEMS", "WIOSTI", true);
    AddPic("I_SECRET", "WIOSTS", true);
    AddPic("I_SECRET", "WISCRT2", true);
    AddPic("I_FINISH", "WIF", true);
    AddPic("I_FRAGS", "WIFRGS", true);
    AddPic("PERCENT", "WIPCNT", true);
    AddPic("MINUS", "WIMINUS", true);
    AddMenuText("WIENTER", "Entering", 0);
    AddMenuText("WITIME", "Time", 0);
    AddMenuText("WIPAR", "Par", 0);
    AddMenuText("WIMSTT", "Total", 0);
    AddMenuText("WISUCKS", "Sucks", 0);
    for (i = 0; i < 10; i++)
    {
        char to[9];

        M_snprintf(from, sizeof(from), "NUM_%d", i);
        M_snprintf(to, sizeof(to), "WINUM%d", i);
        if ((pix = Picture(from, &w, &h)) != NULL)
        {
            MakePatch(NewLump(to), pix, w, h, w - 14, 0, true);
            free(pix);
        }
    }
}

// ---------------------------------------------------------------------
// Music (the Jaguar's only)
//
// The cartridge has ten songs named after the PC levels they came from,
// played on its title and intermission screens, and a set of sampled
// instruments.  Each song goes in as a "JAGSONG" lump under DOOM2's
// music names, so the levels get music too; levels whose PC song is not
// on the cartridge borrow one that is.

static const char *const doom2music[MAXMAPS] = {
    "RUNNIN", "STALKS", "COUNTD", "BETWEE", "DOOM", "THE_DA", "SHAWN",
    "DDTBLU", "IN_CIT", "DEAD", "STLKS2", "THEDA2", "DOOM2", "DDTBL2",
    "RUNNI2", "DEAD2", "STLKS3", "ROMERO", "SHAWN2", "MESSAG", "COUNT2",
    "DDTBL3", "AMPIE", "THEDA3", "ADRIAN", "MESSG2", "ROMER2", "TENSE",
    "SHAWN3", "OPENIN", "EVIL", "ULTIMA",
};

// the song for each level, by the PC level it is named after
static const char *const jagmusic[MAXMAPS] = {
    "E1M1", "E1M2", "E3M2", "E1M4", "E2M1", "E1M6", "E2M2", "E2M8",
    "E2M1", "E2M2", "E2M3", "E1M4", "E1M2", "E2M6", "E3M2", "E2M8",
    "E2M6", "E3M2", "E1M6", "E2M3", "E1M4", "E2M1", "E2M8", "E1M2",
    "E1M1", "E1M2", "E1M4", "E1M6", "E2M1", "E2M2", "E2M3", "E3M2",
};

static void AddSong(const char *lump, const char *song)
{
    char name[9];
    byte *d;
    int i, size;
    buf_t *b;

    M_snprintf(name, sizeof(name), "M_%s", song);
    i = FindLump(name, 0);
    if (i < 0)
    {
        return;
    }
    d = LumpData(i, &size);
    if (size > 0x30)
    {
        b = NewLump(lump);
        B_Add(b, "JAGSONG", 8);
        B_Add(b, d, size);
    }
    free(d);
}

static void AddMusic(void)
{
    const int start = FindLump("INSTSTRT", 0), end = FindLump("INSTEND", 0);
    char name[9];
    buf_t *b;
    int i, count = 0, countpos;

    if (start < 0 || end < start || FindLump("M_INTRO", 0) < 0)
    {
        return;
    }
    b = NewLump("JAGINSTR");
    B_Add(b, "JAGINSTR", 8);
    countpos = b->size;
    B_Add(b, "\0\0", 2);
    for (i = start + 1; i < end; i++)
    {
        // I001..I127 are instruments by General MIDI number, P035.. drums
        // by key; a song names a drum with the high bit set
        const char *n = dir[i].name;
        int id, size;
        byte *d;

        if ((n[0] != 'I' && n[0] != 'P') || !isdigit(n[1]))
        {
            continue;
        }
        id = atoi(n + 1) & 0x7f;
        if (n[0] == 'P')
        {
            id |= 0x80;
        }
        d = LumpData(i, &size);
        if (size > 28)
        {
            B_Byte(b, id);
            B_Byte(b, size & 0xff);
            B_Byte(b, (size >> 8) & 0xff);
            B_Byte(b, (size >> 16) & 0xff);
            B_Byte(b, (size >> 24) & 0xff);
            B_Add(b, d, size);
            count++;
        }
        free(d);
    }
    b->data[countpos] = count & 0xff;
    b->data[countpos + 1] = count >> 8;

    for (i = 0; i < MAXMAPS; i++)
    {
        M_snprintf(name, sizeof(name), "D_%s", doom2music[i]);
        AddSong(name, jagmusic[i]);
    }
    AddSong("D_DM2TTL", "INTRO");
    AddSong("D_DM2INT", "E2M2");
    AddSong("D_READ_M", "E2M6");
}

// ---------------------------------------------------------------------
// Levels

static const char *const mapnames[MAXMAPS] = {
    "Hangar", "Plant", "Toxin Refinery", "Command Control", "Phobos Lab",
    "Central Processing", "Computer Station", "Phobos Anomaly",
    "Deimos Anomaly", "Containment Area", "Refinery", "Deimos Lab",
    "Command Center", "Halls of the Damned", "Spawning Vats",
    "Tower of Babel", "Hell Keep", "Pandemonium", "House of Pain",
    "Unholy Cathedral", "Mt. Erebus", "Limbo", "Dis", "Military Base",
    // the GBA's deathmatch levels, by the lumps they come from
    "Deathmatch E1M4", "Deathmatch E1M1", "Deathmatch E3M7",
    "Deathmatch E1M2", "Deathmatch E3M5", "Deathmatch E3M4",
    "Deathmatch E1M3", "Deathmatch E1M5",
};

static const char *const gbadm[8] = {
    "E1M4", "E1M1", "E3M7", "E1M2", "E3M5", "E3M4", "E1M3", "E1M5",
};

static const char *const maplumps[10] = {
    "THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS",
    "NODES", "SECTORS", "REJECT", "BLOCKMAP",
};

static boolean havemap[MAXMAPS + 1];

static int FixedToShort(const byte *p)
{
    return BE32(p) >> 16;
}

// The map whose marker is lump M, as MAPnn.
static void AddMap(int m, int num)
{
    char name[9];
    int k;

    M_snprintf(name, 9, "MAP%02d", num);
    NewLump(name);
    for (k = 0; k < 10; k++)
    {
        const int i = m + 1 + k;
        int size, j;
        byte *d;
        buf_t *b;

        if (i >= numdir || strcasecmp(dir[i].name, maplumps[k]))
        {
            NewLump(maplumps[k]);
            continue;
        }
        d = LumpData(i, &size);
        b = NewLump(maplumps[k]);
        if (jagmode == JAG_32X && k == 3)        // VERTEXES: fixed x, y
        {
            for (j = 0; j + 8 <= size; j += 8)
            {
                B_Short(b, FixedToShort(d + j));
                B_Short(b, FixedToShort(d + j + 4));
            }
        }
        else if (jagmode == JAG_32X && k == 6)   // NODES: fixed, then children
        {
            for (j = 0; j + 56 <= size; j += 56)
            {
                int f;

                for (f = 0; f < 12; f++)
                {
                    B_Short(b, FixedToShort(d + j + 4 * f));
                }
                B_Short(b, BE32(d + j + 48));
                B_Short(b, BE32(d + j + 52));
            }
        }
        else if (jagmode == JAG_32X && k == 9)   // BLOCKMAP: big-endian
        {
            for (j = 0; j + 2 <= size; j += 2)
            {
                B_Short(b, BE16(d + j));
            }
        }
        else
        {
            B_Add(b, d, size);
        }
        // The GBA's deathmatch levels have no player 1 start: one at the
        // first deathmatch start, so they can be walked alone too.
        if (k == 0)
        {
            int first = -1, p1 = 0;

            for (j = 0; j + 10 <= size; j += 10)
            {
                const int type = LE16(d + j + 6);

                p1 |= type == 1;
                if (type == 11 && first < 0)
                {
                    first = j;
                }
            }
            if (!p1 && first >= 0)
            {
                B_Add(b, d + first, 6);
                B_Short(b, 1);
                B_Short(b, 7);
            }
        }
        free(d);
    }
    havemap[num] = true;
}

static int AddMaps(void)
{
    int i, count = 0;

    memset(havemap, 0, sizeof(havemap));
    for (i = 1; i <= 24; i++)
    {
        char name[9];
        const int m = (M_snprintf(name, 9, "MAP%02d", i), FindLump(name, 0));

        if (m >= 0)
        {
            AddMap(m, i);
            count++;
        }
    }
    if (jagmode == JAG_GBA)
    {
        const int after = FindLump("MAP24", 0);

        for (i = 0; i < 8; i++)
        {
            const int m = FindLump(gbadm[i], after < 0 ? 0 : after);

            if (m >= 0)
            {
                AddMap(m, 25 + i);
                count++;
            }
        }
    }
    return count;
}

// ---------------------------------------------------------------------
// Intermission level names, drawn in DOOM2.WAD's small font

static const byte *IwadLump(const byte *file, int filesize, const char *name, int *size)
{
    int n, d, i;

    if (filesize < 12)
    {
        return NULL;
    }
    n = LE32(file + 4);
    d = LE32(file + 8);
    for (i = n - 1; i >= 0; i--)
    {
        const byte *e = file + d + 16 * i;

        if (d + 16 * i + 16 <= filesize && !strncasecmp((const char *) e + 8, name, 8)
         && LE32(e) + LE32(e + 4) <= filesize)
        {
            *size = LE32(e + 4);
            return file + LE32(e);
        }
    }
    return NULL;
}

static void BlitPatch(byte *dst, int dw, int dh, const byte *p, int size, int x, int y)
{
    const int w = LE16(p);
    int c;

    for (c = 0; c < w && 8 + 4 * c + 4 <= size; c++)
    {
        int ofs = LE32(p + 8 + 4 * c);

        while (ofs >= 0 && ofs + 2 < size && p[ofs] != 0xff)
        {
            const int top = p[ofs], len = p[ofs + 1];
            int r;

            for (r = 0; r < len && ofs + 3 + r < size; r++)
            {
                const int xx = x + c, yy = y + top + r;

                if (xx >= 0 && xx < dw && yy >= 0 && yy < dh)
                {
                    dst[yy * dw + xx] = p[ofs + 3 + r] ? p[ofs + 3 + r] : 1;
                }
            }
            ofs += len + 4;
        }
    }
}

static void AddNameGraphic(const byte *d2, int d2size, int map, const char *text)
{
    int w = 0, h = 0, x = 0, i, pass;
    byte *pix = NULL;
    char name[9];

    for (pass = 0; pass < 2; pass++)
    {
        x = 0;
        for (i = 0; text[i]; i++)
        {
            char nm[9];
            int size;
            const int c = toupper((unsigned char) text[i]);
            const byte *g;

            M_snprintf(nm, 9, "STCFN%03d", c);
            g = c == ' ' ? NULL : IwadLump(d2, d2size, nm, &size);
            if (g != NULL && pass == 1)
            {
                BlitPatch(pix, w, h, g, size, x, 0);
            }
            if (g != NULL && pass == 0 && LE16(g + 2) > h)
            {
                h = LE16(g + 2);
            }
            x += g ? LE16(g) + 1 : 4;
        }
        if (pass == 0)
        {
            w = MAX(x, 2);
            h = MAX(h, 2);
            pix = calloc(w * h, 1);
        }
    }
    // twice the size, as Doom II's own level names are drawn
    {
        byte *big = malloc(w * h * 4);
        int yy, xx;

        for (yy = 0; yy < h * 2; yy++)
        {
            for (xx = 0; xx < w * 2; xx++)
            {
                big[yy * w * 2 + xx] = pix[(yy / 2) * w + xx / 2];
            }
        }
        M_snprintf(name, 9, "CWILV%02d", map - 1);
        MakePatch(NewLump(name), big, w * 2, h * 2, 0, 0, true);
        free(big);
    }
    free(pix);
}

static void AddNames(const char *doom2wad)
{
    byte *d2 = NULL;
    int size, i;

    if (doom2wad == NULL || !M_FileExists(doom2wad))
    {
        return;
    }
    size = M_ReadFile(doom2wad, &d2);
    for (i = 1; i <= MAXMAPS; i++)
    {
        if (!havemap[i])
        {
            continue;
        }
        if (FindLump("CHAR_065", 0) >= 0)
        {
            // the Jaguar's own menu font
            char name[9];

            M_snprintf(name, 9, "CWILV%02d", i - 1);
            AddMenuText(name, mapnames[i - 1], 0);
        }
        else
        {
            AddNameGraphic(d2, size, i, mapnames[i - 1]);
        }
    }
    Z_Free(d2);
}

// ---------------------------------------------------------------------

const char *JAG_ConsoleName(jagconsole_t c)
{
    switch (c)
    {
        case JAG_JAGUAR: return "Atari Jaguar";
        case JAG_32X:    return "Sega 32X";
        case JAG_GBA:    return "Game Boy Advance";
        default:         return "console";
    }
}

static const char *ConvName(jagconsole_t c)
{
    switch (c)
    {
        case JAG_32X: return "32xdoom-converted.wad";
        case JAG_GBA: return "gbadoom-converted.wad";
        default:      return "jagdoom-converted.wad";
    }
}

// Which console, from the cart's header and its WAD.
static jagconsole_t Identify(const byte *f, int size, int base)
{
    if (size > 0x110 && !memcmp(f + 0x100, "SEGA 32X", 8))
    {
        return JAG_32X;
    }
    if (size > 0xc0 && f[0xb2] == 0x96)   // the GBA header's fixed byte
    {
        return JAG_GBA;
    }
    return base >= 0 ? JAG_JAGUAR : JAG_NONE;
}

jagconsole_t JAG_RomType(const char *path)
{
    byte *f = NULL;
    int size;
    jagconsole_t c = JAG_NONE;

    FILE *h = M_fopen(path, "rb");
    long len;

    if (h == NULL)
    {
        return JAG_NONE;
    }
    len = M_FileLength(h);
    fclose(h);
    // the carts are 2 to 8 MB
    size = len >= 1024 * 1024 && len <= 16 * 1024 * 1024 ? M_ReadFile(path, &f) : 0;
    if (size > 0)
    {
        const int base = FindWad(f, size);

        if (base >= 0 && WadAt(f, size, base) > 0)
        {
            c = Identify(f, size, base);
        }
    }
    if (f != NULL)
    {
        Z_Free(f);
    }
    return c;
}

char *JAG_PrepareWad(const char *rompath, const char *doom2wad)
{
    byte *data = NULL;
    char *out;
    char stamp[64];
    int size, count;

    size = M_ReadFile(rompath, &data);
    rom = data;
    romsize = size;
    wadbase = FindWad(data, size);
    if (wadbase < 0)
    {
        I_Error("%s does not hold Jaguar, 32X or GBA Doom's data.", rompath);
    }
    jagmode = Identify(data, size, wadbase);
    out = M_StringJoin(configdir, ConvName(jagmode), NULL);

    // the same ROM and this version made it already?
    M_snprintf(stamp, sizeof(stamp), "JAGCONV %d %d %08x", VERSION, jagmode, size);
    if (M_FileExists(out))
    {
        byte *old = NULL;
        const int oldsize = M_ReadFile(out, &old);

        if (oldsize > 64 && !memcmp(old + 12, stamp, strlen(stamp) + 1))
        {
            Z_Free(old);
            Z_Free(data);
            printf("%s Doom: using %s\n", JAG_ConsoleName(jagmode), out);
            return out;
        }
        Z_Free(old);
    }

    ReadDirectory();
    B_Add(NewLump("JAGCONV"), stamp, strlen(stamp) + 1);
    count = AddMaps();
    AddTextures();
    AddFlats();
    AddSprites();
    AddTitle();
    AddNames(doom2wad);
    AddStatusBar();
    AddMenus();
    if (jagmode == JAG_JAGUAR)
    {
        AddMusic();
    }
    WriteWad(out);
    free(dir);
    dir = NULL;
    Z_Free(data);
    rom = NULL;
    printf("%s Doom: wrote %s (%d levels)\n", JAG_ConsoleName(jagmode), out, count);
    return out;
}

// ---------------------------------------------------------------------
// Rules

boolean JAG_HasMap(int map)
{
    switch (jagmode)
    {
        case JAG_32X: return (map >= 1 && map <= 15) || map == 23 || map == 24;
        case JAG_GBA: return map >= 1 && map <= 32;
        default:      return map >= 1 && map <= 24;
    }
}

// Toxin Refinery's secret exit leads to Military Base, which goes on to
// Command Control.  The 32X has no levels 16 to 22: Spawning Vats leads
// to Dis.  The deathmatch levels just follow each other.
int JAG_NextMap(int map, boolean secret)
{
    if (secret && map == 3)
    {
        return 24;
    }
    if (map == 24)
    {
        return 4;
    }
    if (jagmode == JAG_32X && map == 15)
    {
        return 23;
    }
    if (map == 32)
    {
        return 25;
    }
    return map + 1;
}

boolean JAG_FinaleAfter(int map)
{
    return map == 23;
}

// By the part of the game: Phobos, Deimos, then Hell.
const char *JAG_Sky(int map)
{
    if (map <= 8 || map == 24)
    {
        return "SKY1";
    }
    if (map <= 16)
    {
        return "SKY2";
    }
    return "SKY3";
}

const char *JAG_FinaleText(void)
{
    return "     id software\n"
           "     salutes you!\n"
           "\n"
           "  the horrors of hell\n"
           "  could not kill you.\n"
           "  their most cunning\n"
           "  traps were no match\n"
           "  for you. you have\n"
           "  proven yourself the\n"
           "  best of all!\n"
           "\n"
           "  congratulations!";
}

void JAG_SetLevelNames(void)
{
    static const char *const hustr[MAXMAPS] = {
        HUSTR_1, HUSTR_2, HUSTR_3, HUSTR_4, HUSTR_5, HUSTR_6, HUSTR_7,
        HUSTR_8, HUSTR_9, HUSTR_10, HUSTR_11, HUSTR_12, HUSTR_13, HUSTR_14,
        HUSTR_15, HUSTR_16, HUSTR_17, HUSTR_18, HUSTR_19, HUSTR_20, HUSTR_21,
        HUSTR_22, HUSTR_23, HUSTR_24, HUSTR_25, HUSTR_26, HUSTR_27, HUSTR_28,
        HUSTR_29, HUSTR_30, HUSTR_31, HUSTR_32,
    };
    int i;

    for (i = 0; i < MAXMAPS; i++)
    {
        char buf[64];

        M_snprintf(buf, sizeof(buf), "level %d: %s", i + 1, mapnames[i]);
        DEH_AddStringReplacement(hustr[i], buf);
    }
}
