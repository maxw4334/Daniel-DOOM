//
// Daniel DOOM: PlayStation Doom support - disc reader and IWAD converter.
//
// File formats follow PsyDoom by Darragh Coy (GPLv3),
// https://github.com/BodbDearg/PsyDoom
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//

#include <ctype.h>
#ifdef _WIN32
#include "../../win32/win_opendir.h" // the opendir the Windows build links
#else
#include <dirent.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "doomtype.h"
#include "i_system.h"
#include "crispy.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"
#include "r_state.h"
#include "w_wad.h"
#include "z_zone.h"

#include "psx_conv.h"
#include "i_psxsnd.h"
#include "sounds.h"

// Bump when the converted output changes so old caches are rebuilt.
#define CONV_VERSION "DDPSX 12"

boolean psxmode = false;
psxmapinfo_t psxmaps[PSX_NUMMAPS + 1];
byte psxlights[256][3];
int psxsecretmap;
boolean psxcolored;

int PSX_Cluster(int map)
{
    if (map >= 1 && map <= PSX_NUMMAPS && psxmaps[map].cluster)
    {
        return psxmaps[map].cluster;
    }
    return (map <= 30 || (map >= 55 && map <= 57)) ? 1 : 2;
}

// The map after 'map': the secret exit goes to the line's tag.
int PSX_NextMap(int map, boolean secret)
{
    if (secret && psxsecretmap >= 1 && psxsecretmap <= PSX_NUMMAPS)
    {
        return psxsecretmap;
    }
    return map + 1;
}

// A finale follows the last regular map and each change of cluster.
boolean PSX_FinaleAfter(int map, int next)
{
    return map == PSX_NUMREGULAR || next > PSX_NUMMAPS
        || PSX_Cluster(map) != PSX_Cluster(next);
}

static const struct { const char *name; int music, cluster; } psx_mapnames[PSX_NUMMAPS] =
{
    { "Hangar", 1, 1 },             { "Plant", 2, 1 },
    { "Toxin Refinery", 3, 1 },     { "Command Control", 4, 1 },
    { "Phobos Lab", 5, 1 },         { "Central Processing", 6, 1 },
    { "Computer Station", 7, 1 },   { "Phobos Anomaly", 8, 1 },
    { "Deimos Anomaly", 11, 1 },    { "Containment Area", 9, 1 },
    { "Refinery", 15, 1 },          { "Deimos Lab", 10, 1 },
    { "Command Center", 19, 1 },    { "Halls of the Damned", 2, 1 },
    { "Spawning Vats", 1, 1 },      { "Hell Gate", 12, 1 },
    { "Hell Keep", 16, 1 },         { "Pandemonium", 17, 1 },
    { "House of Pain", 6, 1 },      { "Unholy Cathedral", 18, 1 },
    { "Mt. Erebus", 13, 1 },        { "Limbo", 14, 1 },
    { "Tower Of Babel", 3, 1 },     { "Hell Beneath", 20, 1 },
    { "Perfect Hatred", 11, 1 },    { "Sever The Wicked", 7, 1 },
    { "Unruly Evil", 4, 1 },        { "Unto The Cruel", 5, 1 },
    { "Twilight Descends", 10, 1 }, { "Threshold of Pain", 19, 1 },
    { "Entryway", 1, 2 },           { "Underhalls", 9, 2 },
    { "The Gantlet", 14, 2 },       { "The Focus", 12, 2 },
    { "The Waste Tunnels", 8, 2 },  { "The Crusher", 13, 2 },
    { "Dead Simple", 18, 2 },       { "Tricks And Traps", 20, 2 },
    { "The Pit", 15, 2 },           { "Refueling Base", 19, 2 },
    { "O of Destruction!", 11, 2 }, { "The Factory", 16, 2 },
    { "The Inmost Dens", 12, 2 },   { "Suburbs", 17, 2 },
    { "Tenements", 6, 2 },          { "The Courtyard", 5, 2 },
    { "The Citadel", 9, 2 },        { "Nirvana", 2, 2 },
    { "The Catacombs", 3, 2 },      { "Barrels of Fun", 1, 2 },
    { "Bloodfalls", 7, 2 },         { "The Abandoned Mines", 8, 2 },
    { "Monster Condo", 15, 2 },     { "Redemption Denied", 4, 2 },
    { "Fortress of Mystery", 17, 1 }, { "The Military Base", 18, 1 },
    { "The Marshes", 10, 1 },       { "The Mansion", 16, 2 },
    { "Club Doom", 13, 2 },
};

// Flat and texture animations (PsyDoom gBaseAnimDefs).  PSX tics run at
// 15 Hz: a tic mask of 3 advances every 4 PSX tics (about 9 Doom tics),
// a mask of 1 every 2 PSX tics (about 5 Doom tics).
static const struct { int istexture; const char *first, *last; int speed; } psx_anims[] =
{
    { 0, "BLOOD1",   "BLOOD3",   9 }, { 0, "BSLIME01", "BSLIME04", 9 },
    { 0, "CSLIME01", "CSLIME04", 9 }, { 0, "ENERG01",  "ENERG04",  9 },
    { 0, "LAVA01",   "LAVA04",   9 }, { 0, "WATER01",  "WATER04",  9 },
    { 0, "SLIME01",  "SLIME03",  9 }, { 1, "BFALL1",   "BFALL4",   9 },
    { 1, "ENERGY01", "ENERGY04", 9 }, { 1, "FIRE01",   "FIRE02",   9 },
    { 1, "FLAME01",  "FLAME03",  9 }, { 1, "LAVWAL01", "LAVWAL03", 9 },
    { 1, "SFALL1",   "SFALL4",   9 }, { 1, "SLIM01",   "SLIM04",   9 },
    { 1, "TVSNOW01", "TVSNOW03", 5 }, { 1, "WARN01",   "WARN02",   9 },
};

//
// Growable byte buffer
//

typedef struct
{
    byte *data;
    int size, cap;
} buf_t;

static void B_Put(buf_t *b, const void *p, int n)
{
    if (b->size + n > b->cap)
    {
        b->cap = (b->size + n) * 2 + 256;
        b->data = I_Realloc(b->data, b->cap);
    }
    memcpy(b->data + b->size, p, n);
    b->size += n;
}

static void B_Byte(buf_t *b, int v) { byte c = v; B_Put(b, &c, 1); }
static void B_Short(buf_t *b, int v) { byte c[2] = { v & 0xff, (v >> 8) & 0xff }; B_Put(b, c, 2); }
static void B_Long(buf_t *b, int v)
{
    byte c[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };
    B_Put(b, c, 4);
}

static int RdShort(const byte *p) { return (short) (p[0] | (p[1] << 8)); }
static int RdUShort(const byte *p) { return p[0] | (p[1] << 8); }
static int RdLong(const byte *p) { return (int) (p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned) p[3] << 24)); }

// Reads a whole file with malloc; returns NULL if it cannot.
static byte *ReadWhole(const char *path, int *len)
{
    FILE *f = M_fopen(path, "rb");
    byte *data;
    long size;

    if (f == NULL)
    {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc(size + 1);
    if (size < 0 || fread(data, 1, size, f) != (size_t) size)
    {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    data[size] = 0;
    *len = (int) size;
    return data;
}

static boolean IsDir(const char *path)
{
    DIR *d = opendir(path);

    if (d != NULL)
    {
        closedir(d);
        return true;
    }
    return false;
}

// Splits 'path' at '/': copies the next part into 'part'; returns the rest.
static const char *NextPart(const char *path, char *part, int size)
{
    int n = 0;

    while (*path == '/')
    {
        path++;
    }
    while (*path && *path != '/')
    {
        if (n < size - 1)
        {
            part[n++] = *path;
        }
        path++;
    }
    part[n] = '\0';
    return path;
}

//
// Source: a folder holding PSXDOOM/, or a disc image (.cue, .bin, .iso)
//

static char *src_dir;               // folder that holds PSXDOOM
static FILE *src_img;               // or an ISO 9660 image
static long img_secsize, img_dataoff;

// Finds 'name' in 'dir' ignoring case; returns a malloc'd full path.
static char *FindCase(const char *dir, const char *name)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *result = NULL;

    if (d == NULL)
    {
        return NULL;
    }
    while ((e = readdir(d)) != NULL)
    {
        if (!strcasecmp(e->d_name, name))
        {
            result = M_StringJoin(dir, DIR_SEPARATOR_S, e->d_name, NULL);
            break;
        }
    }
    closedir(d);
    return result;
}

// Resolves a '/'-separated relative path under 'dir', ignoring case.
static char *ResolvePath(const char *dir, const char *rel)
{
    char *cur = M_StringDuplicate(dir);
    char part[64];

    while (cur != NULL && *rel)
    {
        char *next;

        rel = NextPart(rel, part, sizeof(part));
        if (!part[0])
        {
            break;
        }
        next = FindCase(cur, part);
        free(cur);
        cur = next;
    }
    return cur;
}

static boolean ImgRead(long lba, byte *out, int count)
{
    int i;

    for (i = 0; i < count; i++)
    {
        if (fseek(src_img, (lba + i) * img_secsize + img_dataoff, SEEK_SET) != 0
         || fread(out + i * 2048, 1, 2048, src_img) != 2048)
        {
            return false;
        }
    }
    return true;
}

// Looks up 'rel' in the ISO 9660 file system; returns its extent and size.
static boolean IsoFind(const char *rel, long *lba, long *size)
{
    byte sec[2048], *dirbuf;
    long dlba, dsize;
    char part[64];
    boolean found = true;

    if (!ImgRead(16, sec, 1) || memcmp(sec + 1, "CD001", 5))
    {
        return false;
    }
    dlba = RdLong(sec + 156 + 2);
    dsize = RdLong(sec + 156 + 10);

    while (found && *rel)
    {
        int nsec = (dsize + 2047) / 2048, off = 0;

        rel = NextPart(rel, part, sizeof(part));
        if (!part[0])
        {
            break;
        }
        dirbuf = malloc(nsec * 2048);
        found = false;
        if (ImgRead(dlba, dirbuf, nsec))
        {
            while (off < dsize)
            {
                int len = dirbuf[off], nlen;
                char name[64];

                if (len == 0)
                {
                    off = (off / 2048 + 1) * 2048;
                    continue;
                }
                nlen = MIN(dirbuf[off + 32], 63);
                memcpy(name, dirbuf + off + 33, nlen);
                name[nlen] = '\0';
                if (strchr(name, ';'))
                {
                    *strchr(name, ';') = '\0';
                }
                if (!strcasecmp(name, part))
                {
                    dlba = RdLong(dirbuf + off + 2);
                    dsize = RdLong(dirbuf + off + 10);
                    found = true;
                    break;
                }
                off += len;
            }
        }
        free(dirbuf);
    }
    *lba = dlba;
    *size = dsize;
    return found;
}

// Reads PSXDOOM/<rel> from the source; NULL if missing.
static byte *SrcRead(const char *rel, int *size)
{
    char *full = M_StringJoin("PSXDOOM/", rel, NULL);
    byte *data = NULL;

    if (src_dir != NULL)
    {
        char *path = ResolvePath(src_dir, full);

        if (path != NULL)
        {
            data = ReadWhole(path, size);
            free(path);
        }
    }
    else
    {
        long lba, len;

        if (IsoFind(full, &lba, &len))
        {
            data = malloc((len + 2047) / 2048 * 2048);
            if (!ImgRead(lba, data, (len + 2047) / 2048))
            {
                free(data);
                data = NULL;
            }
            *size = len;
        }
    }
    free(full);
    return data;
}

static boolean SrcOpenImage(const char *path)
{
    byte head[16];
    static const byte sync[12] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };

    src_img = M_fopen(path, "rb");
    if (src_img == NULL)
    {
        return false;
    }
    if (fread(head, 1, 16, src_img) == 16 && !memcmp(head, sync, 12))
    {
        img_secsize = 2352;
        img_dataoff = head[15] == 2 ? 24 : 16;    // Mode 2 Form 1 or Mode 1
    }
    else
    {
        img_secsize = 2048;
        img_dataoff = 0;
    }
    return true;
}

