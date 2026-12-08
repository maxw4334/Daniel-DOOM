//
// Daniel DOOM: a UZDoom/GZDoom companion for the converted PlayStation
// Doom WAD.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// "-makeuzdoom <file>" writes a small WAD that, loaded after
// psxdoom-converted.wad in a GZDoom-family engine, gives the PlayStation
// levels what only Daniel DOOM reads from the converted WAD:
//
//  - each map as UDMF (namespace "zdoomtranslated", so Doom's own line
//    and sector specials keep working, Brutal Doom and other mods
//    included), with the PlayStation light colour of every sector,
//    50% walls, blended things (the Nightmare Spectres) and the
//    PlayStation's scrolling walls and glowing or strobing lights;
//  - a MAPINFO with the 59 PlayStation names, skies, music, secret
//    exits and level order.
//
// The engine builds the nodes itself.  The textures, flats and sprites
// still come from the converted WAD, loaded before this one.
//

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "i_system.h"
#include "m_misc.h"
#include "m_random.h"
#include "w_wad.h"
#include "z_zone.h"

#include "psx_conv.h"
#include "psx_gz.h"

typedef struct
{
    char *data;
    int size, cap;
} text_t;

static void T_Add(text_t *t, const char *fmt, ...) PRINTF_ATTR(2, 3);

static void T_Add(text_t *t, const char *fmt, ...)
{
    va_list args;
    int n;

    for (;;)
    {
        va_start(args, fmt);
        n = M_vsnprintf(t->data + t->size, t->cap - t->size, fmt, args);
        va_end(args);
        if (n >= 0 && t->size + n + 1 < t->cap)
        {
            t->size += n;
            return;
        }
        t->cap = t->cap * 2 + 65536;
        t->data = I_Realloc(t->data, t->cap);
    }
}

static int S16(const byte *p) { return (short) (p[0] | (p[1] << 8)); }
static int U16(const byte *p) { return p[0] | (p[1] << 8); }
static int S32(const byte *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24); }

// A lump name of up to 8 characters, quoted for UDMF.
static const char *Name8(const byte *p)
{
    static char buf[4][12];
    static int which;
    char *s = buf[which++ & 3];
    int i;

    for (i = 0; i < 8 && p[i]; i++)
    {
        s[i] = p[i] == '"' || p[i] == '\\' ? '_' : p[i];
    }
    s[i] = 0;
    return s;
}

// The 1.25 boost the PlayStation look gets in Daniel DOOM's renderer.
static int Boost(int c)
{
    c = c * 5 / 4;
    return c > 255 ? 255 : c;
}

// The PlayStation lights a surface up close at full brightness from
// level 128 (brightness = level * 160 / 16384, full at 1.25), twice as
// bright as Doom: its levels are doubled for the engine's own curve.
static int GzLight(int level)
{
    level *= 2;
    return level > 255 ? 255 : level < 0 ? 0 : level;
}

// PlayStation-only sector lights, as Doom's nearest ones.
static int SectorSpecial(int s)
{
    switch (s)
    {
      case 200:             // glow down to dark
      case 201:             // glow up to bright
        return 8;
      case 202:             // rapid strobe
        return 2;
      case 204:             // slow strobe
        return 3;
      default:
        return s >= 200 ? 0 : s;
    }
}

