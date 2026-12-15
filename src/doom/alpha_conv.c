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
//  [Daniel DOOM] The 1993 alphas' maps played in this engine.
//
//  The alphas' DOOM.WAD (0.3 from February, 0.4 from April and 0.5 from
//  May 1993) keeps its maps as FLATNAME, POINTS, LINES, SECTORS and
//  THINGS lumps, with no nodes, and its pictures in a smaller format.
//  This turns it into a PWAD this engine loads over a Doom IWAD:
//
//   - each map in release format, with ZDoom extended nodes (XNOD) built
//     here, so split points keep their exact position;
//   - the wall patches rewritten as release pictures and the flats
//     copied, both moved to the IWAD's palette;
//   - TEXTURE1 and PNAMES from the alpha's TEXTURES and PNAMES (0.3 and
//     0.4 textures have no names, so they get made-up ones);
//   - a SWITCHES lump for 0.5's switch textures.
//
//  The game itself is release Doom: monsters, weapons and sounds come
//  from the IWAD.  Only the maps and their look are the alpha's.  The
//  few places where the alpha maps can't be finished in release rules
//  are patched (the same table the alpha engines use), and the maps keep
//  their own order: E1M10 and the rest go in episode 2's slots.
//

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "i_system.h"
#include "m_config.h"
#include "m_misc.h"
#include "w_wad.h"
#include "z_zone.h"

#include "alpha_conv.h"

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#define CLAMP(lo, hi, v) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

boolean alphamaps = false;

static int alpha_version;

#define MAXALPHAMAPS 36

typedef struct
{
    char name[9];       // the alpha's own name
    int episode, map;   // the slot it is played in
} alphamap_t;

static alphamap_t alphamap_list[MAXALPHAMAPS];
static int num_alphamaps;

// --- little-endian reading and an output buffer ----------------------------

static int RdShort(const byte *p) { return (short) (p[0] | (p[1] << 8)); }
static int RdLong(const byte *p)
{
    return (int) (p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned) p[3] << 24));
}

typedef struct
{
    byte *data;
    int len, cap;
} buf_t;

static void B_Put(buf_t *b, const void *p, int n)
{
    if (b->len + n > b->cap)
    {
        b->cap = (b->len + n) * 2 + 1024;
        b->data = I_Realloc(b->data, b->cap);
    }
    if (p != NULL)
    {
        memcpy(b->data + b->len, p, n);
    }
    else
    {
        memset(b->data + b->len, 0, n);
    }
    b->len += n;
}

static void B_Byte(buf_t *b, int v) { byte c = (byte) v; B_Put(b, &c, 1); }
static void B_Short(buf_t *b, int v)
{
    byte c[2] = { v & 0xff, (v >> 8) & 0xff };
    B_Put(b, c, 2);
}
static void B_Long(buf_t *b, int v)
{
    byte c[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff,
                  ((unsigned) v >> 24) & 0xff };
    B_Put(b, c, 4);
}
static void B_Name(buf_t *b, const char *name)
{
    char n[8];

    memset(n, 0, sizeof(n));
    memcpy(n, name, MIN(strlen(name), 8));
    B_Put(b, n, 8);
}

// --- the alpha's WAD -------------------------------------------------------

typedef struct
{
    char name[9];
    const byte *data;
    int size;
} alump_t;

static byte *awad;
static int awad_len;
static alump_t *alumps;
static int num_alumps;