// Opens a folder, .cue, .bin or .iso; false if it cannot.
static boolean SrcOpen(const char *src)
{
    static const char *subdirs[] = { "", "files", "disc", NULL };
    const char *ext = strrchr(src, '.');
    int i;

    if (IsDir(src))
    {
        for (i = 0; subdirs[i]; i++)
        {
            char *base = subdirs[i][0] ? ResolvePath(src, subdirs[i]) : M_StringDuplicate(src);
            char *wad = base ? ResolvePath(base, "PSXDOOM/ABIN/PSXDOOM.WAD") : NULL;

            if (wad != NULL)
            {
                free(wad);
                src_dir = base;
                return true;
            }
            free(base);
        }
        // A folder with the disc image in it
        {
            DIR *d = opendir(src);
            struct dirent *e;
            char *cue = NULL;

            while (d && (e = readdir(d)) != NULL)
            {
                const char *x = strrchr(e->d_name, '.');

                if (x && (!strcasecmp(x, ".cue") || !strcasecmp(x, ".iso")))
                {
                    cue = M_StringJoin(src, DIR_SEPARATOR_S, e->d_name, NULL);
                    break;
                }
            }
            if (d)
            {
                closedir(d);
            }
            if (cue != NULL)
            {
                const boolean ok = SrcOpen(cue);

                free(cue);
                return ok;
            }
        }
        return false;
    }

    if (ext && !strcasecmp(ext, ".cue"))
    {
        // The data track is the first FILE entry
        int len;
        char *text = (char *) ReadWhole(src, &len), *q1, *q2;

        if (text == NULL)
        {
            return false;
        }
        q1 = strstr(text, "FILE");
        q1 = q1 ? strchr(q1, '"') : NULL;
        q2 = q1 ? strchr(q1 + 1, '"') : NULL;
        if (q2 == NULL)
        {
            free(text);
            return false;
        }
        *q2 = '\0';
        {
            char *dir = M_DirName(src);
            char *bin = M_StringJoin(dir, DIR_SEPARATOR_S, q1 + 1, NULL);
            char *found = M_FileCaseExists(bin);
            boolean ok;

            if (found == NULL)
            {
                // the web build stores names with '_' for spaces
                char *u;

                for (u = bin + strlen(dir) + 1; *u != '\0'; u++)
                {
                    if (*u == ' ')
                    {
                        *u = '_';
                    }
                }
                found = M_FileCaseExists(bin);
            }
            ok = SrcOpenImage(found ? found : bin);

            free(dir);
            free(bin);
            free(text);
            return ok;
        }
    }

    return SrcOpenImage(src);
}

static void SrcClose(void)
{
    if (src_img)
    {
        fclose(src_img);
        src_img = NULL;
    }
    free(src_dir);
    src_dir = NULL;
}

//
// PSX WAD files: lump names with bit 7 of the first letter set are
// compressed with id's LZSS variant.
//

typedef struct
{
    char name[9];
    byte *data;
    int size;
} plump_t;

typedef struct
{
    plump_t *lumps;
    int numlumps;
} pwad_t;

static int Decompress(const byte *src, int srclen, byte *out, int outlen)
{
    int i = 0, o = 0, have = 0, id = 0;

    while (o < outlen && i < srclen)
    {
        if (have == 0)
        {
            id = src[i++];
            have = 8;
        }
        have--;
        if (id & 1)
        {
            int off, n, k;

            if (i + 1 >= srclen)
            {
                break;
            }
            off = ((src[i] << 4) | (src[i + 1] >> 4)) + 1;
            n = (src[i + 1] & 15) + 1;
            i += 2;
            if (n == 1)
            {
                break;
            }
            for (k = 0; k < n && o < outlen; k++, o++)
            {
                out[o] = o - off >= 0 ? out[o - off] : 0;
            }
        }
        else
        {
            out[o++] = src[i++];
        }
        id >>= 1;
    }
    return o;
}

static boolean PWadParse(byte *file, int len, pwad_t *w)
{
    int n, dir, i;

    if (len < 12 || (memcmp(file, "IWAD", 4) && memcmp(file, "PWAD", 4)))
    {
        return false;
    }
    n = RdLong(file + 4);
    dir = RdLong(file + 8);
    if (n < 0 || dir < 0 || dir + n * 16 > len)
    {
        return false;
    }
    w->numlumps = n;
    w->lumps = calloc(n, sizeof(plump_t));
    for (i = 0; i < n; i++)
    {
        const byte *e = file + dir + i * 16;
        int pos = RdLong(e), size = RdLong(e + 4);
        plump_t *l = &w->lumps[i];

        memcpy(l->name, e + 8, 8);
        l->name[0] &= 0x7f;
        l->size = size;
        l->data = malloc(size + 1);
        if (size > 0 && pos >= 0 && pos < len)
        {
            if (e[8] & 0x80)
            {
                Decompress(file + pos, len - pos, l->data, size);
            }
            else
            {
                memcpy(l->data, file + pos, MIN(size, len - pos));
            }
        }
    }
    return true;
}

static void PWadFree(pwad_t *w)
{
    int i;

    for (i = 0; i < w->numlumps; i++)
    {
        free(w->lumps[i].data);
    }
    free(w->lumps);
    w->lumps = NULL;
    w->numlumps = 0;
}

static plump_t *PWadFind(pwad_t *w, const char *name)
{
    int i;

    for (i = 0; i < w->numlumps; i++)
    {
        if (!strncasecmp(w->lumps[i].name, name, 8))
        {
            return &w->lumps[i];
        }
    }
    return NULL;
}

static int PWadIndex(pwad_t *w, const char *name)
{
    plump_t *l = PWadFind(w, name);
    return l ? (int) (l - w->lumps) : -1;
}

//
// Output WAD
//

typedef struct
{
    char name[9];
    byte *data;
    int size;
    boolean owned;
} olump_t;

static olump_t *out_lumps;
static int out_num, out_cap;

static void OutLump(const char *name, byte *data, int size, boolean owned)
{
    olump_t *l;

    if (out_num == out_cap)
    {
        out_cap = out_cap ? out_cap * 2 : 1024;
        out_lumps = I_Realloc(out_lumps, out_cap * sizeof(olump_t));
    }
    l = &out_lumps[out_num++];
    memset(l->name, 0, sizeof(l->name));
    M_StringCopy(l->name, name, sizeof(l->name));
    M_ForceUppercase(l->name);
    l->data = data;
    l->size = size;
    l->owned = owned;
}

static void OutBuf(const char *name, buf_t *b)
{
    OutLump(name, b->data, b->size, true);
    memset(b, 0, sizeof(*b));
}

// Writes to a temporary file first and renames it into place, so two
// copies of the game starting at once never leave a half-written WAD.
static boolean OutWrite(const char *path)
{
    buf_t dir = { 0 };
    char *tmp = malloc(strlen(path) + 24);
    FILE *f;
    int i, pos = 12;
    byte head[12];
    boolean ok;

    // a name of its own for each running copy
    sprintf(tmp, "%s.%08x.tmp", path,
            (unsigned) time(NULL) ^ (unsigned) (uintptr_t) &dir);
    f = M_fopen(tmp, "wb");
    if (f == NULL)
    {
        free(tmp);
        return false;
    }
    for (i = 0; i < out_num; i++)
    {
        char name[8] = { 0 };

        memcpy(name, out_lumps[i].name, strlen(out_lumps[i].name));
        B_Long(&dir, out_lumps[i].size ? pos : 0);
        B_Long(&dir, out_lumps[i].size);
        B_Put(&dir, name, 8);
        pos += out_lumps[i].size;
    }
    memcpy(head, "IWAD", 4);
    head[4] = out_num & 0xff; head[5] = (out_num >> 8) & 0xff;
    head[6] = (out_num >> 16) & 0xff; head[7] = 0;
    head[8] = pos & 0xff; head[9] = (pos >> 8) & 0xff;
    head[10] = (pos >> 16) & 0xff; head[11] = (pos >> 24) & 0xff;
    fwrite(head, 1, 12, f);
    for (i = 0; i < out_num; i++)
    {
        if (out_lumps[i].size)
        {
            fwrite(out_lumps[i].data, 1, out_lumps[i].size, f);
        }
    }
    fwrite(dir.data, 1, dir.size, f);
    free(dir.data);
    ok = fclose(f) == 0;
    if (ok)
    {
        M_remove(path);
        ok = M_rename(tmp, path) == 0;
    }
    if (!ok)
    {
        M_remove(tmp);
    }
    free(tmp);
    return ok;
}

static void OutFree(void)
{
    int i;

    for (i = 0; i < out_num; i++)
    {
        if (out_lumps[i].owned)
        {
            free(out_lumps[i].data);
        }
    }
    free(out_lumps);
    out_lumps = NULL;
    out_num = out_cap = 0;
}