// A UDMF map: TEXTMAP from the map's Doom-format lumps and its PSXDATA.
// Returns the tag of its secret exit, or 0.
static int MapText(int map, text_t *t)
{
    char name[9];
    int base, i, secret = 0;
    const byte *things, *lines, *sides, *verts, *secs, *extra = NULL;
    int nthings, nlines, nsides, nverts, nsecs;
    const byte *seccolor = NULL, *lineflags = NULL, *thingflags = NULL;

    M_snprintf(name, sizeof(name), "MAP%02d", map);
    base = W_GetNumForName(name);
    things = W_CacheLumpNum(base + 1, PU_STATIC);
    nthings = W_LumpLength(base + 1) / 10;
    lines = W_CacheLumpNum(base + 2, PU_STATIC);
    nlines = W_LumpLength(base + 2) / 14;
    sides = W_CacheLumpNum(base + 3, PU_STATIC);
    nsides = W_LumpLength(base + 3) / 30;
    verts = W_CacheLumpNum(base + 4, PU_STATIC);
    nverts = W_LumpLength(base + 4) / 4;
    secs = W_CacheLumpNum(base + 8, PU_STATIC);
    nsecs = W_LumpLength(base + 8) / 26;

    if (base + 11 < numlumps
     && !strncasecmp(lumpinfo[base + 11]->name, "PSXDATA", 8)
     && W_LumpLength(base + 11) >= 16)
    {
        const int len = W_LumpLength(base + 11);

        extra = W_CacheLumpNum(base + 11, PU_STATIC);
        if (!memcmp(extra, "PXD1", 4) && S32(extra + 4) == nsecs
         && len >= 16 + 2 * nsecs)
        {
            const int nl = S32(extra + 8), nt = S32(extra + 12);

            seccolor = extra + 16;
            if (nl == nlines && nt == nthings
             && len >= 16 + 2 * nsecs + 2 * (nl + nt))
            {
                lineflags = extra + 16 + 2 * nsecs;
                thingflags = lineflags + 2 * nl;
            }
        }
    }

    T_Add(t, "// PlayStation Doom MAP%02d, from Daniel DOOM's converted WAD\n"
             "namespace = \"zdoomtranslated\";\n\n", map);

    for (i = 0; i < nthings; i++)
    {
        const byte *p = things + i * 10;
        const int opt = U16(p + 8);
        const int full = thingflags != NULL ? U16(thingflags + 2 * i) : opt;
        const int blend = (full >> 5) & 7;

        T_Add(t, "thing // %d\n{\nx = %d.0;\ny = %d.0;\nangle = %d;\n"
                 "type = %d;\n", i, S16(p), S16(p + 2), S16(p + 4), U16(p + 6));
        if (opt & 1) T_Add(t, "skill1 = true;\nskill2 = true;\n");
        if (opt & 2) T_Add(t, "skill3 = true;\n");
        if (opt & 4) T_Add(t, "skill4 = true;\nskill5 = true;\n");
        if (opt & 8) T_Add(t, "ambush = true;\n");
        T_Add(t, "single = %s;\ncoop = true;\ndm = true;\n",
              (opt & 16) ? "false" : "true");
        if (blend)
        {
            switch (blend >> 1)
            {
              case 0:
                T_Add(t, "renderstyle = \"translucent\";\nalpha = 0.5;\n");
                break;
              case 1:
                T_Add(t, "renderstyle = \"add\";\nalpha = 1.0;\n");
                break;
              case 2:   // the Nightmare Spectre: dark and twice as tough
                T_Add(t, "renderstyle = \"subtract\";\nalpha = 1.0;\n"
                         "health = 2.0;\n");
                break;
              default:
                T_Add(t, "renderstyle = \"add\";\nalpha = 0.25;\n");
                break;
            }
        }
        T_Add(t, "}\n\n");
    }

    for (i = 0; i < nverts; i++)
    {
        T_Add(t, "vertex // %d\n{\nx = %d.0;\ny = %d.0;\n}\n\n", i,
              S16(verts + i * 4), S16(verts + i * 4 + 2));
    }

    for (i = 0; i < nlines; i++)
    {
        const byte *p = lines + i * 14;
        const int flags = U16(p + 4), special = U16(p + 6), tag = U16(p + 8);
        const int front = U16(p + 10), back = U16(p + 12);
        const int psx = lineflags != NULL ? U16(lineflags + 2 * i) : flags;

        T_Add(t, "linedef // %d\n{\nv1 = %d;\nv2 = %d;\nsidefront = %d;\n",
              i, U16(p), U16(p + 2), front);
        if (back != 0xffff) T_Add(t, "sideback = %d;\n", back);
        if (flags & 1)   T_Add(t, "blocking = true;\n");
        if (flags & 2)   T_Add(t, "blockmonsters = true;\n");
        if (flags & 4)   T_Add(t, "twosided = true;\n");
        if (flags & 8)   T_Add(t, "dontpegtop = true;\n");
        if (flags & 16)  T_Add(t, "dontpegbottom = true;\n");
        if (flags & 32)  T_Add(t, "secret = true;\n");
        if (flags & 64)  T_Add(t, "blocksound = true;\n");
        if (flags & 128) T_Add(t, "dontdraw = true;\n");
        if (flags & 256) T_Add(t, "mapped = true;\n");
        if (psx & ML_PSXTRANSLUCENT) T_Add(t, "alpha = 0.5;\n");

        // the PlayStation's scrolling walls become sidedef scrolling
        if (special >= 200 && special <= 203)
        {
        }
        else if (special != 0)
        {
            T_Add(t, "special = %d;\narg0 = %d;\n", special, tag);
            if (special == 51 || special == 124)
            {
                secret = tag;
            }
        }
        if (tag != 0)
        {
            T_Add(t, "id = %d;\n", tag);
        }
        T_Add(t, "}\n\n");
    }

    for (i = 0; i < nsides; i++)
    {
        const byte *p = sides + i * 30;
        int k;

        T_Add(t, "sidedef // %d\n{\nsector = %d;\n", i, U16(p + 28));
        if (S16(p)) T_Add(t, "offsetx = %d;\n", S16(p));
        if (S16(p + 2)) T_Add(t, "offsety = %d;\n", S16(p + 2));
        T_Add(t, "texturetop = \"%s\";\ntexturebottom = \"%s\";\n"
                 "texturemiddle = \"%s\";\n",
              Name8(p + 4), Name8(p + 12), Name8(p + 20));

        // a PlayStation scroller (3 units per 7 tics) on its front side
        for (k = 0; k < nlines; k++)
        {
            const byte *l = lines + k * 14;
            const int special = U16(l + 6);

            if (U16(l + 10) == i && special >= 200 && special <= 203)
            {
                const char *axis = special <= 201 ? "xscroll" : "yscroll";
                const char *sign = special == 200 || special == 202 ? "" : "-";

                T_Add(t, "%s = %s0.428571;\n", axis, sign);
            }
        }
        T_Add(t, "}\n\n");
    }

    for (i = 0; i < nsecs; i++)
    {
        const byte *p = secs + i * 26;
        const int special = S16(p + 22), tag = S16(p + 24);

        T_Add(t, "sector // %d\n{\nheightfloor = %d;\nheightceiling = %d;\n"
                 "texturefloor = \"%s\";\ntextureceiling = \"%s\";\n"
                 "lightlevel = %d;\n", i, S16(p), S16(p + 2),
              Name8(p + 4), Name8(p + 12), GzLight(S16(p + 20)));
        if (SectorSpecial(special)) T_Add(t, "special = %d;\n", SectorSpecial(special));
        if (tag) T_Add(t, "id = %d;\n", tag);
        // colour 0 is plain white, as Daniel DOOM's renderer has it
        if (seccolor != NULL && seccolor[i] != 0)
        {
            const byte *c = psxlights[seccolor[i]];
            const int r = Boost(c[0]), g = Boost(c[1]), b = Boost(c[2]);

            if (r != 255 || g != 255 || b != 255)
            {
                T_Add(t, "lightcolor = %d; // #%02X%02X%02X\n",
                      (r << 16) | (g << 8) | b, r, g, b);
            }
        }
        T_Add(t, "}\n\n");
    }

    W_ReleaseLumpNum(base + 1);
    W_ReleaseLumpNum(base + 2);
    W_ReleaseLumpNum(base + 3);
    W_ReleaseLumpNum(base + 4);
    W_ReleaseLumpNum(base + 8);
    if (extra != NULL)
    {
        W_ReleaseLumpNum(base + 11);
    }
    return secret;
}

