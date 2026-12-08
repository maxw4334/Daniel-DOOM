//
// Daniel DOOM: loading ZDoom-style .pk3 (zip) mods.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// A .pk3 is a zip whose folders stand for WAD namespaces.  It is turned
// into an ordinary PWAD once and cached (configdir/pk3cache), so the
// rest of the engine loads it like any WAD:
//
//   (root), graphics/, sounds/, music/   lumps by base name
//   patches/, textures/                  P_START..P_END (textures/ also
//                                        get a one-patch TEXTURE entry)
//   sprites/                             S_START..S_END
//   flats/                               F_START..F_END
//   maps/NAME.wad                        that WAD's lumps
//   filter/game-doom/, filter/doom*/     as if at the root
//
// PNG pictures become Doom patches (or 64x64 flats) in the IWAD's
// palette, keeping their grAb offsets; PCM WAV sounds become Doom sound
// lumps.  What only GZDoom-family engines run (DECORATE, ZScript, ACS,
// UDMF maps, models, shaders) is left out, and the log says so.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "doomtype.h"
#include "i_swap.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"
#include "w_wad.h"
#include "w_pk3.h"
#include "z_zone.h"

#include "launcher/inflate.h"

#define PK3_CONVERTER_VERSION "pk3v1"

typedef struct
{
    byte *data;
    int size, cap;
} pbuf_t;

static void PB_Put(pbuf_t *b, const void *p, int n)
{
    if (b->size + n > b->cap)
    {
        b->cap = (b->size + n) * 2 + 4096;
        b->data = I_Realloc(b->data, b->cap);
    }
    memcpy(b->data + b->size, p, n);
    b->size += n;
}

static void PB_Byte(pbuf_t *b, int v) { byte c = v; PB_Put(b, &c, 1); }
static void PB_Short(pbuf_t *b, int v) { PB_Byte(b, v); PB_Byte(b, v >> 8); }
static void PB_Long(pbuf_t *b, int v) { PB_Short(b, v); PB_Short(b, v >> 16); }