//
// Graphics
//

static byte pal[14][256][3];
static byte firepal[256][3];    // palette 15, for the fire sky

static void ConvertPalette(const byte *psx, int size)
{
    int p, i;

    for (p = 0; p < 14; p++)
    {
        for (i = 0; i < 256; i++)
        {
            int v = (p * 256 + i) * 2 + 1 < size ? RdUShort(psx + (p * 256 + i) * 2) : 0;

            pal[p][i][0] = ((v & 31) * 255 + 15) / 31;
            pal[p][i][1] = (((v >> 5) & 31) * 255 + 15) / 31;
            pal[p][i][2] = (((v >> 10) & 31) * 255 + 15) / 31;
        }
    }
    for (i = 0; i < 256; i++)
    {
        int v = (15 * 256 + i) * 2 + 1 < size ? RdUShort(psx + (15 * 256 + i) * 2) : 0;

        firepal[i][0] = ((v & 31) * 255 + 15) / 31;
        firepal[i][1] = (((v >> 5) & 31) * 255 + 15) / 31;
        firepal[i][2] = (((v >> 10) & 31) * 255 + 15) / 31;
    }
}

static int NearestColor(int r, int g, int b)
{
    int i, best = 0, bestd = 1 << 30;

    for (i = 1; i < 256; i++)   // 0 is the transparent colour on the PSX
    {
        int dr = pal[0][i][0] - r, dg = pal[0][i][1] - g, db = pal[0][i][2] - b;
        int d = dr * dr * 3 + dg * dg * 4 + db * db * 2;

        if (d < bestd)
        {
            bestd = d;
            best = i;
        }
    }
    return best;
}

// PSX light can reach twice a texture's own brightness and full-bright
// things are drawn at 1.25x: row r (-PSX_OVERROWS..31) is 1.25 * (32-r)/32.
static void MakeColormap(buf_t *b)
{
    int l, i;

    for (l = -PSX_OVERROWS; l < 32; l++)
    {
        for (i = 0; i < 256; i++)
        {
            int k = 5 * (32 - l);   // brightness * 128

            B_Byte(b, NearestColor(MIN(255, pal[0][i][0] * k / 128),
                                   MIN(255, pal[0][i][1] * k / 128),
                                   MIN(255, pal[0][i][2] * k / 128)));
        }
    }
    // Invulnerability: inverted greyscale
    for (i = 0; i < 256; i++)
    {
        int grey = 255 - (pal[0][i][0] * 299 + pal[0][i][1] * 587 + pal[0][i][2] * 114) / 1000;

        B_Byte(b, NearestColor(grey, grey, grey));
    }
    for (i = 0; i < 256; i++)
    {
        B_Byte(b, 0);
    }
}

// Coloured light: a COLORMAP like the one above for each of the 256
// LIGHTS colours (entry 0 is white, as the PlayStation forces it), each
// channel scaled by the light's colour / 256.  Colours are matched
// through a 6-bit-per-channel table to keep the conversion quick.
static byte *MakeInverse(void)
{
    byte *inv = malloc(64 * 64 * 64);
    int r, g, bb;

    for (r = 0; r < 64; r++)
    {
        for (g = 0; g < 64; g++)
        {
            for (bb = 0; bb < 64; bb++)
            {
                inv[(r << 12) | (g << 6) | bb] = NearestColor(r * 4 + 2, g * 4 + 2, bb * 4 + 2);
            }
        }
    }
    return inv;
}

#define INV(r, g, b) inv[(((r) >> 2) << 12) | (((g) >> 2) << 6) | ((b) >> 2)]

// PSXBLEND: the PlayStation's four semi-transparency modes as
// translucency tables, indexed [background * 256 + foreground]:
// 50% average, additive, subtractive and additive at 25%.
static void MakeBlendTables(buf_t *b, const byte *inv)
{
    int m, d, s, c;

    for (m = 0; m < 4; m++)
    {
        for (d = 0; d < 256; d++)
        {
            for (s = 0; s < 256; s++)
            {
                int o[3];

                for (c = 0; c < 3; c++)
                {
                    const int bg = pal[0][d][c], fg = pal[0][s][c];

                    o[c] = m == 0 ? (bg + fg) / 2 :
                           m == 1 ? MIN(255, bg + fg) :
                           m == 2 ? MAX(0, bg - fg) : MIN(255, bg + fg / 4);
                }
                B_Byte(b, INV(o[0], o[1], o[2]));
            }
        }
    }
}

static void MakeColorColormaps(buf_t *b, const byte *lights, int size, buf_t *white,
                               const byte *inv)
{
    int c, l, i;

    for (c = 0; c < 256; c++)
    {
        int lr = 256, lg = 256, lb = 256;

        if (c > 0 && c * 4 + 2 < size)
        {
            lr = lights[c * 4];
            lg = lights[c * 4 + 1];
            lb = lights[c * 4 + 2];
        }
        if (c == 0 || (lr >= 255 && lg >= 255 && lb >= 255))
        {
            B_Put(b, white->data, white->size);
            continue;
        }
        for (l = -PSX_OVERROWS; l < 32; l++)
        {
            const int k = 5 * (32 - l);   // brightness * 128

            for (i = 0; i < 256; i++)
            {
                const int cr = MIN(255, pal[0][i][0] * k * lr / (128 * 256));
                const int cg = MIN(255, pal[0][i][1] * k * lg / (128 * 256));
                const int cb = MIN(255, pal[0][i][2] * k * lb / (128 * 256));

                B_Byte(b, INV(cr, cg, cb));
            }
        }
        // invulnerability and black rows stay uncoloured
        B_Put(b, white->data + (PSX_OVERROWS + 32) * 256, 2 * 256);
    }
}