// Doom II's music, in the order the PlayStation's track numbers count.
static const char *const musicnames[32] =
{
    "RUNNIN", "STALKS", "COUNTD", "BETWEE", "DOOM",   "THE_DA", "SHAWN",
    "DDTBLU", "IN_CIT", "DEAD",   "STLKS2", "THEDA2", "DOOM2",  "DDTBL2",
    "RUNNI2", "DEAD2",  "STLKS3", "ROMERO", "SHAWN2", "MESSAG", "COUNT2",
    "DDTBL3", "AMPIE",  "THEDA3", "ADRIAN", "MESSG2", "ROMER2", "TENSE",
    "SHAWN3", "OPENIN", "EVIL",   "ULTIMA",
};

typedef struct
{
    char name[8];
    int pos, size;
} entry_t;

// The fire sky (SKY09), which Daniel DOOM runs live, as FIRE_FRAMES
// frames for ANIMDEFS: the PlayStation's update (see psx_spec.c) at its
// 15 Hz, shown 2 tics each.
#define FIRE_W 64
#define FIRE_H 128
#define FIRE_FRAMES 32

static byte *FireFrames(void)
{
    const int lump = W_CheckNumForName("FIRESKY");
    byte color[256], heat[FIRE_W * FIRE_H];
    byte *frames;
    int f, x, y, rnd = 0;

    if (lump < 0 || W_LumpLength(lump) < 256 + FIRE_W * FIRE_H)
    {
        return NULL;
    }
    memcpy(color, W_CacheLumpNum(lump, PU_STATIC), 256);
    memcpy(heat, (byte *) W_CacheLumpNum(lump, PU_STATIC) + 256, sizeof(heat));
    W_ReleaseLumpNum(lump);
    frames = malloc(FIRE_FRAMES * FIRE_W * FIRE_H);
    for (f = -64; f < FIRE_FRAMES; f++)
    {
        for (x = 0; x < FIRE_W; x++)
        {
            for (y = 1; y < FIRE_H; y++)
            {
                const byte h = heat[y * FIRE_W + x];
                byte *const dst = &heat[(y - 1) * FIRE_W];

                if (h == 0)
                {
                    dst[x] = 0;
                }
                else
                {
                    const int dx = M_RandomTable(rnd++) & 3;
                    const int decay = M_RandomTable(rnd++) & 1;

                    dst[(x + 1 - dx) & (FIRE_W - 1)] = h - decay;
                }
            }
        }
        if (f >= 0)
        {
            for (y = 0; y < FIRE_H; y++)
            {
                for (x = 0; x < FIRE_W; x++)
                {
                    frames[(f * FIRE_H + y) * FIRE_W + x] = color[heat[y * FIRE_W + x]];
                }
            }
        }
    }
    return frames;
}