static boolean ReadAlphaWad(const char *path)
{
    FILE *f = M_fopen(path, "rb");
    int i, dir;

    if (f == NULL)
    {
        printf("Alpha maps: can't open %s\n", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    awad_len = ftell(f);
    fseek(f, 0, SEEK_SET);
    awad = malloc(awad_len > 0 ? awad_len : 1);
    if (awad_len < 12 || fread(awad, 1, awad_len, f) != (size_t) awad_len)
    {
        fclose(f);
        printf("Alpha maps: can't read %s\n", path);
        return false;
    }
    fclose(f);

    if (memcmp(awad, "IWAD", 4) && memcmp(awad, "PWAD", 4))
    {
        printf("Alpha maps: %s is not a WAD\n", path);
        return false;
    }
    num_alumps = RdLong(awad + 4);
    dir = RdLong(awad + 8);
    if (num_alumps <= 0 || dir < 0 || dir + num_alumps * 16 > awad_len)
    {
        printf("Alpha maps: %s is damaged\n", path);
        return false;
    }
    alumps = calloc(num_alumps, sizeof(*alumps));
    for (i = 0; i < num_alumps; i++)
    {
        const byte *e = awad + dir + 16 * i;
        int pos = RdLong(e), size = RdLong(e + 4);

        if (pos < 0 || size < 0 || pos + size > awad_len)
        {
            pos = size = 0;
        }
        alumps[i].data = awad + pos;
        alumps[i].size = size;
        memcpy(alumps[i].name, e + 8, 8);
        alumps[i].name[8] = '\0';
    }
    return true;
}

static int AlphaLump(const char *name)
{
    int i;

    for (i = num_alumps - 1; i >= 0; i--)
    {
        if (!strncasecmp(alumps[i].name, name, 8))
        {
            return i;
        }
    }
    return -1;
}

// --- palette ---------------------------------------------------------------

static byte remap[256];

static void MakeRemap(void)
{
    const int alpha = AlphaLump("PLAYPAL");
    const byte *ours = W_CacheLumpName("PLAYPAL", PU_STATIC);
    int i, j;

    for (i = 0; i < 256; i++)
    {
        remap[i] = i;
    }
    if (alpha < 0 || alumps[alpha].size < 768)
    {
        return;
    }
    for (i = 0; i < 256; i++)
    {
        const byte *c = alumps[alpha].data + i * 3;
        int best = 0, bestd = 1 << 30;

        if (!memcmp(c, ours + i * 3, 3))
        {
            continue;
        }
        for (j = 0; j < 256; j++)
        {
            const int dr = c[0] - ours[j * 3], dg = c[1] - ours[j * 3 + 1],
                      db = c[2] - ours[j * 3 + 2];
            const int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;

            if (d < bestd)
            {
                bestd = d;
                best = j;
            }
        }
        remap[i] = best;
    }
}

// --- the output WAD --------------------------------------------------------

typedef struct
{
    char name[9];
    byte *data;
    int size;
} olump_t;

static olump_t *olumps;
static int num_olumps, max_olumps;

static void OutLump(const char *name, byte *data, int size)
{
    if (num_olumps == max_olumps)
    {
        max_olumps = max_olumps * 2 + 256;
        olumps = I_Realloc(olumps, max_olumps * sizeof(*olumps));
    }
    M_StringCopy(olumps[num_olumps].name, name, 9);
    olumps[num_olumps].data = data;
    olumps[num_olumps].size = size;
    num_olumps++;
}

static void OutBuf(const char *name, buf_t *b)
{
    OutLump(name, b->data, b->len);
    b->data = NULL;
    b->len = b->cap = 0;
}

static boolean OutWrite(const char *path)
{
    FILE *f = M_fopen(path, "wb");
    int i, pos = 12;
    buf_t hdr = {0};

    if (f == NULL)
    {
        printf("Alpha maps: can't write %s\n", path);
        return false;
    }
    B_Put(&hdr, "PWAD", 4);
    B_Long(&hdr, num_olumps);
    for (i = 0; i < num_olumps; i++)
    {
        pos += olumps[i].size;
    }
    B_Long(&hdr, pos);
    fwrite(hdr.data, 1, hdr.len, f);
    pos = 12;
    for (i = 0; i < num_olumps; i++)
    {
        if (olumps[i].size > 0)
        {
            fwrite(olumps[i].data, 1, olumps[i].size, f);
        }
    }
    hdr.len = 0;
    for (i = 0; i < num_olumps; i++)
    {
        B_Long(&hdr, pos);
        B_Long(&hdr, olumps[i].size);
        B_Name(&hdr, olumps[i].name);
        pos += olumps[i].size;
    }
    fwrite(hdr.data, 1, hdr.len, f);
    free(hdr.data);
    if (fclose(f) != 0)
    {
        printf("Alpha maps: can't write %s\n", path);
        return false;
    }
    return true;
}

static void OutFree(void)
{
    int i;

    for (i = 0; i < num_olumps; i++)
    {
        free(olumps[i].data);
    }
    free(olumps);
    olumps = NULL;
    num_olumps = max_olumps = 0;
}

// --- pictures and flats ----------------------------------------------------

// An alpha picture: byte width, byte height, signed byte offsets, then a
// 16-bit offset per column; posts are topdelta, length, pixels (no
// padding), ended by 255.  Release pictures have 16-bit sizes, 32-bit
// column offsets and a padding byte either side of each post's pixels.
static byte *ConvertPicture(const byte *src, int size, int *outsize)
{
    const int w = src[0], h = src[1];
    buf_t b = {0};
    int x;

    if (size < 4 + 2 * w || w == 0)
    {
        return NULL;
    }
    B_Short(&b, w);
    B_Short(&b, h);
    B_Short(&b, (signed char) src[2]);
    B_Short(&b, (signed char) src[3]);
    B_Put(&b, NULL, 4 * w);
    for (x = 0; x < w; x++)
    {
        int ofs = src[4 + 2 * x] | (src[5 + 2 * x] << 8);
        const int here = b.len;

        b.data[8 + 4 * x] = here & 0xff;
        b.data[9 + 4 * x] = (here >> 8) & 0xff;
        b.data[10 + 4 * x] = (here >> 16) & 0xff;
        b.data[11 + 4 * x] = (here >> 24) & 0xff;

        while (ofs >= 0 && ofs < size && src[ofs] != 255)
        {
            const int top = src[ofs];
            int len = ofs + 1 < size ? src[ofs + 1] : 0, i;

            if (ofs + 2 + len > size)
            {
                len = size - ofs - 2;
            }
            if (len < 0)
            {
                break;
            }
            B_Byte(&b, top);
            B_Byte(&b, len);
            B_Byte(&b, len > 0 ? remap[src[ofs + 2]] : 0);
            for (i = 0; i < len; i++)
            {
                B_Byte(&b, remap[src[ofs + 2 + i]]);
            }
            B_Byte(&b, len > 0 ? remap[src[ofs + 1 + len]] : 0);
            ofs += 2 + len;
        }
        B_Byte(&b, 255);
    }
    *outsize = b.len;
    return b.data;
}

static void ConvertPatches(void)
{
    const int start = AlphaLump("P_START"), end = AlphaLump("P_END");
    int i;

    if (start < 0 || end < start)
    {
        return;
    }
    OutLump("P_START", NULL, 0);
    for (i = start + 1; i < end; i++)
    {
        int size;
        byte *pic = ConvertPicture(alumps[i].data, alumps[i].size, &size);

        if (pic != NULL)
        {
            // a name of its own, so the IWAD's textures keep their patches
            char name[9];

            M_snprintf(name, sizeof(name), "AP%05d", i - start - 1);
            OutLump(name, pic, size);
        }
    }
    OutLump("P_END", NULL, 0);
}

static void ConvertFlats(void)
{
    const int start = AlphaLump("F_START"), end = AlphaLump("F_END");
    int i, j;

    if (start < 0 || end < start)
    {
        return;
    }
    OutLump("F_START", NULL, 0);
    for (i = start + 1; i < end; i++)
    {
        byte *flat;

        if (alumps[i].size < 4096)
        {
            continue;
        }
        flat = malloc(4096);
        for (j = 0; j < 4096; j++)
        {
            flat[j] = remap[alumps[i].data[j]];
        }
        OutLump(alumps[i].name, flat, 4096);
    }
    OutLump("F_END", NULL, 0);
}

// --- textures --------------------------------------------------------------

static char (*texnames)[9];
static int num_texnames;

static void ConvertTextures(void)
{
    const int lump = AlphaLump("TEXTURES"), pn = AlphaLump("PNAMES");
    const byte *t;
    buf_t dir = {0}, body = {0}, out = {0}, pnames = {0};
    int count, i, base;

    if (lump < 0 || pn < 0)
    {
        I_Error("Alpha maps: the WAD has no TEXTURES or PNAMES lump.");
    }
    t = alumps[lump].data;
    count = RdLong(t);
    texnames = calloc(count + 1, sizeof(*texnames));
    num_texnames = count;

    // Texture 0 is never drawn by the engine ("no texture"): a stand-in
    // comes first, so the alpha's first texture keeps working.
    base = 4 + 4 * (count + 1);
    B_Long(&dir, count + 1);
    B_Long(&dir, base + body.len);
    B_Name(&body, "AADANIEL");
    B_Long(&body, 0);
    B_Short(&body, 64);
    B_Short(&body, 64);
    B_Long(&body, 0);
    B_Short(&body, 1);
    B_Short(&body, 0);
    B_Short(&body, 0);
    B_Short(&body, 0);
    B_Short(&body, 1);
    B_Short(&body, 0);

    for (i = 0; i < count; i++)
    {
        const byte *e = t + RdLong(t + 4 + 4 * i);
        char name[9];
        int patches, k;

        // 0.5 names its textures; 0.4's and 0.3's records start at the
        // masked flag.
        if (alpha_version == 5)
        {
            memcpy(name, e, 8);
            name[8] = '\0';
            e += 8;
        }
        else
        {
            M_snprintf(name, sizeof(name), "A%dT%04d", alpha_version, i);
        }
        M_StringCopy(texnames[i], name, 9);

        patches = RdShort(e + 12);
        B_Long(&dir, base + body.len);
        B_Name(&body, name);
        B_Long(&body, RdLong(e));            // masked
        B_Short(&body, RdShort(e + 4));      // width
        B_Short(&body, RdShort(e + 6));      // height
        B_Long(&body, 0);                    // column directory
        B_Short(&body, patches);
        for (k = 0; k < patches; k++)
        {
            const byte *p = e + 14 + 10 * k;

            B_Short(&body, RdShort(p));      // origin x
            B_Short(&body, RdShort(p + 2));  // origin y
            B_Short(&body, RdShort(p + 4));  // patch
            B_Short(&body, 1);               // stepdir
            B_Short(&body, 0);               // colormap
        }
    }
    B_Put(&out, dir.data, dir.len);
    B_Put(&out, body.data, body.len);
    free(dir.data);
    free(body.data);
    OutBuf("TEXTURE1", &out);

    // the patches go by the names ConvertPatches gives them
    {
        const int pstart = AlphaLump("P_START"), pend = AlphaLump("P_END");
        const int np = RdLong(alumps[pn].data);
        int k, j;

        B_Long(&pnames, np);
        for (k = 0; k < np && 4 + 8 * k + 8 <= alumps[pn].size; k++)
        {
            char want[9], name[9];

            memcpy(want, alumps[pn].data + 4 + 8 * k, 8);
            want[8] = '\0';
            M_StringCopy(name, "-", sizeof(name));
            for (j = pstart + 1; pstart >= 0 && j < pend; j++)
            {
                if (!strncasecmp(alumps[j].name, want, 8))
                {
                    M_snprintf(name, sizeof(name), "AP%05d", j - pstart - 1);
                    break;
                }
            }
            B_Name(&pnames, name);
        }
    }
    OutBuf("PNAMES", &pnames);
}

static const char *TexName(int index)
{
    return index >= 0 && index < num_texnames ? texnames[index] : "-";
}

// 0.5's switch pairs (p_spec.c), for the engine's SWITCHES lump.
static void ConvertSwitches(void)
{
    static const char *pairs[][2] = {
        {"COMWALL1", "COMWALL2"}, {"TH_STSW1", "TH_STSW2"},
        {"BRN96SW1", "BRN96SW2"}, {"JR_B1SW1", "JR_B1SW2"},
        {"EXITBUTT", "EXITBUT2"}, {"JR_SW2", "JR_SW2A"},
        {"TH_192GS", "TH_192GT"},
    };
    buf_t b = {0};
    int i;

    if (alpha_version != 5)
    {
        return;
    }
    for (i = 0; i < (int) arrlen(pairs); i++)
    {
        char n[9];

        memset(n, 0, sizeof(n));
        strncpy(n, pairs[i][0], 8);
        B_Put(&b, n, 9);
        memset(n, 0, sizeof(n));
        strncpy(n, pairs[i][1], 8);
        B_Put(&b, n, 9);
        B_Short(&b, 1);
    }
    B_Put(&b, NULL, 18);
    B_Short(&b, 0);
    OutBuf("SWITCHES", &b);
}

// --- maps ------------------------------------------------------------------

typedef struct
{
    int flags, sector, offset, mid, top, bottom;
} aside_t;

typedef struct
{
    int v1, v2, flags, special, tag;
    boolean twosided;
    aside_t side[2];
} aline_t;

typedef struct
{
    int floor, ceil, floorpic, ceilpic, light, special, tag;
} asector_t;

typedef struct
{
    int x, y, angle, type;
} athing_t;

typedef struct
{
    char name[9];
    int numverts, numlines, numsectors, numthings, numflats;
    int (*verts)[2];
    aline_t *lines;
    asector_t *sectors;
    athing_t *things;
    char (*flats)[9];
} amap_t;

static boolean LoadAlphaMap(int marker, amap_t *m)
{
    const alump_t *fl = &alumps[marker + 1], *pt = &alumps[marker + 2],
                  *ln = &alumps[marker + 3], *sc = &alumps[marker + 4],
                  *th = &alumps[marker + 5];
    const boolean v03 = alpha_version == 3;
    const int linesize = v03 ? 32 : 36, linehdr = v03 ? 8 : 12;
    int i, s;

    memset(m, 0, sizeof(*m));
    M_StringCopy(m->name, alumps[marker].name, 9);

    m->numflats = RdLong(fl->data);
    m->flats = calloc(m->numflats + 1, sizeof(*m->flats));
    for (i = 0; i < m->numflats && 4 + 8 * i + 8 <= fl->size; i++)
    {
        memcpy(m->flats[i], fl->data + 4 + 8 * i, 8);
    }

    m->numverts = RdLong(pt->data);
    if (4 + 4 * m->numverts > pt->size)
    {
        return false;
    }
    m->verts = calloc(m->numverts + 1, sizeof(*m->verts));
    for (i = 0; i < m->numverts; i++)
    {
        m->verts[i][0] = RdShort(pt->data + 4 + 4 * i);
        m->verts[i][1] = RdShort(pt->data + 6 + 4 * i);
    }

    m->numlines = RdLong(ln->data);
    if (4 + linesize * m->numlines > ln->size)
    {
        return false;
    }
    m->lines = calloc(m->numlines + 1, sizeof(*m->lines));
    for (i = 0; i < m->numlines; i++)
    {
        const byte *p = ln->data + 4 + linesize * i;
        aline_t *l = &m->lines[i];

        l->v1 = RdShort(p);
        l->v2 = RdShort(p + 2);
        l->flags = RdShort(p + 4) & 0xffff;
        l->special = v03 ? 0 : RdShort(p + 8);
        l->tag = v03 ? 0 : RdShort(p + 10);
        l->twosided = (l->flags & 4) != 0;
        for (s = 0; s < 2; s++)
        {
            const byte *q = p + linehdr + 12 * s;

            l->side[s].flags = RdShort(q);
            l->side[s].sector = RdShort(q + 2);
            l->side[s].offset = RdShort(q + 4);
            l->side[s].mid = RdShort(q + 6);
            l->side[s].top = RdShort(q + 8);
            l->side[s].bottom = RdShort(q + 10);
        }
    }

    m->numsectors = RdLong(sc->data);
    m->sectors = calloc(m->numsectors + 1, sizeof(*m->sectors));
    for (i = 0; i < m->numsectors; i++)
    {
        const int o = RdLong(sc->data + 4 + 4 * i);
        const byte *p = sc->data + o;
        asector_t *se = &m->sectors[i];

        if (o < 0 || o + 14 > sc->size)
        {
            return false;
        }
        se->floor = RdShort(p);
        se->ceil = RdShort(p + 2);
        se->floorpic = RdShort(p + 4);
        se->ceilpic = RdShort(p + 6);
        se->light = RdShort(p + 8);
        se->special = RdShort(p + 10);
        se->tag = v03 ? 0 : RdShort(p + 12);
    }

    m->numthings = RdLong(th->data);
    if (4 + 12 * m->numthings > th->size)
    {
        return false;
    }
    m->things = calloc(m->numthings + 1, sizeof(*m->things));
    for (i = 0; i < m->numthings; i++)
    {
        const byte *p = th->data + 4 + 12 * i;

        m->things[i].x = RdShort(p);
        m->things[i].y = RdShort(p + 2);
        m->things[i].angle = RdShort(p + 4);
        m->things[i].type = RdShort(p + 6);
    }

    // Lines pointing at points or sectors that aren't there are dropped.
    for (i = 0; i < m->numlines; i++)
    {
        aline_t *l = &m->lines[i];

        if (l->v1 < 0 || l->v1 >= m->numverts || l->v2 < 0 || l->v2 >= m->numverts
         || l->side[0].sector < 0 || l->side[0].sector >= m->numsectors
         || (l->twosided && (l->side[1].sector < 0
                          || l->side[1].sector >= m->numsectors)))
        {
            l->v1 = -1;
        }
    }
    return true;
}

static void FreeAlphaMap(amap_t *m)
{
    free(m->verts);
    free(m->lines);
    free(m->sectors);
    free(m->things);
    free(m->flats);
}

// The places where the alpha maps can't be finished (the table the alpha
// engines use: src/alpha05/d_mapfix.c, recomp/rt/mapfix04.c).
typedef struct
{
    const char *map;
    int sector;         // 1: sector, 0: line, 2: sector (relative change)
    int index;
    const char *field;
    int value;
} mapfix_t;

static const mapfix_t fixes05[] = {
    {"E1M2", 0, 267, "special", 102},
    {"E1M2", 1, 183, "floor", 88},
    {"E1M6", 1, 139, "tag", 900},
    {"E1M6", 0, 693, "special", 18},
    {"E1M6", 0, 693, "tag", 900},
    {"E1M6", 0, 703, "special", 19},
    {"E1M6", 0, 703, "tag", 773},
    {"E1M2", 1, 10, "special", 4},
    {"E1M7", 1, 50, "floor", 72},
    {"E1M9", 1, 218, "special", 4},
    {"E1M10", 1, 11, "floor", 72},
    {"E1M10", 1, 15, "floor", 72},
    {"E1M13", 0, 838, "flags", 5},
};

static const mapfix_t fixes04[] = {
    {"E1M2", 1, 39, "floor", 24},
    {"E1M2", 1, 40, "floor", 48},
    {"E1M7", 1, 16, "special", 4},
    {"E1M7", 1, 58, "special", 4},
    {"E1M7", 1, 44, "special", 4},
    {"E1M9", 1, 33, "floor", -24},
    {"E1M9", 1, 55, "floor", -24},
    {"E1M9", 1, 26, "special", 4},
    {"E1M11", 1, 23, "special", 4},
    {"E1M11", 1, 89, "floor", -24},
};

static void FixField(amap_t *m, const mapfix_t *f)
{
    if (f->sector)
    {
        asector_t *s;
        int *v;

        if (f->index < 0 || f->index >= m->numsectors)
        {
            return;
        }
        s = &m->sectors[f->index];
        v = !strcmp(f->field, "floor") ? &s->floor
          : !strcmp(f->field, "ceil") ? &s->ceil
          : !strcmp(f->field, "special") ? &s->special : &s->tag;
        *v = f->sector == 2 ? *v + f->value : f->value;
    }
    else
    {
        aline_t *l;

        if (f->index < 0 || f->index >= m->numlines)
        {
            return;
        }
        l = &m->lines[f->index];
        if (!strcmp(f->field, "special"))
        {
            l->special = f->value;
        }
        else if (!strcmp(f->field, "tag"))
        {
            l->tag = f->value;
        }
        else
        {
            l->flags = f->value;
            l->twosided = (l->flags & 4) != 0;
        }
    }
}

static void ApplyFixes(amap_t *m)
{
    int i;

    if (alpha_version == 5)
    {
        for (i = 0; i < (int) arrlen(fixes05); i++)
        {
            if (!strcasecmp(fixes05[i].map, m->name))
            {
                FixField(m, &fixes05[i]);
            }
        }
    }
    else if (alpha_version == 4)
    {
        static const int e1m5[] = {205, 210, 211, 212, 213, 214, 215, 216,
                                   217, 218, 219, 220, 221, 222};

        for (i = 0; i < (int) arrlen(fixes04); i++)
        {
            if (!strcasecmp(fixes04[i].map, m->name))
            {
                FixField(m, &fixes04[i]);
            }
        }
        // E1M5: the room and stairs below the ledge at sector 209 are 96
        // below it with no way back: raised 72, floors and ceilings.
        if (!strcasecmp(m->name, "E1M5"))
        {
            for (i = 0; i < (int) arrlen(e1m5); i++)
            {
                if (e1m5[i] < m->numsectors)
                {
                    m->sectors[e1m5[i]].floor += 72;
                    m->sectors[e1m5[i]].ceil += 72;
                }
            }
        }
    }
}

static void FlipLine(aline_t *l)
{
    aside_t s = l->side[0];
    int v = l->v1;

    l->side[0] = l->side[1];
    l->side[1] = s;
    l->v1 = l->v2;
    l->v2 = v;
}

// The alphas open a door from either side; release Doom only from the
// side facing away from the door.  A closed sector that a manual door
// line opens is a door: its other open faces get the same special,
// turned to face out.
static void BothSidedDoors(amap_t *m)
{
    int d, i;

    for (d = 0; d < m->numsectors; d++)
    {
        int kind = 0;

        if (m->sectors[d].ceil > m->sectors[d].floor)
        {
            continue;
        }
        for (i = 0; i < m->numlines; i++)
        {
            const aline_t *l = &m->lines[i];

            if (l->v1 >= 0 && l->twosided && l->side[1].sector == d
             && (l->special == 1 || (l->special >= 26 && l->special <= 28)))
            {
                kind = l->special;
                break;
            }
        }
        if (!kind)
        {
            continue;
        }
        for (i = 0; i < m->numlines; i++)
        {
            aline_t *l = &m->lines[i];

            if (l->v1 < 0 || l->special || !l->twosided || (l->flags & 1)
             || (l->side[0].sector != d && l->side[1].sector != d)
             || l->side[0].sector == l->side[1].sector)
            {
                continue;
            }
            if (l->side[0].sector == d)
            {
                FlipLine(l);
            }
            l->special = kind;
        }
    }
}

// Line specials: 0.5 numbers them as release Doom does (its exit, 1000,
// is release's 52); 0.4's 101 starts a lift.
static int LineSpecial(int special)
{
    if (special <= 0)
    {
        return 0;
    }
    if (special == 1000)
    {
        return 52;
    }
    if (alpha_version == 4 && special == 101)
    {
        return 62;
    }
    return special;
}

// Specials that act on tagged sectors: in the alphas, tag 0 meant every
// untagged sector; release Doom would do the same, so those are dropped.
static boolean NeedsTag(int special)
{
    switch (special)
    {
        case 0: case 1: case 11: case 26: case 27: case 28: case 31: case 32:
        case 33: case 34: case 48: case 51: case 52: case 117: case 118:
        case 124:
            return false;
        default:
            return true;
    }
}

static int ThingType(int type)
{
    switch (type)
    {
        case 7: return 13;              // the third key: red
        case 10: return 48;             // tall technical column
        case 2009: return 2007;         // 0.3's ammo
        case 2016: return 2014;         // the alphas' bonuses
        case 2017: case 2021: return 2015;
        case 2020: return 2014;
        case 2027: case 2029: case 2030: case 2032: case 2036: case 2037:
        case 2038:
            return 2028;                // lamps and columns
        default: return type;
    }
}

// --- the node builder ------------------------------------------------------

typedef struct
{
    int v1, v2;         // vertex numbers
    int line, side;
    int lx1, ly1, lx2, ly2;     // the whole line, in the seg's direction
    int sector;
} bseg_t;

static double (*bverts)[2];
static int num_bverts, max_bverts, num_origverts;

static int NewVertex(double x, double y)
{
    if (num_bverts == max_bverts)
    {
        max_bverts = max_bverts * 2 + 1024;
        bverts = I_Realloc(bverts, max_bverts * sizeof(*bverts));
    }
    bverts[num_bverts][0] = x;
    bverts[num_bverts][1] = y;
    return num_bverts++;
}

static buf_t out_subs, out_segs, out_nodes;
static int num_out_subs, num_out_segs, num_out_nodes;

#define EPSILON 0.0001

// Which side of the seg's line a point is on: < 0 in front (the right of
// its direction, as the engine has it), > 0 behind.
static double Side(const bseg_t *p, double x, double y)
{
    const double dx = p->lx2 - p->lx1, dy = p->ly2 - p->ly1;
    const double len = sqrt(dx * dx + dy * dy);

    return (dx * (y - p->ly1) - dy * (x - p->lx1)) / (len > 0 ? len : 1);
}

// 0: in front, 1: behind, 2: split; on the line goes by direction.
static int Classify(const bseg_t *p, const bseg_t *s, double *a, double *b)
{
    *a = Side(p, bverts[s->v1][0], bverts[s->v1][1]);
    *b = Side(p, bverts[s->v2][0], bverts[s->v2][1]);

    if (fabs(*a) < EPSILON && fabs(*b) < EPSILON)
    {
        const double pdx = p->lx2 - p->lx1, pdy = p->ly2 - p->ly1;
        const double sdx = bverts[s->v2][0] - bverts[s->v1][0],
                     sdy = bverts[s->v2][1] - bverts[s->v1][1];

        return pdx * sdx + pdy * sdy > 0 ? 0 : 1;
    }
    if (*a < EPSILON && *b < EPSILON)
    {
        return 0;
    }
    if (*a > -EPSILON && *b > -EPSILON)
    {
        return 1;
    }
    return 2;
}

static void BBox(const bseg_t *segs, int n, double box[4])
{
    int i;

    box[0] = box[2] = 1e9;      // min x, min y
    box[1] = box[3] = -1e9;     // max x, max y
    for (i = 0; i < n; i++)
    {
        const int v[2] = { segs[i].v1, segs[i].v2 };
        int k;

        for (k = 0; k < 2; k++)
        {
            box[0] = MIN(box[0], bverts[v[k]][0]);
            box[1] = MAX(box[1], bverts[v[k]][0]);
            box[2] = MIN(box[2], bverts[v[k]][1]);
            box[3] = MAX(box[3], bverts[v[k]][1]);
        }
    }
}

static void PutBox(buf_t *b, const double box[4])
{
    B_Short(b, (int) ceil(box[3]));     // top
    B_Short(b, (int) floor(box[2]));    // bottom
    B_Short(b, (int) floor(box[0]));    // left
    B_Short(b, (int) ceil(box[1]));     // right
}

static int MakeSubsector(const bseg_t *segs, int n)
{
    int i;

    B_Long(&out_subs, n);
    for (i = 0; i < n; i++)
    {
        B_Long(&out_segs, segs[i].v1);
        B_Long(&out_segs, segs[i].v2);
        B_Short(&out_segs, segs[i].line);
        B_Byte(&out_segs, segs[i].side);
    }
    num_out_segs += n;
    return num_out_subs++;
}

static int PickPartition(const bseg_t *segs, int n)
{
    int best = -1, bestcost = 1 << 30, i, j;
    const int step = n > 400 ? n / 200 : 1;

    for (i = 0; i < n; i += step)
    {
        int front = 0, back = 0, splits = 0, cost;

        // a line that is already a partition here gives nothing
        for (j = 0; j < n; j++)
        {
            double a, b;
            const int c = Classify(&segs[i], &segs[j], &a, &b);

            if (c == 0) front++;
            else if (c == 1) back++;
            else { splits++; }
            if (splits * 16 > bestcost)
            {
                break;
            }
        }
        if (j < n || front + splits == 0 || back + splits == 0)
        {
            continue;
        }
        cost = abs(front - back) + splits * 16;
        // straight lines make for tidier subsectors
        if (segs[i].lx1 != segs[i].lx2 && segs[i].ly1 != segs[i].ly2)
        {
            cost += 4;
        }
        if (cost < bestcost)
        {
            bestcost = cost;
            best = i;
        }
    }
    if (best < 0 && step > 1)
    {
        // the sampled lines all failed: try them all
        for (i = 0; i < n; i++)
        {
            int front = 0, back = 0;

            for (j = 0; j < n; j++)
            {
                double a, b;
                const int c = Classify(&segs[i], &segs[j], &a, &b);

                front += c != 1;
                back += c != 0;
            }
            if (front && back)
            {
                return i;
            }
        }
    }
    return best;
}

static boolean Convex(const bseg_t *segs, int n)
{
    int i, j;

    for (i = 0; i < n; i++)
    {
        if (segs[i].sector != segs[0].sector)
        {
            return false;
        }
        for (j = 0; j < n; j++)
        {
            double a, b;

            if (i != j && Classify(&segs[i], &segs[j], &a, &b) != 0)
            {
                return false;
            }
        }
    }
    return true;
}

static unsigned int BuildNode(bseg_t *segs, int n, double box[4])
{
    bseg_t *front, *back;
    int nf = 0, nb = 0, i, p, node;
    double fbox[4], bbox[4];
    unsigned int fchild, bchild;
    bseg_t part;

    BBox(segs, n, box);
    if (n == 0 || Convex(segs, n) || (p = PickPartition(segs, n)) < 0)
    {
        return 0x80000000u | (unsigned int) MakeSubsector(segs, n);
    }
    part = segs[p];

    front = malloc(sizeof(*front) * n * 2);
    back = malloc(sizeof(*back) * n * 2);
    for (i = 0; i < n; i++)
    {
        double a, b;
        const int c = Classify(&part, &segs[i], &a, &b);

        if (c == 0)
        {
            front[nf++] = segs[i];
        }
        else if (c == 1)
        {
            back[nb++] = segs[i];
        }
        else
        {
            const double t = a / (a - b);
            const double x = bverts[segs[i].v1][0]
                           + t * (bverts[segs[i].v2][0] - bverts[segs[i].v1][0]);
            const double y = bverts[segs[i].v1][1]
                           + t * (bverts[segs[i].v2][1] - bverts[segs[i].v1][1]);
            const int v = NewVertex(x, y);
            bseg_t s1 = segs[i], s2 = segs[i];

            s1.v2 = v;
            s2.v1 = v;
            if (a < 0)
            {
                front[nf++] = s1;
                back[nb++] = s2;
            }
            else
            {
                back[nb++] = s1;
                front[nf++] = s2;
            }
        }
    }

    fchild = BuildNode(front, nf, fbox);
    bchild = BuildNode(back, nb, bbox);
    free(front);
    free(back);

    node = num_out_nodes++;
    B_Short(&out_nodes, part.lx1);
    B_Short(&out_nodes, part.ly1);
    B_Short(&out_nodes, part.lx2 - part.lx1);
    B_Short(&out_nodes, part.ly2 - part.ly1);
    PutBox(&out_nodes, fbox);
    PutBox(&out_nodes, bbox);
    B_Long(&out_nodes, (int) fchild);
    B_Long(&out_nodes, (int) bchild);
    return (unsigned int) node;
}

// The NODES lump in ZDoom's uncompressed extended format: new vertices,
// subsectors, segs and nodes in one lump.
static void BuildNodes(const amap_t *m, const int *linemap, int numlines,
                       buf_t *nodes)
{
    bseg_t *segs = malloc(sizeof(*segs) * (numlines * 2 + 1));
    int n = 0, i;
    double box[4];

    num_bverts = 0;
    for (i = 0; i < m->numverts; i++)
    {
        NewVertex(m->verts[i][0], m->verts[i][1]);
    }
    num_origverts = num_bverts;

    for (i = 0; i < m->numlines; i++)
    {
        const aline_t *l = &m->lines[i];
        int s;

        if (linemap[i] < 0)
        {
            continue;
        }
        for (s = 0; s < (l->twosided ? 2 : 1); s++)
        {
            bseg_t *g = &segs[n++];

            g->line = linemap[i];
            g->side = s;
            g->v1 = s ? l->v2 : l->v1;
            g->v2 = s ? l->v1 : l->v2;
            g->lx1 = m->verts[g->v1][0];
            g->ly1 = m->verts[g->v1][1];
            g->lx2 = m->verts[g->v2][0];
            g->ly2 = m->verts[g->v2][1];
            g->sector = l->side[s].sector;
        }
    }

    out_subs.len = out_segs.len = out_nodes.len = 0;
    num_out_subs = num_out_segs = num_out_nodes = 0;
    BuildNode(segs, n, box);
    free(segs);

    B_Put(nodes, "XNOD", 4);
    B_Long(nodes, num_origverts);
    B_Long(nodes, num_bverts - num_origverts);
    for (i = num_origverts; i < num_bverts; i++)
    {
        B_Long(nodes, (int) lround(bverts[i][0] * 65536.0));
        B_Long(nodes, (int) lround(bverts[i][1] * 65536.0));
    }
    B_Long(nodes, num_out_subs);
    B_Put(nodes, out_subs.data, out_subs.len);
    B_Long(nodes, num_out_segs);
    B_Put(nodes, out_segs.data, out_segs.len);
    B_Long(nodes, num_out_nodes);
    B_Put(nodes, out_nodes.data, out_nodes.len);
}

static boolean FlatExists(const char *name)
{
    const int start = AlphaLump("F_START"), end = AlphaLump("F_END");
    int i;

    for (i = start + 1; start >= 0 && i < end; i++)
    {
        if (!strncasecmp(alumps[i].name, name, 8))
        {
            return true;
        }
    }
    return false;
}

// A flat the map names but the WAD doesn't have: 0.5 takes the same name
// with another number (NUKAGE6 is NUKAGE1), else the first flat.
static const char *FlatName(const char *name)
{
    const int start = AlphaLump("F_START"), end = AlphaLump("F_END");
    static char guess[9];
    char base[9];
    int i, len;

    if (FlatExists(name))
    {
        return name;
    }
    M_StringCopy(base, name, sizeof(base));
    len = strlen(base);
    while (len > 0 && base[len - 1] >= '0' && base[len - 1] <= '9')
    {
        base[--len] = '\0';
    }
    for (i = 1; i <= 9 && len > 0 && len < 8; i++)
    {
        M_snprintf(guess, sizeof(guess), "%s%d", base, i);
        if (FlatExists(guess))
        {
            return guess;
        }
    }
    return start >= 0 && start + 1 < end ? alumps[start + 1].name : "FLAT1";
}

static boolean ConvertMap(int marker, const char *slot)
{
    amap_t m;
    buf_t things = {0}, lines = {0}, sides = {0}, verts = {0}, sectors = {0},
          nodes = {0};
    int *linemap, numlines = 0, numsides = 0, i, nexttag = 30000;

    if (!LoadAlphaMap(marker, &m))
    {
        printf("Alpha maps: %s is damaged, left out\n", alumps[marker].name);
        FreeAlphaMap(&m);
        return false;
    }
    ApplyFixes(&m);
    BothSidedDoors(&m);

    for (i = 0; i < m.numthings; i++)
    {
        B_Short(&things, m.things[i].x);
        B_Short(&things, m.things[i].y);
        B_Short(&things, m.things[i].angle);
        B_Short(&things, ThingType(m.things[i].type));
        B_Short(&things, 7);            // every skill
    }

    linemap = malloc(sizeof(int) * (m.numlines + 1));
    for (i = 0; i < m.numlines; i++)
    {
        aline_t *l = &m.lines[i];
        int s, special = LineSpecial(l->special), tag = l->tag;

        if (l->v1 < 0 || l->v1 == l->v2)
        {
            linemap[i] = -1;
            continue;
        }
        if (tag == 0 && NeedsTag(special))
        {
            special = 0;
        }
        linemap[i] = numlines++;
        B_Short(&lines, l->v1);
        B_Short(&lines, l->v2);
        B_Short(&lines, l->flags & (1 | 4 | 8 | 16));
        B_Short(&lines, special);
        B_Short(&lines, tag);
        for (s = 0; s < 2; s++)
        {
            const aside_t *sd = &l->side[s];

            if (s == 1 && !l->twosided)
            {
                B_Short(&lines, -1);
                continue;
            }
            B_Short(&lines, numsides++);
            B_Short(&sides, sd->offset);
            B_Short(&sides, 0);
            B_Name(&sides, TexName(sd->top));
            B_Name(&sides, TexName(sd->bottom));
            // the middle of a two-sided line is see-through in release
            // Doom only where the texture has holes; alphas draw none
            B_Name(&sides, TexName(sd->mid));
            B_Short(&sides, sd->sector);
        }
    }

    for (i = 0; i < m.numverts; i++)
    {
        B_Short(&verts, m.verts[i][0]);
        B_Short(&verts, m.verts[i][1]);
    }

    for (i = 0; i < m.numsectors; i++)
    {
        asector_t *s = &m.sectors[i];
        int special = s->special & 63, tag = s->tag;
        const char *fp = s->floorpic >= 0 && s->floorpic < m.numflats
                       ? m.flats[s->floorpic] : "FLAT1";
        const char *cp = s->ceilpic >= 0 && s->ceilpic < m.numflats
                       ? m.flats[s->ceilpic] : "FLAT1";

        switch (special)
        {
            case 1: case 2: case 3: case 7:
                break;
            case 4:
                // a lift that runs by itself: the engine starts it by tag
                special = 4;
                if (tag == 0)
                {
                    tag = nexttag++;
                }
                break;
            default:
                special = 0;
                break;
        }
        B_Short(&sectors, s->floor);
        B_Short(&sectors, s->ceil);
        B_Name(&sectors, FlatName(fp));
        B_Name(&sectors, FlatName(cp));
        B_Short(&sectors, CLAMP(0, 255, s->light));
        B_Short(&sectors, special);
        B_Short(&sectors, tag);
    }

    BuildNodes(&m, linemap, numlines, &nodes);
    free(linemap);

    OutLump(slot, NULL, 0);
    OutBuf("THINGS", &things);
    OutBuf("LINEDEFS", &lines);
    OutBuf("SIDEDEFS", &sides);
    OutBuf("VERTEXES", &verts);
    OutLump("SEGS", NULL, 0);
    OutLump("SSECTORS", NULL, 0);
    OutBuf("NODES", &nodes);
    OutBuf("SECTORS", &sectors);
    // everything can see everything
    {
        const int size = (m.numsectors * m.numsectors + 7) / 8;

        OutLump("REJECT", calloc(1, size + 1), size);
    }
    OutLump("BLOCKMAP", NULL, 0);

    FreeAlphaMap(&m);
    return true;
}

// --- putting it together ---------------------------------------------------

#define CONVERTER_VERSION 1

char *ALPHA_Convert(const char *alphawad)
{
    char *path;
    int i;
    buf_t info = {0};

    if (!ReadAlphaWad(alphawad))
    {
        return NULL;
    }

    // as the alpha launcher tells them apart (alphadata.c)
    alpha_version = AlphaLump("SCRINFO1") >= 0 ? 3
                  : AlphaLump("DEMO1") >= 0 ? 5 : 4;
    printf("Alpha maps: converting Doom 0.%d's maps from %s\n",
           alpha_version, alphawad);

    MakeRemap();
    ConvertTextures();
    ConvertSwitches();
    ConvertPatches();
    ConvertFlats();

    num_alphamaps = 0;
    for (i = 0; i + 5 < num_alumps && num_alphamaps < MAXALPHAMAPS; i++)
    {
        char slot[9];
        const int k = num_alphamaps;

        if (strncasecmp(alumps[i + 1].name, "FLATNAME", 8))
        {
            continue;
        }
        alphamap_list[k].episode = 1 + k / 9;
        alphamap_list[k].map = 1 + k % 9;
        M_snprintf(slot, sizeof(slot), "E%dM%d", alphamap_list[k].episode,
                   alphamap_list[k].map);
        if (ConvertMap(i, slot))
        {
            M_StringCopy(alphamap_list[k].name, alumps[i].name, 9);
            num_alphamaps++;
        }
    }

    // A marker the engine checks, with what is where.
    {
        char line[64];

        M_snprintf(line, sizeof(line), "Daniel DOOM alpha maps %d 0.%d\n",
                   CONVERTER_VERSION, alpha_version);
        B_Put(&info, line, strlen(line));
        for (i = 0; i < num_alphamaps; i++)
        {
            M_snprintf(line, sizeof(line), "E%dM%d %s\n",
                       alphamap_list[i].episode, alphamap_list[i].map,
                       alphamap_list[i].name);
            B_Put(&info, line, strlen(line));
        }
        OutBuf("DDALPHA", &info);
    }

    path = M_StringJoin(configdir, "alpha0", alpha_version == 3 ? "3"
                        : alpha_version == 4 ? "4" : "5", "-maps.wad", NULL);
    if (!OutWrite(path))
    {
        free(path);
        path = NULL;
    }
    printf("Alpha maps: %d maps written to %s\n", num_alphamaps,
           path ? path : "(nowhere)");

    OutFree();
    free(alumps);
    free(awad);
    free(texnames);
    free(bverts);
    bverts = NULL;
    num_bverts = max_bverts = 0;
    alumps = NULL;
    awad = NULL;
    texnames = NULL;

    alphamaps = path != NULL;
    return path;
}

int ALPHA_Version(void)
{
    return alphamaps ? alpha_version : 0;
}

static int SlotIndex(int episode, int map)
{
    int i;

    for (i = 0; i < num_alphamaps; i++)
    {
        if (alphamap_list[i].episode == episode && alphamap_list[i].map == map)
        {
            return i;
        }
    }
    return -1;
}

boolean ALPHA_NextMap(int episode, int map, int *nextepisode, int *nextmap)
{
    const int i = SlotIndex(episode, map);

    if (i < 0 || i + 1 >= num_alphamaps)
    {
        return false;
    }
    *nextepisode = alphamap_list[i + 1].episode;
    *nextmap = alphamap_list[i + 1].map;
    return true;
}

const char *ALPHA_MapName(int episode, int map)
{
    const int i = SlotIndex(episode, map);

    return alphamaps && i >= 0 ? alphamap_list[i].name : NULL;
}