// Builds a Doom patch from an 8-bit PSX image (index 0 is transparent).
static void MakePatch(buf_t *b, const byte *pix, int w, int h, int left, int top)
{
    buf_t cols = { 0 };
    int x, *ofs = malloc(w * sizeof(int));
    const int headsize = 8 + 4 * w;

    for (x = 0; x < w; x++)
    {
        int y = 0, lasttop = -1;

        ofs[x] = headsize + cols.size;
        while (y < h)
        {
            int start, len, td;

            while (y < h && pix[y * w + x] == 0)
            {
                y++;
            }
            if (y >= h)
            {
                break;
            }
            start = y;
            while (y < h && pix[y * w + x] != 0 && y - start < 128)
            {
                y++;
            }
            len = y - start;
            // Rows past 254 use the "tall patch" relative delta.
            td = (start <= 254 && start > lasttop) ? start : start - lasttop;
            if (td > 254 || (td != start && td > lasttop))
            {
                break;  // cannot encode (no PSX image is this tall)
            }
            B_Byte(&cols, td);
            B_Byte(&cols, len);
            B_Byte(&cols, 0);
            {
                int k;

                for (k = 0; k < len; k++)
                {
                    B_Byte(&cols, pix[(start + k) * w + x]);
                }
            }
            B_Byte(&cols, 0);
            lasttop = start;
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
    B_Put(b, cols.data, cols.size);
    free(cols.data);
    free(ofs);
}

// PSX image lumps: offX, offY, width, height, then 8-bit pixels.
static boolean PsxImage(const plump_t *l, int *w, int *h, int *ox, int *oy, const byte **pix)
{
    if (l->size < 8)
    {
        return false;
    }
    *ox = RdShort(l->data);
    *oy = RdShort(l->data + 2);
    *w = RdShort(l->data + 4);
    *h = RdShort(l->data + 6);
    *pix = l->data + 8;
    return *w > 0 && *h > 0 && 8 + *w * *h <= l->size;
}

//
// Maps
//

static void ConvertMap(int map, pwad_t *mw, buf_t *info)
{
    char name[9];
    plump_t *things = PWadFind(mw, "THINGS"), *lines = PWadFind(mw, "LINEDEFS");
    plump_t *sides = PWadFind(mw, "SIDEDEFS"), *verts = PWadFind(mw, "VERTEXES");
    plump_t *segs = PWadFind(mw, "SEGS"), *ssecs = PWadFind(mw, "SSECTORS");
    plump_t *nodes = PWadFind(mw, "NODES"), *secs = PWadFind(mw, "SECTORS");
    plump_t *reject = PWadFind(mw, "REJECT"), *bmap = PWadFind(mw, "BLOCKMAP");
    buf_t b = { 0 }, xnod = { 0 }, extra = { 0 };
    int i, n, numsecs, numlines, numthings, numverts, numss;
    char sky[9] = "SKY01";

    if (!things || !lines || !sides || !verts || !segs || !ssecs || !nodes || !secs || !reject || !bmap)
    {
        I_Error("PlayStation Doom: MAP%02d is incomplete", map);
    }
    M_snprintf(name, sizeof(name), "MAP%02d", map);
    OutLump(name, NULL, 0, false);

    // THINGS: same layout; keep the PC option bits.
    numthings = things->size / 10;
    for (i = 0; i < numthings; i++)
    {
        const byte *t = things->data + i * 10;

        B_Put(&b, t, 8);
        B_Short(&b, RdUShort(t + 8) & 0x1f);
    }
    OutBuf("THINGS", &b);

    // LINEDEFS: same layout; PSX-only flags move to PSXDATA.
    numlines = lines->size / 14;
    for (i = 0; i < numlines; i++)
    {
        const byte *l = lines->data + i * 14;

        B_Put(&b, l, 4);
        B_Short(&b, RdUShort(l + 4) & 0x1ff);
        B_Put(&b, l + 6, 8);
    }
    OutBuf("LINEDEFS", &b);

    OutLump("SIDEDEFS", sides->data, sides->size, false);

    // VERTEXES: whole units here; the exact values go in the XNOD nodes.
    numverts = verts->size / 8;
    for (i = 0; i < numverts; i++)
    {
        B_Short(&b, RdLong(verts->data + i * 8) >> 16);
        B_Short(&b, RdLong(verts->data + i * 8 + 4) >> 16);
    }
    OutBuf("VERTEXES", &b);

    OutLump("SEGS", NULL, 0, false);
    OutLump("SSECTORS", NULL, 0, false);

    // NODES as ZDoom XNOD: all vertices as new (fixed point) vertices.
    B_Put(&xnod, "XNOD", 4);
    B_Long(&xnod, 0);
    B_Long(&xnod, numverts);
    B_Put(&xnod, verts->data, numverts * 8);
    numss = ssecs->size / 4;
    B_Long(&xnod, numss);
    n = 0;
    for (i = 0; i < numss; i++)
    {
        B_Long(&xnod, RdUShort(ssecs->data + i * 4));
        n += RdUShort(ssecs->data + i * 4);
    }
    B_Long(&xnod, n);
    for (i = 0; i < numss; i++)
    {
        int cnt = RdUShort(ssecs->data + i * 4), first = RdUShort(ssecs->data + i * 4 + 2), k;

        for (k = 0; k < cnt; k++)
        {
            const byte *s = segs->data + (first + k) * 12;

            if ((first + k) * 12 + 12 > segs->size)
            {
                I_Error("PlayStation Doom: MAP%02d has a bad subsector", map);
            }
            B_Long(&xnod, RdUShort(s));
            B_Long(&xnod, RdUShort(s + 2));
            B_Short(&xnod, RdUShort(s + 6));
            B_Byte(&xnod, RdUShort(s + 8) ? 1 : 0);
        }
    }
    n = nodes->size / 28;
    B_Long(&xnod, n);
    for (i = 0; i < n; i++)
    {
        const byte *nd = nodes->data + i * 28;
        int k;

        B_Put(&xnod, nd, 24);
        for (k = 0; k < 2; k++)
        {
            int c = RdUShort(nd + 24 + k * 2);

            B_Long(&xnod, (c & 0x8000) ? (int) (0x80000000u | (c & 0x7fff)) : c);
        }
    }
    OutBuf("NODES", &xnod);

    // SECTORS: 28 -> 26 bytes; the light colour moves to PSXDATA.
    numsecs = secs->size / 28;
    for (i = 0; i < numsecs; i++)
    {
        const byte *s = secs->data + i * 28;
        char ceil[9] = { 0 };

        memcpy(ceil, s + 12, 8);
        B_Put(&b, s, 4);
        if (!strncasecmp((const char *) s + 4, "F_SKY", 5))
        {
            B_Put(&b, "F_SKY1\0\0", 8);
        }
        else
        {
            B_Put(&b, s + 4, 8);
        }
        if (!strncasecmp(ceil, "F_SKY", 5))
        {
            if (!strcmp(sky, "SKY01") || ceil[6] != '1')
            {
                M_snprintf(sky, sizeof(sky), "SKY0%c", ceil[6] ? ceil[6] : '1');
            }
            B_Put(&b, "F_SKY1\0\0", 8);
        }
        else
        {
            B_Put(&b, s + 12, 8);
        }
        B_Short(&b, s[20]);
        B_Short(&b, RdShort(s + 22));
        B_Short(&b, RdShort(s + 24));
    }
    OutBuf("SECTORS", &b);

    OutLump("REJECT", reject->data, reject->size, false);
    OutLump("BLOCKMAP", bmap->data, bmap->size, false);

    // PSXDATA: sector colours and flags, full line flags, full thing flags
    B_Put(&extra, "PXD1", 4);
    B_Long(&extra, numsecs);
    B_Long(&extra, numlines);
    B_Long(&extra, numthings);
    for (i = 0; i < numsecs; i++)
    {
        B_Byte(&extra, secs->data[i * 28 + 21]);
    }
    for (i = 0; i < numsecs; i++)
    {
        B_Byte(&extra, RdUShort(secs->data + i * 28 + 26) & 0xff);
    }
    for (i = 0; i < numlines; i++)
    {
        B_Short(&extra, RdUShort(lines->data + i * 14 + 4));
    }
    for (i = 0; i < numthings; i++)
    {
        B_Short(&extra, RdUShort(things->data + i * 10 + 8));
    }
    OutBuf("PSXDATA", &extra);

    // PSXINFO entry: name[32], sky[8], music, cluster
    {
        char nm[32] = { 0 }, sk[8] = { 0 };

        M_StringCopy(nm, psx_mapnames[map - 1].name, sizeof(nm));
        memcpy(sk, sky, strlen(sky));
        B_Put(info, nm, 32);
        B_Put(info, sk, 8);
        B_Short(info, psx_mapnames[map - 1].music);
        B_Short(info, psx_mapnames[map - 1].cluster);
    }
}

//
// DOOM2.WAD lumps that stay (menus, status bar, fonts, sounds, music)
//

static boolean IsMapLumpName(const char *n)
{
    static const char *names[] = { "THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES",
        "SEGS", "SSECTORS", "NODES", "SECTORS", "REJECT", "BLOCKMAP", "BEHAVIOR", NULL };
    int i;

    for (i = 0; names[i]; i++)
    {
        if (!strncasecmp(n, names[i], 8))
        {
            return true;
        }
    }
    return (n[0] == 'M' && n[1] == 'A' && n[2] == 'P' && isdigit(n[3]) && isdigit(n[4]) && !n[5]);
}

static char *CachePath(void)
{
    return M_StringJoin(configdir, "psxdoom-converted.wad", NULL);
}

// [Daniel DOOM] The PSXCONV stamp of a converted WAD, if it has one.
static boolean ReadStamp(const char *path, char *buf, int bufsize)
{
    FILE *f = M_fopen(path, "rb");
    byte head[12], e[16];
    boolean ok = false;
    int n, dir, i;

    if (f == NULL)
    {
        return false;
    }
    if (fread(head, 1, 12, f) == 12
     && (!memcmp(head, "IWAD", 4) || !memcmp(head, "PWAD", 4)))
    {
        n = RdLong(head + 4);
        dir = RdLong(head + 8);
        for (i = n - 1; i >= 0 && i >= n - 4; i--)
        {
            fseek(f, dir + i * 16, SEEK_SET);
            if (fread(e, 1, 16, f) == 16 && !strncmp((char *) e + 8, "PSXCONV", 8))
            {
                int size = RdLong(e + 4);

                memset(buf, 0, bufsize);
                fseek(f, RdLong(e), SEEK_SET);
                ok = size < bufsize && fread(buf, 1, size, f) == (size_t) size;
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

int PSX_ConvertedWad(const char *path)
{
    char buf[128];

    if (!ReadStamp(path, buf, sizeof(buf)))
    {
        return 0;
    }
    return strncmp(buf, CONV_VERSION " ", strlen(CONV_VERSION) + 1) ? 2 : 1;
}

static boolean CacheValid(const char *path, const char *stamp)
{
    FILE *f = M_fopen(path, "rb");
    byte head[12], e[16];
    boolean ok = false;
    int n, dir, i;

    if (f == NULL)
    {
        return false;
    }
    if (fread(head, 1, 12, f) == 12 && !memcmp(head, "IWAD", 4))
    {
        n = RdLong(head + 4);
        dir = RdLong(head + 8);
        for (i = n - 1; i >= 0 && i >= n - 4; i--)
        {
            fseek(f, dir + i * 16, SEEK_SET);
            if (fread(e, 1, 16, f) == 16 && !strncmp((char *) e + 8, "PSXCONV", 8))
            {
                char buf[128] = { 0 };
                int size = RdLong(e + 4);

                fseek(f, RdLong(e), SEEK_SET);
                if (size < (int) sizeof(buf) && fread(buf, 1, size, f) == (size_t) size)
                {
                    ok = !strcmp(buf, stamp);
                }
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

// Finds a lump in an IWAD file held in memory.
static const byte *IwadLump(const byte *file, const char *name, int *size)
{
    int n = RdLong(file + 4), dir = RdLong(file + 8), i;

    for (i = n - 1; i >= 0; i--)
    {
        const byte *e = file + dir + i * 16;

        if (!strncasecmp((const char *) e + 8, name, 8))
        {
            *size = RdLong(e + 4);
            return file + RdLong(e);
        }
    }
    return NULL;
}

// [Daniel DOOM] DOOM2.WAD, for lumps an older converted WAD lacks.
static char *psx_doom2_path;

void PSX_SetDoom2Path(const char *path)
{
    free(psx_doom2_path);
    psx_doom2_path = path != NULL ? M_StringDuplicate(path) : NULL;
}

const byte *PSX_Doom2Flat(const char *name)
{
    static byte flat[64 * 64];
    static char have[9];
    byte *file;
    const byte *lump;
    int len, size;

    if (!strcasecmp(have, name))
    {
        return flat;
    }
    if (psx_doom2_path == NULL
     || (file = ReadWhole(psx_doom2_path, &len)) == NULL)
    {
        return NULL;
    }
    lump = len >= 12 ? IwadLump(file, name, &size) : NULL;
    if (lump != NULL && size >= (int) sizeof(flat))
    {
        memcpy(flat, lump, sizeof(flat));
        M_StringCopy(have, name, sizeof(have));
    }
    free(file);
    return lump != NULL && have[0] ? flat : NULL;
}

// Draws a Doom patch into an 8-bit buffer at (x, y), scale 'k'.
static void BlitPatch(byte *dst, int dw, int dh, const byte *p, int size,
                      int x, int y, int k)
{
    int w = RdShort(p), c;

    for (c = 0; c < w; c++)
    {
        int ofs = RdLong(p + 8 + 4 * c), top = -1;

        while (ofs < size && p[ofs] != 0xff)
        {
            int delta = p[ofs], len = p[ofs + 1], r;

            top = (delta <= top) ? top + delta : delta;
            for (r = 0; r < len && ofs + 3 + r < size; r++)
            {
                int px = p[ofs + 3 + r], a, bb;

                for (a = 0; a < k; a++)
                {
                    for (bb = 0; bb < k; bb++)
                    {
                        const int xx = x + c * k + a, yy = y + (top + r) * k + bb;

                        if (xx >= 0 && xx < dw && yy >= 0 && yy < dh)
                        {
                            dst[yy * dw + xx] = px ? px : 1;
                        }
                    }
                }
            }
            ofs += len + 4;
        }
    }
}

// ---------------------------------------------------------------------
// The PlayStation's menus and screens
//
// Its big font, skull, slider and numbers live on the STATUS sheet (main
// palette); TITLE and the DOOM logo use the title palette (17) and are
// matched to the main one here.  The PlayStation's 256-pixel-wide screen
// has pixels 1.25 times as wide as the PC's, so text is widened by that
// much (its height kept, for the PC menu's 16-pixel rows) and whole
// pictures are scaled to 320x200.

static const struct { char c; short u, v, w, h; } psx_bigfont[] = {
    {'0',0,195,11,16}, {'1',12,195,11,16}, {'2',24,195,11,16},
    {'3',36,195,11,16}, {'4',48,195,11,16}, {'5',60,195,11,16},
    {'6',72,195,11,16}, {'7',84,195,11,16}, {'8',96,195,11,16},
    {'9',108,195,11,16}, {'-',232,195,11,16}, {'%',120,195,11,15},
    {'!',0,211,7,16}, {'.',8,211,7,16},
    {'A',16,211,15,16}, {'B',32,211,13,16}, {'C',46,211,12,16},
    {'D',60,211,13,16}, {'E',74,211,13,16}, {'F',88,211,13,16},
    {'G',102,211,13,16}, {'H',116,211,13,16}, {'I',130,211,6,16},
    {'J',136,211,12,16}, {'K',148,211,14,16}, {'L',162,211,13,16},
    {'M',176,211,15,16}, {'N',192,211,15,16}, {'O',208,211,13,16},
    {'P',222,211,13,16}, {'Q',236,211,13,16}, {'R',0,227,13,16},
    {'S',14,227,13,16}, {'T',28,227,14,16}, {'U',42,227,13,16},
    {'V',56,227,15,16}, {'W',72,227,15,16}, {'X',88,227,15,16},
    {'Y',104,227,13,16}, {'Z',118,227,13,16},
    {'a',132,230,13,13}, {'b',146,230,12,13}, {'c',158,230,11,13},
    {'d',170,230,11,13}, {'e',182,230,10,13}, {'f',192,230,11,13},
    {'g',204,230,11,13}, {'h',216,230,12,13}, {'i',228,230,5,13},
    {'j',234,230,10,13}, {'k',0,243,12,13}, {'l',12,243,9,13},
    {'m',22,243,13,13}, {'n',36,243,13,13}, {'o',50,243,11,13},
    {'p',62,243,11,13}, {'q',74,243,11,13}, {'r',86,243,11,13},
    {'s',98,243,12,13}, {'t',112,243,11,13}, {'u',124,243,11,13},
    {'v',136,243,13,13}, {'w',150,243,13,13}, {'x',164,243,13,13},
    {'y',178,243,13,13}, {'z',192,243,13,13},
};

static const byte *psx_sheet;   // STATUS's 256x256 pixels, or NULL

// NW x NH from W x H, nearest pixel.
static byte *ScalePix(const byte *src, int w, int h, int nw, int nh)
{
    byte *out = malloc(nw * nh);
    int x, y;

    for (y = 0; y < nh; y++)
    {
        for (x = 0; x < nw; x++)
        {
            out[y * nw + x] = src[(y * h / nh) * w + x * w / nw];
        }
    }
    return out;
}

// A copy of PIX in the main palette from PSX palette P of PLAYPAL;
// colour 0 stays see-through when KEEP0, else becomes its nearest colour.
static byte *RemapPix(const byte *pix, int n, const plump_t *playpal, int p,
                      boolean keep0)
{
    byte map[256];
    byte *out = malloc(n);
    int i;

    for (i = 0; i < 256; i++)
    {
        const int at = (p * 256 + i) * 2;
        const int v = at + 1 < playpal->size ? RdUShort(playpal->data + at) : 0;

        map[i] = NearestColor(((v & 31) * 255 + 15) / 31,
                              (((v >> 5) & 31) * 255 + 15) / 31,
                              (((v >> 10) & 31) * 255 + 15) / 31);
    }
    for (i = 0; i < n; i++)
    {
        out[i] = (keep0 && pix[i] == 0) ? 0 : map[pix[i]];
    }
    return out;
}

// A piece of the sheet, widened by 1.25.
static void SheetPatch(buf_t *b, int u, int v, int w, int h, int left, int top)
{
    byte *piece = malloc(w * h), *wide;
    const int nw = (w * 5 + 2) / 4;
    int y;

    for (y = 0; y < h; y++)
    {
        memcpy(piece + y * w, psx_sheet + (v + y) * 256 + u, w);
    }
    wide = ScalePix(piece, w, h, nw, h);
    MakePatch(b, wide, nw, h, left, top);
    free(wide);
    free(piece);
}

// TEXT in the big font, widened by 1.25 and, if MAXW > 0, narrowed to fit.
static void BigText(buf_t *b, const char *text, int maxw)
{
    int w = 0, x = 0, i, k, y, nw;
    byte *pix, *wide;

    for (i = 0; text[i]; i++)
    {
        for (k = 0; k < (int) arrlen(psx_bigfont); k++)
        {
            if (psx_bigfont[k].c == text[i])
            {
                break;
            }
        }
        w += k < (int) arrlen(psx_bigfont) ? psx_bigfont[k].w : 6;
    }
    w = MAX(w, 1);
    pix = calloc(w * 16, 1);
    for (i = 0; text[i]; i++)
    {
        for (k = 0; k < (int) arrlen(psx_bigfont); k++)
        {
            if (psx_bigfont[k].c == text[i])
            {
                break;
            }
        }
        if (k == (int) arrlen(psx_bigfont))
        {
            x += 6;
            continue;
        }
        {
            const int gy = islower((unsigned char) text[i]) ? 3 : 0;

            for (y = 0; y < psx_bigfont[k].h && gy + y < 16; y++)
            {
                memcpy(pix + (gy + y) * w + x,
                       psx_sheet + (psx_bigfont[k].v + y) * 256 + psx_bigfont[k].u,
                       psx_bigfont[k].w);
            }
        }
        x += psx_bigfont[k].w;
    }
    nw = (w * 5 + 2) / 4;
    if (maxw > 0 && nw > maxw)
    {
        nw = maxw;
    }
    wide = ScalePix(pix, w, 16, nw, 16);
    MakePatch(b, wide, nw, 16, 0, 0);
    free(wide);
    free(pix);
}

static void AddPsxUI(pwad_t *psx)
{
    static const char *const text[][2] = {
        { "M_NGAME", "New Game" },      { "M_NEWG", "New Game" },
        { "M_OPTION", "Options" },      { "M_OPTTTL", "Options" },
        { "M_LOADG", "Load Game" },     { "M_LGTTL", "Load Game" },
        { "M_SAVEG", "Save Game" },     { "M_SGTTL", "Save Game" },
        { "M_QUITG", "Quit Game" },     { "M_ENDGAM", "Main Menu" },
        { "M_RDTHIS", "Read This!" },   { "M_MESSG", "Messages" },
        { "M_DETAIL", "Detail" },       { "M_SCRNSZ", "Screen Size" },
        { "M_MSENS", "Mouse Speed" },   { "M_SVOL", "Sound Volume" },
        { "M_SFXVOL", "Sound Volume" }, { "M_MUSVOL", "Music Volume" },
        { "M_MSGON", "On" },            { "M_MSGOFF", "Off" },
        { "M_GDHIGH", "High" },         { "M_GDLOW", "Low" },
        { "M_CRISPY", "Crispness" },    { "M_SKILL", "Difficulty" },
        { "M_JKILL", "I am a Wimp" },   { "M_ROUGH", "Not Too Rough" },
        { "M_HURT", "Hurt Me Plenty" }, { "M_ULTRA", "Ultra Violence" },
        { "M_NMARE", "Nightmare!" },
        { "WIOSTK", "Kills" },          { "WIOSTI", "Items" },
        { "WIOSTS", "Secrets" },        { "WISCRT2", "Secrets" },
        { "WIF", "Finished" },          { "WIENTER", "Entering" },
        { "WITIME", "Time" },           { "WIPAR", "Par" },
        { "WIMSTT", "Total" },          { "WISUCKS", "Sucks" },
        { "WIFRGS", "Frags" },
    };
    const plump_t *playpal = PWadFind(psx, "PLAYPAL");
    const plump_t *l;
    buf_t b = { 0 };
    int i, w, h, ox, oy;
    const byte *pix;

    l = PWadFind(psx, "STATUS");
    if (l == NULL || playpal == NULL || !PsxImage(l, &w, &h, &ox, &oy, &pix)
     || w != 256 || h != 256)
    {
        return;
    }
    psx_sheet = pix;

    for (i = 0; i < (int) arrlen(text); i++)
    {
        // "Messages" ends before its value at x + 120
        BigText(&b, text[i][1], !strcmp(text[i][0], "M_MESSG") ? 106 : 0);
        OutBuf(text[i][0], &b);
    }
    for (i = 0; i < 10; i++)
    {
        char nm[9];

        M_snprintf(nm, sizeof(nm), "WINUM%d", i);
        SheetPatch(&b, 12 * i, 195, 11, 16, 0, 0);
        OutBuf(nm, &b);
    }
    SheetPatch(&b, 120, 195, 11, 15, 0, 0);
    OutBuf("WIPCNT", &b);
    SheetPatch(&b, 232, 195, 11, 16, 0, 0);
    OutBuf("WIMINUS", &b);

    // the skull, a little left of where the PC puts its own
    SheetPatch(&b, 132, 192, 16, 18, 2, 1);
    OutBuf("M_SKULL1", &b);
    SheetPatch(&b, 148, 192, 16, 18, 2, 1);
    OutBuf("M_SKULL2", &b);

    // the slider: the track's ends and a middle cell, and the knob
    SheetPatch(&b, 0, 184, 7, 11, 0, 0);
    OutBuf("M_THERML", &b);
    SheetPatch(&b, 50, 184, 7, 11, 0, 0);
    OutBuf("M_THERMM", &b);
    SheetPatch(&b, 101, 184, 7, 11, 0, 0);
    OutBuf("M_THERMR", &b);
    SheetPatch(&b, 108, 184, 6, 11, 0, 0);
    OutBuf("M_THERMO", &b);

    // pictures
    if ((l = PWadFind(psx, "PAUSE")) != NULL && PsxImage(l, &w, &h, &ox, &oy, &pix))
    {
        byte *wide = ScalePix(pix, w, h, (w * 5 + 2) / 4, h);

        MakePatch(&b, wide, (w * 5 + 2) / 4, h, 0, 0);
        OutBuf("M_PAUSE", &b);
        free(wide);
    }
    if ((l = PWadFind(psx, "DOOM")) != NULL && PsxImage(l, &w, &h, &ox, &oy, &pix))
    {
        byte *mapped = RemapPix(pix, w * h, playpal, 17, true);
        const int nw = (w * 5 + 2) / 4, nh = h * 5 / 6;
        byte *big = ScalePix(mapped, w, h, nw, nh);

        // centred where the PC menu draws its logo (x 94)
        MakePatch(&b, big, nw, nh, 94 - (320 - nw) / 2, 0);
        OutBuf("M_DOOM", &b);
        free(big);
        free(mapped);
    }
    if ((l = PWadFind(psx, "TITLE")) != NULL && PsxImage(l, &w, &h, &ox, &oy, &pix))
    {
        byte *mapped = RemapPix(pix, w * h, playpal, 17, false);
        byte *big = ScalePix(mapped, w, h, 320, 200);

        MakePatch(&b, big, 320, 200, 0, 0);
        OutBuf("TITLEPIC", &b);
        free(big);
        free(mapped);
    }
    if ((l = PWadFind(psx, "BACK")) != NULL && PsxImage(l, &w, &h, &ox, &oy, &pix))
    {
        byte *mapped = RemapPix(pix, w * h, playpal, 0, false);
        byte *big = ScalePix(mapped, w, h, 320, 200);

        MakePatch(&b, big, 320, 200, 0, 0);
        OutBuf("PSXBACK", &b);
        free(big);
        free(mapped);
    }
    free(b.data);
}

// Intermission title graphics (WIPSXnn) drawn from DOOM2.WAD's small
// font at twice its size, standing in for Doom II's CWILVnn graphics.
static void MakeNameGraphic(buf_t *b, const byte *d2file, const char *text)
{
    int w = 0, h = 0, x = 0, i;
    byte *pix;

    for (i = 0; text[i]; i++)
    {
        char nm[9];
        int size;
        const byte *g;
        const int c = toupper((unsigned char) text[i]);

        M_snprintf(nm, sizeof(nm), "STCFN%03d", c);
        g = (c == ' ') ? NULL : IwadLump(d2file, nm, &size);
        w += g ? (RdShort(g) + 1) * 2 : 8;
        if (g && RdShort(g + 2) * 2 > h)
        {
            h = RdShort(g + 2) * 2;
        }
    }
    w = MAX(w, 2);
    h = MAX(h, 2);
    pix = calloc(w * h, 1);
    for (i = 0; text[i]; i++)
    {
        char nm[9];
        int size;
        const byte *g;
        const int c = toupper((unsigned char) text[i]);

        M_snprintf(nm, sizeof(nm), "STCFN%03d", c);
        g = (c == ' ') ? NULL : IwadLump(d2file, nm, &size);
        if (g)
        {
            BlitPatch(pix, w, h, g, size, x, 0, 2);
            x += (RdShort(g) + 1) * 2;
        }
        else
        {
            x += 8;
        }
    }
    MakePatch(b, pix, w, h, 0, 0);
    free(pix);
}

// True if SRC holds PlayStation Doom's data.
static boolean ProbeSource(const char *src)
{
    boolean ok = false;

    if (SrcOpen(src))
    {
        int len;
        byte *wad = SrcRead("ABIN/PSXDOOM.WAD", &len);

        ok = wad != NULL && len > 12;
        free(wad);
    }
    SrcClose();
    return ok;
}

char *PSX_FindDisc(void)
{
    const char *roots[3];
    int i, k;

    roots[0] = exedir;
    roots[1] = configdir;
    roots[2] = NULL;
    for (i = 0; roots[i] != NULL; i++)
    {
        static const char *subs[] = { "psx", "PSX", "psxdoom", "iwads/psx", "iwads", NULL };

        for (k = 0; subs[k] != NULL; k++)
        {
            // one separator exactly: Windows does not tidy long paths
            const size_t n = strlen(roots[i]);
            const boolean sep = n > 0 && (roots[i][n - 1] == '/'
                                       || roots[i][n - 1] == '\\');
            char *dir = M_StringJoin(roots[i], sep ? "" : DIR_SEPARATOR_S,
                                     subs[k], NULL);
            char *c;

            for (c = dir + n; *c; c++)
            {
                if (*c == '/')
                {
                    *c = DIR_SEPARATOR;
                }
            }
            if (IsDir(dir) && ProbeSource(dir))
            {
                return dir;
            }
            free(dir);
        }
    }
    return NULL;
}

//
// Sound: the disc's sound effects rendered to WAV lumps, and its music
// kept for the PlayStation music player (i_psxmusic.c).
//

// The PlayStation's sound effect sequences, in order from sequence 1;
// NULL where Doom has no sound of that name.
static const char *psx_sfxnames[] =
{
    "sgcock", "punch", "itmbk", NULL /* firsht2 */, "barexp", "firxpl",
    "pistol", "shotgn", "plasma", "bfg", "sawup", "sawidl", "sawful",
    "sawhit", "rlaunc", "rxplod", "pstart", "pstop", "doropn", "dorcls",
    "stnmov", "swtchn", "swtchx", "itemup", "wpnup", "oof", "telept",
    "noway", "dshtgn", "dbopn", "dbload", "dbcls", "plpain", "pldeth",
    "slop", "posit1", "posit2", "posit3", "podth1", "podth2", "podth3",
    "posact", "popain", "dmpain", "dmact", "claw", "bgsit1", "bgsit2",
    "bgdth1", "bgdth2", "bgact", "sgtsit", "sgtatk", "sgtdth", "brssit",
    "brsdth", "cacsit", "cacdth", "sklatk", "skldth", "kntsit", "kntdth",
    "pesit", "pepain", "pedth", "bspsit", "bspdth", "bspact", "bspwlk",
    "manatk", "mansit", "mnpain", "mandth", "firsht", "skesit", "skedth",
    "skeact", "skeatk", "skeswg", "skepch", "cybsit", "cybdth", "hoof",
    "metal", "spisit", "spidth", "bdopn", "bdcls", "getpow", "vilsit",
    "vipain", "vildth", "vilact", "vilatk", "flamst", "flame", "sssit",
    "ssdth", "keenpn", "keendt", "bossit", "bospit", "bospn", "bosdth",
    "boscub",
};

// Each level's reverb (SPU mode, depth), as the PlayStation sets it.
static const byte psx_revmode[PSX_NUMMAPS] =
{
    6, 6, 3, 5, 2, 5, 4, 3, 5, 4, 3, 6, 4, 5, 5, 5, 6, 5, 5, 6,
    5, 5, 3, 4, 5, 3, 5, 2, 6, 5, 6, 4, 5, 5, 3, 6, 6, 4, 3, 5,
    5, 5, 5, 4, 5, 4, 4, 5, 3, 4, 4, 3, 3, 5, 5, 6, 6, 6, 6,
};
static const unsigned short psx_revdepth[PSX_NUMMAPS] =
{
    0x0fff, 0x0fff, 0x27ff, 0x17ff, 0x23ff, 0x1fff, 0x26ff, 0x2dff, 0x1fff, 0x2fff,
    0x27ff, 0x0fff, 0x2fff, 0x1fff, 0x1fff, 0x1fff, 0x0fff, 0x1fff, 0x1fff, 0x0fff,
    0x1fff, 0x1fff, 0x27ff, 0x2fff, 0x1fff, 0x27ff, 0x17ff, 0x23ff, 0x0fff, 0x1fff,
    0x0fff, 0x2fff, 0x1fff, 0x1fff, 0x2dff, 0x0fff, 0x0fff, 0x2fff, 0x27ff, 0x1fff,
    0x1fff, 0x1fff, 0x1fff, 0x2fff, 0x1fff, 0x2fff, 0x2fff, 0x1fff, 0x27ff, 0x2fff,
    0x26ff, 0x2dff, 0x27ff, 0x17ff, 0x1fff, 0x0fff, 0x0fff, 0x0fff, 0x0fff,
};

#define PSX_MUSIC_TRACKS 20

static void AddPsxSound(void)
{
    byte *wmd, *lcd;
    int wmdlen, len, i, m, peak = 1;
    psxsnd_t *snd;
    int16_t *pcm[arrlen(psx_sfxnames)];
    int pcmlen[arrlen(psx_sfxnames)];
    buf_t b = { 0 };

    wmd = SrcRead("MUSIC/DOOMSND.WMD", &wmdlen);
    if (wmd == NULL || (snd = PSXSND_Load(wmd, wmdlen)) == NULL)
    {
        free(wmd);
        return;
    }

    // Sound effects: the common samples, then each level's monsters.
    lcd = SrcRead("MUSIC/DOOMSFX.LCD", &len);
    if (lcd != NULL)
    {
        PSXSND_AddLCD(snd, lcd, len);
        free(lcd);
    }
    for (m = 1; m <= 60; m++)
    {
        char rel[32];

        M_snprintf(rel, sizeof(rel), "SNDMAPS%d/MAP%02d.LCD", (m - 1) / 20 + 1, m);
        lcd = SrcRead(rel, &len);
        if (lcd != NULL)
        {
            PSXSND_AddLCD(snd, lcd, len);
            free(lcd);
        }
    }
    for (i = 0; i < arrlen(psx_sfxnames); i++)
    {
        int k;

        pcm[i] = psx_sfxnames[i] ? PSXSND_RenderSfx(snd, i + 1, &pcmlen[i]) : NULL;
        for (k = 0; pcm[i] && k < pcmlen[i]; k++)
        {
            int v = abs(pcm[i][k]);

            peak = v > peak ? v : peak;
        }
    }
    // One gain for all, so they keep the PlayStation's balance.
    for (i = 0; i < arrlen(psx_sfxnames); i++)
    {
        char name[9];
        int k, size;

        if (pcm[i] == NULL)
        {
            continue;
        }
        size = pcmlen[i] * 2;
        B_Put(&b, "RIFF", 4);
        B_Long(&b, 36 + size);
        B_Put(&b, "WAVEfmt ", 8);
        B_Long(&b, 16);
        B_Short(&b, 1);
        B_Short(&b, 1);
        B_Long(&b, 44100);
        B_Long(&b, 44100 * 2);
        B_Short(&b, 2);
        B_Short(&b, 16);
        B_Put(&b, "data", 4);
        B_Long(&b, size);
        for (k = 0; k < pcmlen[i]; k++)
        {
            B_Short(&b, (int16_t) ((int) pcm[i][k] * 29000 / peak));
        }
        free(pcm[i]);
        M_snprintf(name, sizeof(name), "DS%s", psx_sfxnames[i]);
        OutBuf(name, &b);
    }
    PSXSND_Free(snd);

    // Music: the module, and for each track its sequence number and
    // samples, under the Doom II music name the level asks for.
    OutLump("PSXWMD", wmd, wmdlen, true);
    for (i = 1; i <= PSX_MUSIC_TRACKS; i++)
    {
        char rel[32], name[9];

        M_snprintf(rel, sizeof(rel), "MUSIC/MUSLEV%d.LCD", i);
        lcd = SrcRead(rel, &len);
        if (lcd == NULL)
        {
            continue;
        }
        B_Put(&b, "PSXMUSIC", 8);
        B_Short(&b, 89 + i);
        B_Short(&b, i);
        B_Put(&b, lcd, len);
        free(lcd);
        M_snprintf(name, sizeof(name), "D_%s", S_music[mus_runnin + i - 1].name);
        OutBuf(name, &b);
    }

    // Each level's reverb.
    for (m = 0; m < PSX_NUMMAPS; m++)
    {
        B_Short(&b, psx_revmode[m]);
        B_Short(&b, psx_revdepth[m]);
    }
    OutBuf("PSXREVRB", &b);
}

// The CD-audio slots: the track to play, then the one to loop after it
// (finales go on to the credits music).  The audio itself stays on the
// disc and is streamed from its track files.

static void AddCDSlots(void)
{
    static const struct { const char *name; int track, next; } cd[] =
    {
        { "D_CDTTL",  2, 0 },
        { "D_CDMENU", 3, 3 },
        { "D_CDDEMO", 4, 4 },
        { "D_CDINT",  5, 5 },
        { "D_CDCLUB", 6, 6 },
        { "D_CDFIN1", 7, 4 },
        { "D_CDFIN2", 8, 4 },
    };
    buf_t b = { 0 };
    int i;

    for (i = 0; i < (int) arrlen(cd); i++)
    {
        B_Put(&b, "PSXCDTRK", 8);
        B_Short(&b, cd[i].track);
        B_Short(&b, cd[i].next);
        OutBuf(cd[i].name, &b);
    }
}

char *PSX_PrepareIWAD(const char *src, const char *doom2)
{
    char *path = CachePath();
    char stamp[96];
    byte *d2file, *psxfile;
    int d2len, psxlen, i, n, map;
    pwad_t psx = { 0 };
    plump_t *l;
    buf_t b = { 0 }, info = { 0 }, tex = { 0 }, pnames = { 0 };
    int tstart, tend, sstart, send, fstart, fend;
    boolean in_flats = false, in_patches = false, in_sprites = false;
    char (*sprnames)[5];
    int numspr = 0;

    if (!SrcOpen(src))
    {
        I_Error("PlayStation Doom: no PlayStation Doom disc (PSXDOOM folder, "
                ".cue, .bin or .iso) at %s", src);
    }
    psxfile = SrcRead("ABIN/PSXDOOM.WAD", &psxlen);
    if (psxfile == NULL)
    {
        I_Error("PlayStation Doom: PSXDOOM/ABIN/PSXDOOM.WAD not found in %s", src);
    }
    {
        FILE *f = M_fopen(doom2, "rb");

        if (f == NULL)
        {
            I_Error("PlayStation Doom: cannot open %s", doom2);
        }
        d2len = M_FileLength(f);
        fclose(f);
    }
    M_snprintf(stamp, sizeof(stamp), "%s %d %d", CONV_VERSION, psxlen, d2len);
    if (CacheValid(path, stamp))
    {
        free(psxfile);
        SrcClose();
        return path;
    }

    printf("PlayStation Doom: converting the disc data (first run only)...\n");
    if (!PWadParse(psxfile, psxlen, &psx))
    {
        I_Error("PlayStation Doom: PSXDOOM.WAD is not readable");
    }
    free(psxfile);

    d2file = ReadWhole(doom2, &d2len);
    if (d2file == NULL || d2len < 12 || memcmp(d2file, "IWAD", 4))
    {
        I_Error("PlayStation Doom: %s is not an IWAD", doom2);
    }

    // Palette and colormap
    l = PWadFind(&psx, "PLAYPAL");
    if (l == NULL)
    {
        I_Error("PlayStation Doom: no palette in PSXDOOM.WAD");
    }
    ConvertPalette(l->data, l->size);
    B_Put(&b, pal, sizeof(pal));
    OutBuf("PLAYPAL", &b);
    MakeColormap(&b);
    {
        // the coloured sets, built from the same white one
        buf_t white = { 0 }, cm = { 0 };
        byte *inv = MakeInverse();

        B_Put(&white, b.data, b.size);
        OutBuf("COLORMAP", &b);

        l = PWadFind(&psx, "LIGHTS");
        if (l != NULL)
        {
            MakeColorColormaps(&cm, l->data, l->size, &white, inv);
            OutBuf("PSXCMAPS", &cm);
        }
        MakeBlendTables(&cm, inv);
        OutBuf("PSXBLEND", &cm);
        free(inv);
        free(white.data);
    }

    // Sprite names the PSX data replaces
    sstart = PWadIndex(&psx, "S_START");
    send = PWadIndex(&psx, "S_END");
    sprnames = malloc((send - sstart + 1) * sizeof(*sprnames));
    for (i = sstart + 1; i < send; i++)
    {
        int k;

        for (k = 0; k < numspr; k++)
        {
            if (!strncasecmp(sprnames[k], psx.lumps[i].name, 4))
            {
                break;
            }
        }
        if (k == numspr)
        {
            M_StringCopy(sprnames[numspr++], psx.lumps[i].name, 5);
        }
    }

    // Copy what DOOM2.WAD contributes
    n = RdLong(d2file + 4);
    {
        int dir = RdLong(d2file + 8);

        for (i = 0; i < n; i++)
        {
            const byte *e = d2file + dir + i * 16;
            char nm[9] = { 0 };
            int pos = RdLong(e), size = RdLong(e + 4);

            memcpy(nm, e + 8, 8);
            M_ForceUppercase(nm);

            if (!strcmp(nm, "F_START") || !strcmp(nm, "FF_START")) { in_flats = true; continue; }
            if (!strcmp(nm, "F_END") || !strcmp(nm, "FF_END")) { in_flats = false; continue; }
            if (!strcmp(nm, "P_START") || !strcmp(nm, "PP_START")) { in_patches = true; continue; }
            if (!strcmp(nm, "P_END") || !strcmp(nm, "PP_END")) { in_patches = false; continue; }
            if (in_flats && !strcmp(nm, "GRNROCK"))
            {
                // the border and widescreen status bar background
                OutLump(nm, d2file + pos, size, false);
                continue;
            }
            if (in_flats || in_patches)
            {
                continue;
            }
            if (!strcmp(nm, "S_START")) { in_sprites = true; OutLump(nm, NULL, 0, false); continue; }
            if (!strcmp(nm, "S_END"))
            {
                // PSX sprites go at the end of the sprite block
                int j;

                for (j = sstart + 1; j < send; j++)
                {
                    int w, h, ox, oy;
                    const byte *pix;

                    if (PsxImage(&psx.lumps[j], &w, &h, &ox, &oy, &pix))
                    {
                        MakePatch(&b, pix, w, h, ox, oy);
                        OutBuf(psx.lumps[j].name, &b);
                    }
                }
                in_sprites = false;
                OutLump(nm, NULL, 0, false);
                continue;
            }
            if (in_sprites)
            {
                int k;

                for (k = 0; k < numspr; k++)
                {
                    if (!strncmp(sprnames[k], nm, 4))
                    {
                        break;
                    }
                }
                if (k < numspr)
                {
                    continue;
                }
            }
            if (!strcmp(nm, "PLAYPAL") || !strcmp(nm, "COLORMAP") || !strcmp(nm, "TEXTURE1")
             || !strcmp(nm, "TEXTURE2") || !strcmp(nm, "PNAMES") || !strncmp(nm, "DEMO", 4)
             || !strcmp(nm, "ANIMATED") || !strcmp(nm, "SWITCHES") || IsMapLumpName(nm))
            {
                continue;
            }
            if (pos < 0 || pos + size > d2len)
            {
                continue;
            }
            OutLump(nm, d2file + pos, size, false);
        }
    }
    free(sprnames);

    // Wall textures: one patch each
    tstart = PWadIndex(&psx, "T_START");
    tend = PWadIndex(&psx, "T_END");
    if (tstart < 0 || tend < 0)
    {
        I_Error("PlayStation Doom: no textures in PSXDOOM.WAD");
    }
    OutLump("P_START", NULL, 0, false);
    {
        int count = 0, k;
        buf_t entries = { 0 };
        int *offsets;
        static const char *aliases[][2] = {
            { "SKY1", "SKY01" }, { "SKY2", "SKY02" }, { "SKY3", "SKY04" }, { "SKY4", "SKY07" } };
        int numtex = tend - tstart - 1;

        offsets = malloc((numtex + 8) * sizeof(int));
        B_Long(&pnames, 0);

        // Entry 0 is never drawn in Doom: add a dummy first.
        for (k = -1; k < numtex + (int) arrlen(aliases); k++)
        {
            const plump_t *t;
            const char *tname;
            int w, h, ox, oy, patch;
            const byte *pix;
            char nm[8] = { 0 };

            if (k < 0)
            {
                t = &psx.lumps[tstart + 1];
                tname = "AASHITTY";
            }
            else if (k < numtex)
            {
                t = &psx.lumps[tstart + 1 + k];
                tname = t->name;
            }
            else
            {
                int idx = PWadIndex(&psx, aliases[k - numtex][1]);

                if (idx < 0)
                {
                    continue;
                }
                t = &psx.lumps[idx];
                tname = aliases[k - numtex][0];
            }
            if (!PsxImage(t, &w, &h, &ox, &oy, &pix))
            {
                continue;
            }

            // The patch (shared by an alias and its original)
            patch = count;
            {
                char pn[9];

                M_snprintf(pn, sizeof(pn), "PXT%05d", count);
                MakePatch(&b, pix, w, h, 0, 0);
                OutBuf(pn, &b);
                memset(nm, 0, 8);
                memcpy(nm, pn, strlen(pn));
                B_Put(&pnames, nm, 8);
            }

            offsets[count] = entries.size;
            memset(nm, 0, 8);
            memcpy(nm, tname, MIN(strlen(tname), 8));
            B_Put(&entries, nm, 8);
            B_Long(&entries, 0);
            B_Short(&entries, w);
            B_Short(&entries, h);
            B_Long(&entries, 0);
            B_Short(&entries, 1);
            B_Short(&entries, 0);
            B_Short(&entries, 0);
            B_Short(&entries, patch);
            B_Short(&entries, 1);
            B_Short(&entries, 0);
            count++;
        }
        OutLump("P_END", NULL, 0, false);

        B_Long(&tex, count);
        for (k = 0; k < count; k++)
        {
            B_Long(&tex, 4 + 4 * count + offsets[k]);
        }
        B_Put(&tex, entries.data, entries.size);
        free(entries.data);
        free(offsets);
        OutBuf("TEXTURE1", &tex);
        pnames.data[0] = count & 0xff;
        pnames.data[1] = (count >> 8) & 0xff;
        OutBuf("PNAMES", &pnames);
    }

    // FIRESKY: the fire sky's starting heat (SKY09's pixels) and the
    // colour of each heat in the main palette; the game animates it.
    {
        const int idx = PWadIndex(&psx, "SKY09");
        int w, h, ox, oy;
        const byte *pix;

        if (idx >= 0 && PsxImage(&psx.lumps[idx], &w, &h, &ox, &oy, &pix)
         && w == 64 && h == 128)
        {
            for (i = 0; i < 256; i++)
            {
                B_Byte(&b, NearestColor(firepal[i][0], firepal[i][1], firepal[i][2]));
            }
            B_Put(&b, pix, w * h);
            OutBuf("FIRESKY", &b);
        }
    }

    // PSTATUS: the status bar sheet (256x256, main palette, 0 see-through)
    // that the PlayStation draws its bar, faces and numbers from
    {
        const int idx = PWadIndex(&psx, "STATUS");
        int w, h, ox, oy;
        const byte *pix;

        if (idx >= 0 && PsxImage(&psx.lumps[idx], &w, &h, &ox, &oy, &pix)
         && w == 256 && h == 256)
        {
            OutLump("PSTATUS", (byte *) pix, 256 * 256, false);
        }
    }

    // Flats
    fstart = PWadIndex(&psx, "F_START");
    fend = PWadIndex(&psx, "F_END");
    OutLump("F_START", NULL, 0, false);
    for (i = fstart + 1; i < fend; i++)
    {
        int w, h, ox, oy;
        const byte *pix;

        if (PsxImage(&psx.lumps[i], &w, &h, &ox, &oy, &pix) && w * h >= 4096)
        {
            OutLump(psx.lumps[i].name, (byte *) pix, 4096, false);
        }
    }
    {
        // The sky flat Doom looks for
        int idx = PWadIndex(&psx, "F_SKY01");
        int w, h, ox, oy;
        const byte *pix;

        if (idx >= 0 && PsxImage(&psx.lumps[idx], &w, &h, &ox, &oy, &pix) && w * h >= 4096)
        {
            OutLump("F_SKY1", (byte *) pix, 4096, false);
        }
        else
        {
            byte *blank = calloc(1, 4096);
            OutLump("F_SKY1", blank, 4096, true);
        }
    }
    OutLump("F_END", NULL, 0, false);

    // Animations (Boom ANIMATED) and switches (Boom SWITCHES)
    for (i = 0; i < (int) arrlen(psx_anims); i++)
    {
        char nm[9] = { 0 };

        B_Byte(&b, psx_anims[i].istexture);
        M_StringCopy(nm, psx_anims[i].last, 9);
        B_Put(&b, nm, 9);
        memset(nm, 0, 9);
        M_StringCopy(nm, psx_anims[i].first, 9);
        B_Put(&b, nm, 9);
        B_Long(&b, psx_anims[i].speed);
    }
    B_Byte(&b, 0xff);
    OutBuf("ANIMATED", &b);

    for (i = tstart + 1; i < tend; i++)
    {
        char on[9] = { 0 }, off[9] = { 0 };

        if (strncasecmp(psx.lumps[i].name, "SW1", 3))
        {
            continue;
        }
        M_StringCopy(off, psx.lumps[i].name, 9);
        M_StringCopy(on, psx.lumps[i].name, 9);
        on[2] = '2';
        if (PWadIndex(&psx, on) < 0)
        {
            continue;
        }
        B_Put(&b, off, 9);
        B_Put(&b, on, 9);
        B_Short(&b, 1);
    }
    {
        byte end[20] = { 0 };
        B_Put(&b, end, 20);
    }
    OutBuf("SWITCHES", &b);

    // Light colours
    l = PWadFind(&psx, "LIGHTS");
    if (l != NULL)
    {
        OutLump("PSXLIGHT", l->data, l->size, false);
    }

    // Levels
    for (map = 1; map <= PSX_NUMMAPS; map++)
    {
        char rel[32];
        byte *mfile;
        int mlen;
        pwad_t mw = { 0 };

        M_snprintf(rel, sizeof(rel), "MAPDIR%d/MAP%02d.WAD", (map - 1) / 8, map);
        mfile = SrcRead(rel, &mlen);
        if (mfile == NULL || !PWadParse(mfile, mlen, &mw))
        {
            I_Error("PlayStation Doom: %s is missing or unreadable", rel);
        }
        free(mfile);
        ConvertMap(map, &mw, &info);

        // The map lumps point into mw; keep copies alive until written
        {
            int k;

            for (k = out_num - 1; k >= 0 && strncmp(out_lumps[k].name, "MAP", 3); k--)
            {
                if (!out_lumps[k].owned && out_lumps[k].size > 0)
                {
                    byte *copy = malloc(out_lumps[k].size);

                    memcpy(copy, out_lumps[k].data, out_lumps[k].size);
                    out_lumps[k].data = copy;
                    out_lumps[k].owned = true;
                }
            }
        }
        PWadFree(&mw);
    }
    OutBuf("PSXINFO", &info);

    // Menus, title, intermission art
    AddPsxUI(&psx);

    // Intermission level names
    for (map = 1; map <= PSX_NUMMAPS; map++)
    {
        char nm[9];

        M_snprintf(nm, sizeof(nm), "WIPSX%02d", map);
        if (psx_sheet != NULL)
        {
            BigText(&b, psx_mapnames[map - 1].name, 0);
        }
        else
        {
            MakeNameGraphic(&b, d2file, psx_mapnames[map - 1].name);
        }
        OutBuf(nm, &b);
    }

    psx_sheet = NULL;

    AddPsxSound();
    AddCDSlots();

    {
        byte *s = (byte *) M_StringDuplicate(stamp);
        OutLump("PSXCONV", s, strlen(stamp) + 1, true);
    }

    if (!OutWrite(path))
    {
        I_Error("PlayStation Doom: cannot write %s", path);
    }
    printf("PlayStation Doom: wrote %s (%d lumps)\n", path, out_num);

    OutFree();
    PWadFree(&psx);
    free(d2file);
    SrcClose();
    return path;
}

int PSX_LightRow(int lightlevel, int intensity)
{
    int row;

    intensity = BETWEEN(64, 160, intensity);
    // brightness = intensity * level / 16384; row = 32 - brightness * 25.6
    row = 32 - (int) ((int64_t) intensity * lightlevel * 256 / (16384 * 10));
    return BETWEEN(-PSX_OVERROWS, 31, row);
}

static unsigned short *psxlineflags, *psxthingflags;
static int psxnumlines, psxnumthings;

void PSX_LoadSectorColors(int maplump)
{
    int i, lump = maplump + 11;     // MAPxx, THINGS ... BLOCKMAP, PSXDATA
    const byte *d;
    int len;

    for (i = 0; i < numsectors; i++)
    {
        sectors[i].psxcolor = 0;
        sectors[i].psxcm = 0;
    }
    psxnumlines = psxnumthings = 0;
    if (lump >= numlumps || strncasecmp(lumpinfo[lump]->name, "PSXDATA", 8)
     || W_LumpLength(lump) < 16)
    {
        return;
    }
    len = W_LumpLength(lump);
    d = W_CacheLumpNum(lump, PU_STATIC);
    if (!memcmp(d, "PXD1", 4) && RdLong(d + 4) == numsectors
     && len >= 16 + numsectors)
    {
        const int nl = RdLong(d + 8), nt = RdLong(d + 12);
        const byte *p = d + 16 + 2 * numsectors;

        for (i = 0; i < numsectors; i++)
        {
            sectors[i].psxcolor = d[16 + i];
            sectors[i].psxcm = psxcolored ? d[16 + i] * PSX_CMAPSIZE : 0;
        }
        if (nl >= 0 && nt >= 0 && len >= 16 + 2 * numsectors + 2 * (nl + nt))
        {
            psxlineflags = I_Realloc(psxlineflags, (nl + 1) * sizeof(short));
            psxthingflags = I_Realloc(psxthingflags, (nt + 1) * sizeof(short));
            for (i = 0; i < nl; i++)
            {
                psxlineflags[i] = RdUShort(p + 2 * i);
            }
            p += 2 * nl;
            for (i = 0; i < nt; i++)
            {
                psxthingflags[i] = RdUShort(p + 2 * i);
            }
            psxnumlines = nl;
            psxnumthings = nt;
        }
    }
    W_ReleaseLumpNum(lump);
}

void PSX_LoadLineFlags(void)
{
    int i;

    for (i = 0; i < numlines && i < psxnumlines; i++)
    {
        if (psxlineflags[i] & ML_PSXTRANSLUCENT)
        {
            lines[i].flags |= ML_PSXTRANSLUCENT;
        }
    }
}

int PSX_ThingFlags(int i)
{
    return i >= 0 && i < psxnumthings ? psxthingflags[i] : 0;
}

void PSX_LoadInfo(void)
{
    int lump = W_CheckNumForName("PSXINFO"), i;
    const byte *d;

    memset(psxmaps, 0, sizeof(psxmaps));
    if (lump < 0)
    {
        return;
    }
    d = W_CacheLumpNum(lump, PU_STATIC);
    for (i = 0; i < PSX_NUMMAPS && (i + 1) * 44 <= W_LumpLength(lump); i++)
    {
        psxmapinfo_t *m = &psxmaps[i + 1];

        memcpy(m->name, d + i * 44, 31);
        memcpy(m->sky, d + i * 44 + 32, 8);
        m->music = RdShort(d + i * 44 + 40);
        m->cluster = RdShort(d + i * 44 + 42);
    }

    lump = W_CheckNumForName("PSXLIGHT");
    if (lump >= 0)
    {
        d = W_CacheLumpNum(lump, PU_STATIC);
        for (i = 0; i < 256 && i * 4 + 3 <= W_LumpLength(lump); i++)
        {
            psxlights[i][0] = d[i * 4];
            psxlights[i][1] = d[i * 4 + 1];
            psxlights[i][2] = d[i * 4 + 2];
        }
    }
}