// A 64x128 opaque Doom patch from one frame (one 128-pixel post per
// column, split at 127 to keep lengths in a byte).
static byte *FirePatch(const byte *pix, int *size)
{
    const int colsize = 2 * (2 + 1) + 128 + 2 + 1;
    byte *d = calloc(1, 8 + 4 * FIRE_W + FIRE_W * colsize);
    int x, y, at = 8 + 4 * FIRE_W;

    d[0] = FIRE_W; d[2] = FIRE_H;
    for (x = 0; x < FIRE_W; x++)
    {
        byte *c = d + at;
        int k = 0;

        d[8 + 4 * x] = at; d[9 + 4 * x] = at >> 8; d[10 + 4 * x] = at >> 16;
        // rows 0-63 and 64-127
        for (y = 0; y < FIRE_H; y += 64)
        {
            int i;

            c[k++] = y;
            c[k++] = 64;
            c[k++] = pix[y * FIRE_W + x];
            for (i = 0; i < 64; i++)
            {
                c[k++] = pix[(y + i) * FIRE_W + x];
            }
            c[k++] = pix[(y + 63) * FIRE_W + x];
        }
        c[k++] = 0xff;
        at += k;
    }
    *size = at;
    return d;
}

// Weapon sprites: the PlayStation places them on a 256-wide screen from
// its centre (x = centre + (sx - xoff) * 1.25) and a 200-line view that
// Doom's 168 lines show; GZDoom-family engines place them as Doom does
// (x = sx - xoff, top = sy - yoff, weapon at rest at sy 32).
static const char *const weaponsprites[] =
{
    "PUNG", "PISG", "PISF", "SHTG", "SHTF", "SHT2", "CHGG", "CHGF",
    "MISG", "MISF", "SAWG", "PLSG", "PLSF", "BFGG", "BFGF",
};