static unsigned RdU16(const byte *p) { return p[0] | (p[1] << 8); }
static unsigned RdU32(const byte *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned) p[3] << 24); }
static unsigned RdB32(const byte *p) { return ((unsigned) p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

// ---------------------------------------------------------------------
// Zip

typedef struct
{
    char path[256];     // lower case, '/' separated
    int method;
    unsigned csize, usize, offset;
} zentry_t;

static byte *ReadFile(const char *path, int *size)
{
    FILE *f = M_fopen(path, "rb");
    byte *data;
    long n;

    if (f == NULL)
    {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(n > 0 ? n : 1);
    if (data == NULL || fread(data, 1, n, f) != (size_t) n)
    {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (int) n;
    return data;
}

static int ZipDirectory(const byte *zip, int size, zentry_t **out)
{
    int eocd = -1, i, n, pos;
    zentry_t *e;

    for (i = size - 22; i >= 0 && i >= size - 22 - 65535; i--)
    {
        if (RdU32(zip + i) == 0x06054b50)
        {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
    {
        return -1;
    }
    n = RdU16(zip + eocd + 10);
    pos = RdU32(zip + eocd + 16);
    e = calloc(n > 0 ? n : 1, sizeof(zentry_t));
    for (i = 0; i < n; i++)
    {
        int namelen, k;

        if (pos + 46 > size || RdU32(zip + pos) != 0x02014b50)
        {
            free(e);
            return -1;
        }
        namelen = RdU16(zip + pos + 28);
        e[i].method = RdU16(zip + pos + 10);
        e[i].csize = RdU32(zip + pos + 20);
        e[i].usize = RdU32(zip + pos + 24);
        e[i].offset = RdU32(zip + pos + 42);
        for (k = 0; k < namelen && k < 255; k++)
        {
            char c = zip[pos + 46 + k];

            e[i].path[k] = c == '\\' ? '/' : (c >= 'A' && c <= 'Z' ? c + 32 : c);
        }
        e[i].path[k] = 0;
        pos += 46 + namelen + RdU16(zip + pos + 30) + RdU16(zip + pos + 32);
    }
    *out = e;
    return n;
}

static byte *ZipRead(const byte *zip, int size, const zentry_t *e)
{
    unsigned start;
    byte *out;

    if (e->offset + 30 > (unsigned) size || RdU32(zip + e->offset) != 0x04034b50)
    {
        return NULL;
    }
    start = e->offset + 30 + RdU16(zip + e->offset + 26)
          + RdU16(zip + e->offset + 28);
    if (start + e->csize > (unsigned) size)
    {
        return NULL;
    }
    out = malloc(e->usize + 1);
    if (e->method == 0 && e->csize == e->usize)
    {
        memcpy(out, zip + start, e->usize);
    }
    else if (e->method != 8
          || inflate_raw(zip + start, e->csize, out, e->usize) < 0)
    {
        free(out);
        return NULL;
    }
    return out;
}

// ---------------------------------------------------------------------
// Pictures: PNG to the palette, then to a Doom patch or flat

static const byte *palette;       // PLAYPAL's first 768 bytes
static byte *rgbmap;              // RGB555 -> nearest palette index

static int Nearest(int r, int g, int b)
{
    int i, best = 0, bestd = 1 << 30;

    for (i = 0; i < 256; i++)
    {
        const int dr = palette[i * 3] - r, dg = palette[i * 3 + 1] - g,
                  db = palette[i * 3 + 2] - b;
        const int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;

        if (d < bestd)
        {
            bestd = d;
            best = i;
        }
    }
    return best;
}

static int PalIndex(int r, int g, int b)
{
    const int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);

    if (rgbmap[key * 2 + 1] == 0)
    {
        rgbmap[key * 2] = Nearest((r & 0xf8) | 4, (g & 0xf8) | 4, (b & 0xf8) | 4);
        rgbmap[key * 2 + 1] = 1;
    }
    return rgbmap[key * 2];
}

typedef struct
{
    int w, h, xoff, yoff;
    byte *pix;      // palette indices
    byte *mask;     // 1 = opaque
} picture_t;

static int Paeth(int a, int b, int c)
{
    const int p = a + b - c;
    const int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);

    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

static boolean DecodePNG(const byte *d, int size, picture_t *pic)
{
    pbuf_t idat = { 0 };
    byte plte[768], trns[256];
    int pos = 8, w = 0, h = 0, depth = 0, ctype = 0, interlace = 0;
    int i, x, y, channels, bpp, stride, ntrns = 0;
    boolean have_trns_rgb = false;
    int trns_r = -1, trns_g = -1, trns_b = -1;
    byte *raw, *prev, *cur;

    memset(trns, 255, sizeof(trns));
    pic->xoff = pic->yoff = 0;
    if (size < 8 || memcmp(d, "\x89PNG\r\n\x1a\n", 8))
    {
        return false;
    }
    while (pos + 12 <= size)
    {
        const unsigned len = RdB32(d + pos);
        const byte *type = d + pos + 4, *body = d + pos + 8;

        if (pos + 12 + len > (unsigned) size)
        {
            break;
        }
        if (!memcmp(type, "IHDR", 4) && len >= 13)
        {
            w = RdB32(body);
            h = RdB32(body + 4);
            depth = body[8];
            ctype = body[9];
            interlace = body[12];
        }
        else if (!memcmp(type, "PLTE", 4))
        {
            memcpy(plte, body, len < 768 ? len : 768);
        }
        else if (!memcmp(type, "tRNS", 4))
        {
            if (ctype == 3)
            {
                ntrns = len < 256 ? len : 256;
                memcpy(trns, body, ntrns);
            }
            else if (ctype == 2 && len >= 6)
            {
                have_trns_rgb = true;
                trns_r = (body[0] << 8 | body[1]) >> (depth == 16 ? 8 : 0);
                trns_g = (body[2] << 8 | body[3]) >> (depth == 16 ? 8 : 0);
                trns_b = (body[4] << 8 | body[5]) >> (depth == 16 ? 8 : 0);
            }
        }
        else if (!memcmp(type, "grAb", 4) && len >= 8)
        {
            pic->xoff = (int) RdB32(body);
            pic->yoff = (int) RdB32(body + 4);
        }
        else if (!memcmp(type, "IDAT", 4))
        {
            PB_Put(&idat, body, len);
        }
        else if (!memcmp(type, "IEND", 4))
        {
            break;
        }
        pos += 12 + len;
    }
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || interlace || idat.size < 6)
    {
        free(idat.data);
        return false;
    }
    channels = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1
             : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (channels == 0 || (depth != 8 && depth != 16 && !(ctype == 3 || ctype == 0)))
    {
        free(idat.data);
        return false;
    }
    bpp = (channels * depth + 7) / 8;
    stride = (w * channels * depth + 7) / 8;
    raw = malloc((stride + 1) * h);
    // zlib stream: 2-byte header, deflate data, adler32
    if (inflate_raw(idat.data + 2, idat.size - 2, raw, (stride + 1) * h) < 0)
    {
        free(idat.data);
        free(raw);
        return false;
    }
    free(idat.data);

    // unfilter in place: row y's data at raw + y*(stride+1) + 1
    prev = NULL;
    for (y = 0; y < h; y++)
    {
        const int f = raw[y * (stride + 1)];

        cur = raw + y * (stride + 1) + 1;
        for (x = 0; x < stride; x++)
        {
            const int a = x >= bpp ? cur[x - bpp] : 0;
            const int b = prev != NULL ? prev[x] : 0;
            const int c = (prev != NULL && x >= bpp) ? prev[x - bpp] : 0;

            switch (f)
            {
              case 1: cur[x] += a; break;
              case 2: cur[x] += b; break;
              case 3: cur[x] += (a + b) / 2; break;
              case 4: cur[x] += Paeth(a, b, c); break;
              default: break;
            }
        }
        prev = cur;
    }

    pic->w = w;
    pic->h = h;
    pic->pix = malloc(w * h);
    pic->mask = malloc(w * h);
    for (y = 0; y < h; y++)
    {
        const byte *row = raw + y * (stride + 1) + 1;

        for (x = 0; x < w; x++)
        {
            int r, g, b, a = 255;

            if (ctype == 3 || (ctype == 0 && depth < 8))
            {
                const int per = 8 / depth;
                const int v = (row[x / per] >> ((per - 1 - x % per) * depth))
                            & ((1 << depth) - 1);

                if (ctype == 3)
                {
                    r = plte[v * 3]; g = plte[v * 3 + 1]; b = plte[v * 3 + 2];
                    a = v < ntrns ? trns[v] : 255;
                }
                else
                {
                    r = g = b = v * 255 / ((1 << depth) - 1);
                }
            }
            else
            {
                const int step = depth / 8;
                const byte *p = row + x * channels * step;

                switch (ctype)
                {
                  case 0: r = g = b = p[0]; break;
                  case 2: r = p[0]; g = p[step]; b = p[2 * step]; break;
                  case 4: r = g = b = p[0]; a = p[step]; break;
                  default: r = p[0]; g = p[step]; b = p[2 * step]; a = p[3 * step]; break;
                }
                if (have_trns_rgb && r == trns_r && g == trns_g && b == trns_b)
                {
                    a = 0;
                }
            }
            pic->mask[y * w + x] = a >= 128;
            pic->pix[y * w + x] = PalIndex(r, g, b);
        }
    }
    free(raw);
    return true;
}

// Is this a Doom patch already?
static boolean IsPatch(const byte *d, int size)
{
    int w, h, i;

    if (size < 13)
    {
        return false;
    }
    w = (short) RdU16(d);
    h = (short) RdU16(d + 2);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || size < 8 + 4 * w)
    {
        return false;
    }
    for (i = 0; i < w; i++)
    {
        const unsigned off = RdU32(d + 8 + 4 * i);

        if (off < (unsigned) (8 + 4 * w) || off >= (unsigned) size)
        {
            return false;
        }
    }
    return true;
}

static void MakePatch(const picture_t *pic, pbuf_t *out)
{
    const int h = pic->h > 254 ? 254 : pic->h;     // tall pictures are cut
    int x, y, colstart;

    PB_Short(out, pic->w);
    PB_Short(out, h);
    PB_Short(out, pic->xoff);
    PB_Short(out, pic->yoff);
    colstart = out->size;
    for (x = 0; x < pic->w; x++)
    {
        PB_Long(out, 0);
    }
    for (x = 0; x < pic->w; x++)
    {
        const int at = out->size;

        out->data[colstart + 4 * x] = at;
        out->data[colstart + 4 * x + 1] = at >> 8;
        out->data[colstart + 4 * x + 2] = at >> 16;
        out->data[colstart + 4 * x + 3] = at >> 24;
        for (y = 0; y < h; )
        {
            int len = 0;

            if (!pic->mask[y * pic->w + x])
            {
                y++;
                continue;
            }
            while (y + len < h && len < 128 && pic->mask[(y + len) * pic->w + x])
            {
                len++;
            }
            PB_Byte(out, y);
            PB_Byte(out, len);
            PB_Byte(out, pic->pix[y * pic->w + x]);
            for (int k = 0; k < len; k++)
            {
                PB_Byte(out, pic->pix[(y + k) * pic->w + x]);
            }
            PB_Byte(out, pic->pix[(y + len - 1) * pic->w + x]);
            y += len;
        }
        PB_Byte(out, 0xff);
    }
}

static void MakeFlat(const picture_t *pic, pbuf_t *out)
{
    int x, y;

    for (y = 0; y < 64; y++)
    {
        for (x = 0; x < 64; x++)
        {
            PB_Byte(out, pic->pix[(y * pic->h / 64) * pic->w + x * pic->w / 64]);
        }
    }
}

// ---------------------------------------------------------------------
// Sounds: PCM WAV to a Doom sound lump (8-bit, any rate up to 65535 Hz)

static boolean WavToDoom(const byte *d, int size, pbuf_t *out)
{
    int pos = 12, channels = 0, rate = 0, bits = 0, fmt = 0;
    const byte *data = NULL;
    int datalen = 0, frames, i, k;

    if (size < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4))
    {
        return false;
    }
    while (pos >= 0 && pos + 8 <= size)
    {
        const unsigned ulen = RdU32(d + pos + 4);
        const int len = ulen > (unsigned) (size - pos - 8)
                      ? size - pos - 8 : (int) ulen;

        if (!memcmp(d + pos, "fmt ", 4) && len >= 16)
        {
            fmt = RdU16(d + pos + 8);
            channels = RdU16(d + pos + 10);
            rate = RdU32(d + pos + 12);
            bits = RdU16(d + pos + 22);
        }
        else if (!memcmp(d + pos, "data", 4))
        {
            data = d + pos + 8;
            datalen = len < size - pos - 8 ? len : size - pos - 8;
        }
        pos += 8 + len + (len & 1);
    }
    if (data == NULL || fmt != 1 || channels < 1 || (bits != 8 && bits != 16)
     || rate <= 0)
    {
        return false;
    }
    frames = datalen / (channels * bits / 8);
    // halve the rate until it fits Doom's 16-bit field
    k = 1;
    while (rate / k > 65535)
    {
        k++;
    }
    PB_Short(out, 3);
    PB_Short(out, rate / k);
    PB_Long(out, frames / k + 32);
    for (i = 0; i < 16; i++) PB_Byte(out, 128);
    for (i = 0; i < frames; i += k)
    {
        int sum = 0, c;

        for (c = 0; c < channels; c++)
        {
            const byte *s = data + (i * channels + c) * (bits / 8);

            sum += bits == 8 ? s[0] - 128 : ((short) RdU16(s)) >> 8;
        }
        PB_Byte(out, sum / channels + 128);
    }
    for (i = 0; i < 16; i++) PB_Byte(out, 128);
    return true;
}

// ---------------------------------------------------------------------
// The output WAD

typedef struct
{
    char name[9];
    byte *data;
    int size;
} olump_t;

typedef struct
{
    olump_t *l;
    int n, cap;
} olist_t;

static void OAdd(olist_t *o, const char *name, byte *data, int size)
{
    if (o->n == o->cap)
    {
        o->cap = o->cap * 2 + 64;
        o->l = I_Realloc(o->l, o->cap * sizeof(olump_t));
    }
    memset(o->l[o->n].name, 0, 9);
    strncpy(o->l[o->n].name, name, 8);
    o->l[o->n].data = data;
    o->l[o->n].size = size;
    o->n++;
}

// Lump name from a path: the base name without extension, upper case.
static void LumpName(const char *path, char *name)
{
    const char *base = strrchr(path, '/');
    int i;

    base = base != NULL ? base + 1 : path;
    for (i = 0; i < 8 && base[i] && base[i] != '.'; i++)
    {
        name[i] = base[i] >= 'a' && base[i] <= 'z' ? base[i] - 32 : base[i];
    }
    name[i] = 0;
}

static boolean EndsWith(const char *s, const char *end)
{
    const size_t a = strlen(s), b = strlen(end);

    return a >= b && !strcmp(s + a - b, end);
}

// Path under a "filter/" folder that applies to Doom: the rest of the
// path, or NULL to leave it out.
static const char *Unfilter(const char *path)
{
    static const char *const ok[] = { "game-doom/", "doom/", "doom.id/",
                                      "doom.doom2/", "doom.id.doom2/",
                                      "doom.id.doom2.commercial/" };
    size_t i;

    if (strncmp(path, "filter/", 7))
    {
        return path;
    }
    for (i = 0; i < arrlen(ok); i++)
    {
        if (!strncmp(path + 7, ok[i], strlen(ok[i])))
        {
            return path + 7 + strlen(ok[i]);
        }
    }
    return NULL;
}

static char *CacheName(const char *pk3, int size)
{
    struct stat st;
    char base[64], *dir, *path;
    long mtime = 0;

    if (stat(pk3, &st) == 0)
    {
        mtime = (long) st.st_mtime;
    }
    M_StringCopy(base, M_BaseName(pk3), sizeof(base));
    dir = M_StringJoin(configdir, "pk3cache", NULL);
    M_MakeDirectory(dir);
    {
        char tail[96];

        M_snprintf(tail, sizeof(tail), "-%d-%ld-" PK3_CONVERTER_VERSION ".wad",
                   size, mtime);
        path = M_StringJoin(dir, DIR_SEPARATOR_S, base, tail, NULL);
    }
    free(dir);
    return path;
}

char *W_Pk3ToWad(const char *pk3)
{
    int zipsize = 0, n, i;
    byte *zip;
    zentry_t *e = NULL;
    char *out;
    olist_t root = { 0 }, maps = { 0 }, patches = { 0 }, sprites = { 0 },
            flats = { 0 };
    pbuf_t tex = { 0 }, pnames = { 0 };
    int numtex = 0, skipped_snd = 0, skipped_pic = 0;
    boolean zdoom_only = false;
    FILE *f;

    zip = ReadFile(pk3, &zipsize);
    if (zip == NULL)
    {
        I_Error("Cannot read %s", pk3);
    }
    out = CacheName(pk3, zipsize);
    if (M_FileExists(out) && !M_ParmExists("-repk3"))
    {
        free(zip);
        printf(" %s: using the converted copy %s\n", M_BaseName(pk3), out);
        return out;
    }

    n = ZipDirectory(zip, zipsize, &e);
    if (n < 0)
    {
        I_Error("%s is not a zip (.pk3) file Daniel DOOM can read", pk3);
    }
    {
        const int pal = W_CheckNumForName("PLAYPAL");

        palette = pal >= 0 ? W_CacheLumpNum(pal, PU_STATIC) : NULL;
        if (palette == NULL)
        {
            I_Error("W_Pk3ToWad: no PLAYPAL loaded");
        }
    }
    rgbmap = calloc(32768 * 2, 1);

    // a mod's own PLAYPAL wins over the IWAD's for its pictures
    for (i = 0; i < n; i++)
    {
        const char *p = Unfilter(e[i].path);
        char nm[9];

        if (p != NULL && strchr(p, '/') == NULL)
        {
            LumpName(p, nm);
            if (!strcmp(nm, "PLAYPAL") && e[i].usize >= 768)
            {
                palette = ZipRead(zip, zipsize, &e[i]);
            }
        }
    }

    for (i = 0; i < n; i++)
    {
        const char *p = Unfilter(e[i].path);
        const char *slash;
        char nm[9], top[32] = "";
        byte *data;
        int size = e[i].usize;

        if (p == NULL || EndsWith(p, "/") || e[i].usize == 0)
        {
            continue;
        }
        slash = strchr(p, '/');
        if (slash != NULL)
        {
            M_StringCopy(top, p, (slash - p + 1) < (int) sizeof(top)
                                 ? (slash - p + 1) : (int) sizeof(top));
        }
        LumpName(p, nm);

        // what Daniel DOOM cannot run
        if (!strcmp(top, "acs") || !strcmp(top, "hires") || !strcmp(top, "models")
         || !strcmp(top, "voxels") || !strcmp(top, "shaders")
         || !strcmp(top, "brightmaps") || !strcmp(top, "materials")
         || !strcmp(top, "zscript") || !strcmp(top, "filter"))
        {
            zdoom_only |= !strcmp(top, "zscript");
            continue;
        }
        if (top[0] == 0 && (!strncmp(nm, "DECORATE", 8) || !strncmp(nm, "ZSCRIPT", 7)))
        {
            zdoom_only = true;
            continue;
        }

        data = ZipRead(zip, zipsize, &e[i]);
        if (data == NULL)
        {
            continue;
        }

        if (!strcmp(top, "maps") && EndsWith(p, ".wad") && size >= 12
         && (!memcmp(data, "PWAD", 4) || !memcmp(data, "IWAD", 4)))
        {
            const int num = RdU32(data + 4), dir = RdU32(data + 8);
            int k;

            for (k = 0; k < num && dir + 16 * (k + 1) <= size; k++)
            {
                const byte *de = data + dir + 16 * k;
                const int pos = RdU32(de), len = RdU32(de + 4);
                char ln[9] = { 0 };
                byte *copy = NULL;

                memcpy(ln, de + 8, 8);
                if (!strcmp(ln, "TEXTMAP"))
                {
                    zdoom_only = true;
                }
                if (len > 0 && pos + len <= size)
                {
                    copy = malloc(len);
                    memcpy(copy, data + pos, len);
                }
                OAdd(&maps, ln, copy, copy != NULL ? len : 0);
            }
            free(data);
            continue;
        }

        if (!strcmp(top, "sprites") || !strcmp(top, "patches")
         || !strcmp(top, "textures") || !strcmp(top, "graphics")
         || !strcmp(top, "flats")
         || (top[0] == 0 && EndsWith(p, ".png")))
        {
            picture_t pic;
            pbuf_t b = { 0 };
            const boolean flat = !strcmp(top, "flats");

            if (DecodePNG(data, size, &pic))
            {
                if (flat)
                {
                    MakeFlat(&pic, &b);
                }
                else
                {
                    MakePatch(&pic, &b);
                }
                free(pic.pix);
                free(pic.mask);
                free(data);
                data = b.data;
                size = b.size;
            }
            else if (!(flat ? size == 4096 : IsPatch(data, size)))
            {
                skipped_pic++;
                free(data);
                continue;
            }

            if (flat)
            {
                OAdd(&flats, nm, data, size);
            }
            else if (!strcmp(top, "sprites"))
            {
                OAdd(&sprites, nm, data, size);
            }
            else if (!strcmp(top, "patches"))
            {
                OAdd(&patches, nm, data, size);
            }
            else if (!strcmp(top, "textures"))
            {
                // one patch, one texture of the same name
                OAdd(&patches, nm, data, size);
                {
                    char pn[8] = { 0 };

                    strncpy(pn, nm, 8);
                    PB_Put(&pnames, pn, 8);
                }
                {
                    char tn[8] = { 0 };

                    strncpy(tn, nm, 8);
                    PB_Put(&tex, tn, 8);
                    PB_Long(&tex, 0);
                    PB_Short(&tex, (short) RdU16(data));
                    PB_Short(&tex, (short) RdU16(data + 2));
                    PB_Long(&tex, 0);
                    PB_Short(&tex, 1);
                    PB_Short(&tex, 0);
                    PB_Short(&tex, 0);
                    PB_Short(&tex, numtex);
                    PB_Short(&tex, 1);
                    PB_Short(&tex, 0);
                }
                numtex++;
            }
            else
            {
                OAdd(&root, nm, data, size);
            }
            continue;
        }

        if (!strcmp(top, "sounds"))
        {
            if (size >= 4 && !memcmp(data, "RIFF", 4))
            {
                pbuf_t b = { 0 };

                if (WavToDoom(data, size, &b))
                {
                    free(data);
                    OAdd(&root, nm, b.data, b.size);
                    continue;
                }
            }
            if (size >= 8 && RdU16(data) == 3)
            {
                OAdd(&root, nm, data, size);    // already a Doom sound
            }
            else
            {
                skipped_snd++;                  // Ogg, FLAC, MP3...
                free(data);
            }
            continue;
        }

        // root, music/ and anything else: by name
        if (top[0] == 0 && !strncmp(nm, "MAPINFO", 7))
        {
            // ZDoom's MAPINFO is not Daniel DOOM's; UMAPINFO is.
        }
        OAdd(&root, nm, data, size);
    }

    // textures/: one texture per picture, added to the mod's own PNAMES
    // and TEXTURE2 (or TEXTURE1) when it has them, since the engine pairs
    // a WAD's texture list with that WAD's one PNAMES
    if (numtex > 0)
    {
        olump_t *opn = NULL, *otx = NULL;
        int oldpatches = 0, oldtex = 0, k;
        pbuf_t t = { 0 }, pn = { 0 };

        for (k = 0; k < root.n; k++)
        {
            if (!strcmp(root.l[k].name, "PNAMES") && root.l[k].size >= 4)
            {
                opn = &root.l[k];
            }
            if ((!strcmp(root.l[k].name, "TEXTURE2")
              || (otx == NULL && !strcmp(root.l[k].name, "TEXTURE1")))
             && root.l[k].size >= 4)
            {
                otx = &root.l[k];
            }
        }
        if (opn != NULL)
        {
            oldpatches = RdU32(opn->data);
        }
        if (otx != NULL)
        {
            oldtex = RdU32(otx->data);
        }

        // PNAMES: the old names, then ours
        PB_Long(&pn, oldpatches + numtex);
        if (opn != NULL)
        {
            PB_Put(&pn, opn->data + 4, oldpatches * 8);
        }
        PB_Put(&pn, pnames.data, pnames.size);

        // our entries name patch numbers from 0: move them past the old
        for (k = 0; k < numtex; k++)
        {
            byte *pi = tex.data + 32 * k + 26;
            const int v = RdU16(pi) + oldpatches;

            pi[0] = v;
            pi[1] = v >> 8;
        }

        // TEXTUREx: offsets, then the old entries, then ours
        PB_Long(&t, oldtex + numtex);
        {
            const int head = 4 + 4 * (oldtex + numtex);
            int oldsize = 0;

            if (otx != NULL)
            {
                const int body = 4 + 4 * oldtex;

                oldsize = otx->size - body;
                for (k = 0; k < oldtex; k++)
                {
                    PB_Long(&t, RdU32(otx->data + 4 + 4 * k) - body + head);
                }
            }
            for (k = 0; k < numtex; k++)
            {
                PB_Long(&t, head + oldsize + 32 * k);
            }
            if (otx != NULL)
            {
                PB_Put(&t, otx->data + 4 + 4 * oldtex, oldsize);
            }
            PB_Put(&t, tex.data, tex.size);
        }
        if (opn != NULL)
        {
            free(opn->data);
            opn->data = pn.data;
            opn->size = pn.size;
        }
        else
        {
            OAdd(&root, "PNAMES", pn.data, pn.size);
        }
        if (otx != NULL)
        {
            free(otx->data);
            otx->data = t.data;
            otx->size = t.size;
        }
        else
        {
            OAdd(&root, "TEXTURE2", t.data, t.size);
        }
        free(tex.data);
        free(pnames.data);
    }

    // write it
    f = M_fopen(out, "wb");
    if (f == NULL)
    {
        I_Error("Cannot write %s", out);
    }
    {
        pbuf_t dir = { 0 };
        int pos = 12, count = 0;
        olist_t *const lists[] = { &root, &maps, &patches, &sprites, &flats };
        static const char *const start[] = { NULL, NULL, "P_START", "S_START", "F_START" };
        static const char *const end[] = { NULL, NULL, "P_END", "S_END", "F_END" };
        int li, k;

        fwrite("PWAD\0\0\0\0\0\0\0\0", 1, 12, f);
        for (li = 0; li < 5; li++)
        {
            olist_t *o = lists[li];

            if (o->n == 0)
            {
                continue;
            }
            for (k = -1; k <= o->n; k++)
            {
                const char *name;
                char nm8[8] = { 0 };
                int size = 0;

                if (k == -1 || k == o->n)
                {
                    name = k == -1 ? start[li] : end[li];
                    if (name == NULL)
                    {
                        continue;
                    }
                }
                else
                {
                    name = o->l[k].name;
                    size = o->l[k].size;
                    if (size > 0)
                    {
                        fwrite(o->l[k].data, 1, size, f);
                    }
                    free(o->l[k].data);
                }
                strncpy(nm8, name, 8);
                PB_Long(&dir, pos);
                PB_Long(&dir, size);
                PB_Put(&dir, nm8, 8);
                pos += size;
                count++;
            }
            free(o->l);
        }
        fwrite(dir.data, 1, dir.size, f);
        fseek(f, 4, SEEK_SET);
        {
            byte h[8] = { count, count >> 8, count >> 16, count >> 24,
                          pos, pos >> 8, pos >> 16, pos >> 24 };

            fwrite(h, 1, 8, f);
        }
        free(dir.data);
        fclose(f);
        printf(" %s: converted to %s (%d lumps)\n", M_BaseName(pk3), out, count);
    }

    if (skipped_snd > 0)
    {
        printf(" %s: %d sounds are in formats only GZDoom-family engines "
               "play (Ogg, FLAC, MP3)\n", M_BaseName(pk3), skipped_snd);
    }
    if (skipped_pic > 0)
    {
        printf(" %s: %d pictures could not be read\n", M_BaseName(pk3),
               skipped_pic);
    }
    if (zdoom_only)
    {
        printf(" %s: this mod is written for GZDoom-family engines "
               "(DECORATE, ZScript or UDMF maps): Daniel DOOM loads its "
               "graphics, sounds and Doom-format maps only.  For all of it, "
               "set the launcher's Engine to UZDoom.\n", M_BaseName(pk3));
    }

    free(e);
    free(zip);
    free(rgbmap);
    rgbmap = NULL;
    return out;
}

boolean W_IsPk3(const char *path)
{
    const size_t n = strlen(path);

    return n > 4 && (!strcasecmp(path + n - 4, ".pk3")
                  || !strcasecmp(path + n - 4, ".zip")
                  || (n > 5 && !strcasecmp(path + n - 5, ".ipk3")));
}