static boolean IsWeaponSprite(const char *name)
{
    size_t i;

    for (i = 0; i < arrlen(weaponsprites); i++)
    {
        if (!strncasecmp(name, weaponsprites[i], 4))
        {
            return true;
        }
    }
    return false;
}

static byte *WeaponPatch(int lump, int *size)
{
    const int len = W_LumpLength(lump);
    byte *d = malloc(len);
    int w, xoff, yoff;

    memcpy(d, W_CacheLumpNum(lump, PU_STATIC), len);
    W_ReleaseLumpNum(lump);
    w = S16(d);
    xoff = S16(d + 4);
    yoff = S16(d + 6);
    xoff = (xoff * 5 - w / 2) / 4 - 159;
    yoff = 32 - (199 - yoff) * 21 / 25;
    d[4] = xoff; d[5] = xoff >> 8;
    d[6] = yoff; d[7] = yoff >> 8;
    *size = len;
    return d;
}

void PSX_WriteUZDoomCompanion(const char *path)
{
    text_t maps[PSX_NUMMAPS + 1];
    text_t info = { 0 };
    int secret[PSX_NUMMAPS + 1];
    entry_t dir[PSX_NUMMAPS * 3 + 512];
    int ndir = 0, pos = 12, map, i;
    FILE *f;

    memset(maps, 0, sizeof(maps));
    for (map = 1; map <= PSX_NUMMAPS; map++)
    {
        secret[map] = MapText(map, &maps[map]);
    }

    T_Add(&info, "// PlayStation Doom for GZDoom-family engines: load after\n"
                 "// psxdoom-converted.wad.  Written by Daniel DOOM.\n\n"
                 "cluster 101 { }\ncluster 102 { }\n\n");
    for (map = 1; map <= PSX_NUMMAPS; map++)
    {
        const psxmapinfo_t *m = &psxmaps[map];
        char sky[9] = { 0 };
        const int mus = (m->music > 0 ? m->music - 1 : map - 1) % 32;

        M_StringCopy(sky, m->sky[0] ? m->sky : "SKY01", sizeof(sky));
        if (!strcasecmp(sky, "SKY09"))
        {
            M_StringCopy(sky, "FSKY01", sizeof(sky));
        }
        T_Add(&info, "map MAP%02d \"%s\"\n{\n\tlevelnum = %d\n", map,
              m->name[0] ? m->name : "Unknown", map);
        if (map == PSX_NUMREGULAR || map == PSX_NUMMAPS)
        {
            T_Add(&info, "\tnext = \"EndGameC\"\n");
        }
        else
        {
            T_Add(&info, "\tnext = \"MAP%02d\"\n", map + 1);
        }
        if (secret[map] >= 1 && secret[map] <= PSX_NUMMAPS)
        {
            T_Add(&info, "\tsecretnext = \"MAP%02d\"\n", secret[map]);
        }
        T_Add(&info, "\tsky1 = \"%s\", 0\n\tmusic = \"D_%s\"\n"
                     "\tcluster = %d\n\tpar = 0\n}\n\n",
              sky, musicnames[mus], m->cluster == 2 ? 102 : 101);
    }

    f = M_fopen(path, "wb");
    if (f == NULL)
    {
        I_Error("-makeuzdoom: cannot write %s", path);
    }
    fwrite("PWAD\0\0\0\0\0\0\0\0", 1, 12, f);

#define ADD(nm, d, n) do { \
        strncpy(dir[ndir].name, nm, 8); \
        dir[ndir].pos = pos; dir[ndir].size = n; \
        if (n > 0) fwrite(d, 1, n, f); \
        pos += n; ndir++; } while (0)

    ADD("MAPINFO", info.data, info.size);

    // the fire sky's frames: patches, TEXTURES and ANIMDEFS
    {
        byte *frames = FireFrames();

        if (frames != NULL)
        {
            text_t textures = { 0 }, animdefs = { 0 };
            int k;

            T_Add(&animdefs, "texture FSKY01 range FSKY%02d tics 2\n",
                  FIRE_FRAMES);
            for (k = 0; k < FIRE_FRAMES; k++)
            {
                T_Add(&textures, "WallTexture \"FSKY%02d\", %d, %d\n"
                                 "{\n\tPatch \"FSKYP%02d\", 0, 0\n}\n",
                      k + 1, FIRE_W, FIRE_H, k + 1);
            }
            ADD("TEXTURES", textures.data, textures.size);
            ADD("ANIMDEFS", animdefs.data, animdefs.size);
            ADD("P_START", "", 0);
            for (k = 0; k < FIRE_FRAMES; k++)
            {
                char nm[9];
                int size;
                byte *d = FirePatch(frames + k * FIRE_W * FIRE_H, &size);

                M_snprintf(nm, sizeof(nm), "FSKYP%02d", k + 1);
                ADD(nm, d, size);
                free(d);
            }
            ADD("P_END", "", 0);
            free(textures.data);
            free(animdefs.data);
            free(frames);
        }
    }

    // the weapon sprites, placed as the PlayStation places them
    {
        unsigned int k;

        ADD("S_START", "", 0);
        for (k = 0; k < numlumps; k++)
        {
            char nm[9] = { 0 };

            memcpy(nm, lumpinfo[k]->name, 8);
            if (strlen(nm) >= 6 && IsWeaponSprite(nm)
             && W_CheckNumForName(nm) == (int) k && W_LumpLength(k) > 8)
            {
                int size;
                byte *d = WeaponPatch(k, &size);

                if (ndir < (int) arrlen(dir))
                {
                    ADD(nm, d, size);
                }
                free(d);
            }
        }
        ADD("S_END", "", 0);
    }
    for (map = 1; map <= PSX_NUMMAPS; map++)
    {
        char nm[9];

        M_snprintf(nm, sizeof(nm), "MAP%02d", map);
        ADD(nm, "", 0);
        ADD("TEXTMAP", maps[map].data, maps[map].size);
        ADD("ENDMAP", "", 0);
        free(maps[map].data);
    }
#undef ADD

    for (i = 0; i < ndir; i++)
    {
        byte e[16];

        e[0] = dir[i].pos; e[1] = dir[i].pos >> 8;
        e[2] = dir[i].pos >> 16; e[3] = dir[i].pos >> 24;
        e[4] = dir[i].size; e[5] = dir[i].size >> 8;
        e[6] = dir[i].size >> 16; e[7] = dir[i].size >> 24;
        memcpy(e + 8, dir[i].name, 8);
        fwrite(e, 1, 16, f);
    }
    {
        byte h[8] = { ndir, ndir >> 8, ndir >> 16, ndir >> 24,
                      pos, pos >> 8, pos >> 16, pos >> 24 };

        fseek(f, 4, SEEK_SET);
        fwrite(h, 1, 8, f);
    }
    fclose(f);
    free(info.data);
    printf("PlayStation Doom: wrote %s (59 UDMF maps and a MAPINFO for "
           "GZDoom-family engines)\n", path);
}
