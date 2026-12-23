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
//   Daniel DOOM Launcher (Windows): pick the game (IWAD), its version,
//   mods and their order, the level and skill, and the renderer, then
//   start daniel-doom.exe with them.  Part of daniel-doom.exe, which
//   shows it when started with no arguments (d_launch.c); the game's own
//   IWAD search finds the games, so both see the same ones.
//   Works with the mouse, the keyboard, and an Xbox (XInput) controller.
//

#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <ctype.h>

#include "levelnames.h"

#include "../src/launcher/alphadata.h"
#include "launcher.h"

#define GAME_EXE   L"daniel-doom.exe"
#define HERETIC_EXE L"daniel-heretic.exe"
#define HEXEN_EXE  L"daniel-hexen.exe"
#define INI_NAME   L"daniel-doom-launcher.ini"

// Missions, as the game numbers them (d_mode.h)
enum { M_DOOM, M_DOOM2, M_TNT, M_PLUT, M_CHEX, M_HACX,
       M_HERETIC = 6, M_HEXEN = 7, M_DOOM2F = 9,
       M_NERVE = 10, M_MASTER = 11,
       M_IPK3 = 1001,
       M_PSX = 2000,      // PlayStation Doom: a disc image or its files
       M_SNES = 2001,     // SNES Doom: the cartridge ROM (.sfc/.smc)
       M_JAG = 2002,      // Jaguar Doom (.j64/.jag)
       M_32X = 2003,      // 32X Doom (.32x)
       M_GBA = 2004,      // GBA Doom (.gba)
       M_HEXDD = 2010,    // Hexen: Deathkings (hexdd.wad, with HEXEN.WAD)
       M_ALPHA3 = 2030,   // the 1993 alphas' maps: their DOOM.WAD, played
       M_ALPHA4 = 2040,   // with -alpha over DOOM.WAD
       M_ALPHA5 = 2050 };

// Heretic and Hexen run in their own programs.
#define IS_RAVEN(m) ((m) == M_HERETIC || (m) == M_HEXEN || (m) == M_HEXDD)

#define IS_CART(m) ((m) == M_JAG || (m) == M_32X || (m) == M_GBA)

#define IS_ALPHA(m) ((m) == M_ALPHA3 || (m) == M_ALPHA4 || (m) == M_ALPHA5)

enum
{
    ID_PICTURE = 100, ID_GAME, ID_VERSION, ID_LEVEL, ID_SKILL, ID_PLAYERS, ID_SOFTWARE,
    ID_HARDWARE, ID_FAST, ID_RESPAWN, ID_NOMONSTERS, ID_MODS, ID_UP, ID_DOWN,
    ID_ARGS, ID_MODSDIR, ID_COMMAND, ID_PATH, ID_ENGINE, ID_FINDENGINE,
    ID_FINDGAME,

    // the menus of the ... buttons
    ID_M_ADDDISC = 200, ID_M_ADDALPHA, ID_M_ADDENGINE, ID_M_REMOVEGAME,
    ID_M_REMOVEENGINE, ID_M_BACK = 300,     // + the number in away[]
};

// ---------------------------------------------------------------------
// State

typedef struct
{
    wchar_t path[MAX_PATH];
    wchar_t name[128];
    int mission;
} game_t;

typedef struct
{
    wchar_t file[MAX_PATH];
    BOOL on;
    int zscript;    // a .pk3 with DECORATE or ZScript: 1, none: 0, unread: -1
} mod_t;

typedef struct
{
    char map[9];
    wchar_t title[96];
    BOOL from_mod;
} level_t;

// Engines that can run the game: Daniel DOOM itself (entry 0), or a
// GZDoom-family program found on this PC, for mods Daniel DOOM can not
// run yet (ZScript, .pk3 files): the launcher hands the game over to it.
typedef struct
{
    wchar_t path[MAX_PATH];     // "" for Daniel DOOM
    wchar_t name[160];
} engine_t;

static engine_t engines[24];
static int numengines;

static game_t games[48];
static int numgames;

// Games and engines found but left out of the lists: older copies of what
// is there already, and the ones the player removed.  The ... buttons'
// menus bring them back.
#define M_ENGINE (-1)               // the mission of an engine here
static game_t away[72];
static int numaway;
static mod_t mods[256];
static int nummods;
static level_t levels[256];
static int numlevels;

static wchar_t exedir[MAX_PATH];
static wchar_t inipath[MAX_PATH];

// [Daniel DOOM] the Players choice: split screen and bots (Doom only)
static const struct
{
    const wchar_t *label, *args;
} player_modes[] = {
    {L"One player", L""},
    {L"2, split screen (co-op)", L"-splitscreen 2"},
    {L"2, split screen (deathmatch)", L"-splitscreen 2 -deathmatch"},
    {L"3, split screen (co-op)", L"-splitscreen 3"},
    {L"4, split screen (co-op)", L"-splitscreen 4"},
    {L"You vs 3 bots (deathmatch)", L"-bots 3 -deathmatch"},
    {L"You + 3 bots (co-op)", L"-bots 3"},
    {L"You vs 7 bots (deathmatch)", L"-bots 7 -deathmatch"},
    {L"You + 3 bots vs 4 bots (teams)", L"-bots 7 -deathmatch -teams"},
    {L"2, split screen + 2 bots vs 4 bots (teams)",
     L"-splitscreen 2 -bots 6 -deathmatch -teams"},
};

static HWND wnd, w_game, w_version, w_level, w_skill, w_players, w_soft, w_hard;
static HWND w_fast, w_respawn, w_nomonsters, w_mods, w_up, w_down, w_args;
static HWND w_command, w_path, w_play, w_quit, w_modsdir, w_picture;
static HWND w_engine, w_findengine, w_versionlabel;
static HFONT font, font_small, font_bold;
static int dpi = 96;
static BOOL filling;    // controls being filled in: ignore their notices

// The title picture, as 320x200 32-bit pixels (0 rows: none).
static DWORD picture[320 * 200];
static BOOL have_picture;

static int S(int v)
{
    return MulDiv(v, dpi, 96);
}

// ---------------------------------------------------------------------
// Small helpers

static void Utf8ToWide(const char *s, wchar_t *out, int n)
{
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n) == 0)
    {
        MultiByteToWideChar(CP_ACP, 0, s, -1, out, n);
    }
}

static BOOL EndsWithI(const wchar_t *s, const wchar_t *end)
{
    const size_t n = wcslen(s), m = wcslen(end);

    return n >= m && _wcsicmp(s + n - m, end) == 0;
}

static BOOL IsDeh(const wchar_t *name)
{
    return EndsWithI(name, L".deh") || EndsWithI(name, L".bex");
}

static BOOL FileExists(const wchar_t *path)
{
    const DWORD a = GetFileAttributesW(path);

    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// Zip archives (Daniel DOOM converts these to a WAD when they load).
static BOOL IsPk(const wchar_t *name)
{
    return EndsWithI(name, L".pk3") || EndsWithI(name, L".pk7")
        || EndsWithI(name, L".pke") || EndsWithI(name, L".zip");
}

// 7-zip archives, which only a GZDoom-family engine loads.
static BOOL IsPk7(const wchar_t *name)
{
    return EndsWithI(name, L".pk7");
}

static void ModPath(const mod_t *m, wchar_t *out)
{
    _snwprintf(out, MAX_PATH, L"%s\\mods\\%s", exedir, m->file);
    out[MAX_PATH - 1] = 0;
}

// Whether a zip archive holds DECORATE or ZScript (which Daniel DOOM
// skips).  Only its tail is read: the central directory, with the names.
static BOOL ZipHasActors(const wchar_t *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    DWORD size, tail, got = 0;
    unsigned char *z = NULL;
    unsigned long cd, cdsize, n, k, at;
    long i, eocd = -1;
    BOOL found = FALSE;

    if (f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    size = GetFileSize(f, NULL);
    tail = size < 65557 ? size : 65557;
    z = malloc(tail);
    SetFilePointer(f, (LONG) (size - tail), NULL, FILE_BEGIN);
    if (z == NULL || !ReadFile(f, z, tail, &got, NULL) || got != tail)
    {
        goto done;
    }
    for (i = (long) tail - 22; i >= 0; i--)
    {
        if (z[i] == 'P' && z[i + 1] == 'K' && z[i + 2] == 5 && z[i + 3] == 6)
        {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
    {
        goto done;
    }
    n = z[eocd + 10] | (z[eocd + 11] << 8);
    cdsize = z[eocd + 12] | (z[eocd + 13] << 8) | (z[eocd + 14] << 16)
           | ((unsigned long) z[eocd + 15] << 24);
    cd = z[eocd + 16] | (z[eocd + 17] << 8) | (z[eocd + 18] << 16)
       | ((unsigned long) z[eocd + 19] << 24);
    free(z);
    z = NULL;
    if (cdsize > 64 * 1024 * 1024 || (unsigned long) cd + cdsize > size)
    {
        goto done;
    }
    z = malloc(cdsize + 1);
    SetFilePointer(f, (LONG) cd, NULL, FILE_BEGIN);
    if (z == NULL || !ReadFile(f, z, cdsize, &got, NULL) || got != cdsize)
    {
        goto done;
    }
    for (k = 0, at = 0; k < n && at + 46 <= cdsize && !found; k++)
    {
        const unsigned char *e = z + at;
        const unsigned nl = e[28] | (e[29] << 8);
        const unsigned xl = e[30] | (e[31] << 8);
        const unsigned cl = e[32] | (e[33] << 8);
        char name[64];
        const char *base;
        unsigned j;

        if (e[0] != 'P' || e[1] != 'K' || at + 46 + nl > cdsize)
        {
            break;
        }
        for (j = 0; j < nl && j < 63; j++)
        {
            name[j] = (char) tolower(e[46 + j]);
        }
        name[j] = 0;
        base = strrchr(name, '/');
        base = base != NULL ? base + 1 : name;
        found = !strncmp(base, "decorate", 8) || !strncmp(base, "zscript", 7)
             || !strncmp(name, "zscript/", 8);
        at += 46 + nl + xl + cl;
    }
done:
    free(z);
    CloseHandle(f);
    return found;
}

static void *ReadAll(const wchar_t *path, DWORD *size)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    DWORD n = 0, got = 0;
    char *buf;

    if (f == INVALID_HANDLE_VALUE)
    {
        return NULL;
    }
    n = GetFileSize(f, NULL);
    buf = malloc(n + 1);
    if (buf == NULL || !ReadFile(f, buf, n, &got, NULL) || got != n)
    {
        free(buf);
        CloseHandle(f);
        return NULL;
    }
    buf[n] = 0;
    CloseHandle(f);
    *size = n;
    return buf;
}

// ---------------------------------------------------------------------
// WAD files

typedef struct
{
    HANDLE f;
    int num;
    struct { int pos, size; char name[9]; } *dir;
} wad_t;

static BOOL WadOpen(const wchar_t *path, wad_t *w)
{
    char head[12];
    DWORD got;
    int i, ofs;
    char *raw;

    memset(w, 0, sizeof(*w));
    w->f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                       OPEN_EXISTING, 0, NULL);
    if (w->f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    if (!ReadFile(w->f, head, 12, &got, NULL) || got != 12
     || (memcmp(head, "IWAD", 4) && memcmp(head, "PWAD", 4)))
    {
        CloseHandle(w->f);
        return FALSE;
    }
    memcpy(&w->num, head + 4, 4);
    memcpy(&ofs, head + 8, 4);
    if (w->num < 0 || w->num > 100000)
    {
        CloseHandle(w->f);
        return FALSE;
    }
    raw = malloc((size_t) w->num * 16 + 1);
    w->dir = calloc(w->num + 1, sizeof(*w->dir));
    SetFilePointer(w->f, ofs, NULL, FILE_BEGIN);
    if (!ReadFile(w->f, raw, w->num * 16, &got, NULL)
     || got != (DWORD) w->num * 16)
    {
        w->num = 0;
    }
    for (i = 0; i < w->num; i++)
    {
        int k;

        memcpy(&w->dir[i].pos, raw + i * 16, 4);
        memcpy(&w->dir[i].size, raw + i * 16 + 4, 4);
        memcpy(w->dir[i].name, raw + i * 16 + 8, 8);
        w->dir[i].name[8] = 0;
        for (k = 0; k < 8; k++)
        {
            w->dir[i].name[k] = (char) toupper((unsigned char) w->dir[i].name[k]);
        }
    }
    free(raw);
    return TRUE;
}

static void WadClose(wad_t *w)
{
    if (w->f != INVALID_HANDLE_VALUE && w->f != NULL)
    {
        CloseHandle(w->f);
    }
    free(w->dir);
    memset(w, 0, sizeof(*w));
}

static int WadFind(const wad_t *w, const char *name)
{
    int i;

    for (i = w->num - 1; i >= 0; i--)
    {
        if (!strcmp(w->dir[i].name, name))
        {
            return i;
        }
    }
    return -1;
}

// A WAD Daniel DOOM converted from the PlayStation Doom disc: it ends
// with a PSXCONV stamp lump.
static BOOL IsPsxConverted(const wchar_t *path)
{
    wad_t w;
    BOOL yes;

    if (!WadOpen(path, &w))
    {
        return FALSE;
    }
    yes = WadFind(&w, "PSXCONV") >= 0;
    WadClose(&w);
    return yes;
}

// A Jaguar, 32X or GBA Doom cartridge: all three hold a WAD with a
// big-endian directory ("IWAD", then a plausible lump count) and a
// T_START marker among its lump names.
static BOOL IsCartDoomRom(const wchar_t *path, DWORD size)
{
    HANDLE f;
    BYTE *data;
    DWORD got = 0, i;
    BOOL wad = FALSE, tex = FALSE;

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    0, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    data = malloc(size);
    if (data != NULL && ReadFile(f, data, size, &got, NULL) && got == size)
    {
        for (i = 0; i + 12 <= size && !wad; i += 4)
        {
            if (!memcmp(data + i, "IWAD", 4))
            {
                const DWORD n = ((DWORD) data[i + 4] << 24) | (data[i + 5] << 16)
                              | (data[i + 6] << 8) | data[i + 7];

                wad = n >= 100 && n <= 10000;
            }
        }
        for (i = 0; i + 8 <= size && wad && !tex; i++)
        {
            tex = data[i] == 'T' && !memcmp(data + i, "T_START", 7);
        }
    }
    free(data);
    CloseHandle(f);
    return wad && tex;
}

// A SNES Doom cartridge ROM: "DOOM" and spaces in the header at 0x7FC0,
// after a 512-byte copier header if the file has one.
static BOOL IsSnesRom(const wchar_t *path)
{
    HANDLE f;
    LARGE_INTEGER size;
    char head[21];
    DWORD got = 0;
    BOOL yes = FALSE;

    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    0, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    if (GetFileSizeEx(f, &size) && size.QuadPart >= 0x100000
     && size.QuadPart <= 0x400000)
    {
        LONG at = 0x7fc0 + (LONG) (size.QuadPart & 0x3ff);

        if (SetFilePointer(f, at, NULL, FILE_BEGIN) == (DWORD) at
         && ReadFile(f, head, 21, &got, NULL) && got == 21)
        {
            yes = !memcmp(head, "DOOM                 ", 21);
        }
    }
    CloseHandle(f);
    return yes;
}

static char *WadRead(const wad_t *w, int lump, int *size)
{
    char *buf;
    DWORD got;

    if (lump < 0 || w->dir[lump].size <= 0 || w->dir[lump].size > 64 << 20)
    {
        return NULL;
    }
    buf = malloc(w->dir[lump].size + 1);
    SetFilePointer(w->f, w->dir[lump].pos, NULL, FILE_BEGIN);
    if (!ReadFile(w->f, buf, w->dir[lump].size, &got, NULL)
     || got != (DWORD) w->dir[lump].size)
    {
        free(buf);
        return NULL;
    }
    buf[w->dir[lump].size] = 0;
    *size = w->dir[lump].size;
    return buf;
}

static BOOL IsMapName(const char *n)
{
    if (n[0] == 'E' && n[1] >= '1' && n[1] <= '9' && n[2] == 'M'
     && n[3] >= '1' && n[3] <= '9' && (n[4] == 0 || (n[4] >= '0'
     && n[4] <= '9' && n[5] == 0)))
    {
        return TRUE;
    }
    return !strncmp(n, "MAP", 3) && n[3] >= '0' && n[3] <= '9'
        && n[4] >= '0' && n[4] <= '9' && n[5] == 0;
}

// ---------------------------------------------------------------------
// Level list: the IWAD's maps and the mods', with names from the IWAD's
// tables, or from a mod's UMAPINFO / MAPINFO / DeHackEd strings.

static level_t *FindLevel(const char *map)
{
    int i;

    for (i = 0; i < numlevels; i++)
    {
        if (!_stricmp(levels[i].map, map))
        {
            return &levels[i];
        }
    }
    return NULL;
}

static void AddLevel(const char *map, BOOL from_mod)
{
    level_t *l = FindLevel(map);

    if (l == NULL && numlevels < (int) (sizeof(levels) / sizeof(levels[0])))
    {
        l = &levels[numlevels++];
        memset(l, 0, sizeof(*l));
        strncpy(l->map, map, 8);
    }
    if (l != NULL && from_mod)
    {
        l->from_mod = TRUE;
        l->title[0] = 0;    // the IWAD's name no longer fits it
    }
}

static void SetTitle(const char *map, const char *title)
{
    level_t *l = FindLevel(map);

    if (l != NULL)
    {
        Utf8ToWide(title, l->title, 96);
    }
}

static const levelname_t *NameTable(int mission)
{
    switch (mission)
    {
        case M_DOOM:   return names_doom;
        case M_TNT:    return names_tnt;
        case M_PLUT:   return names_plut;
        case M_NERVE:  return names_nerve;
        case M_MASTER: return names_master;
        case M_DOOM2:
        case M_DOOM2F: return names_doom2;
        case M_PSX:    return names_psx;
        case M_SNES:   return names_snes;
        case M_JAG:    return names_jag;
        case M_32X:    return names_32x;
        case M_GBA:    return names_gba;
        case M_HERETIC: return names_heretic;
        default:       return NULL;
    }
}

// The text between quotes after p, into out.
static const char *Quoted(const char *p, char *out, int n)
{
    int k = 0;

    while (*p && *p != '"' && *p != '\n')
    {
        p++;
    }
    if (*p != '"')
    {
        return NULL;
    }
    p++;
    while (*p && *p != '"' && k < n - 1)
    {
        out[k++] = *p++;
    }
    out[k] = 0;
    return *p == '"' ? p + 1 : p;
}

static void SkipSpace(const char **p)
{
    while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n')
    {
        (*p)++;
    }
}

static BOOL Word(const char **p, char *out, int n)
{
    int k = 0;

    SkipSpace(p);
    while (**p && (isalnum((unsigned char) **p) || **p == '_') && k < n - 1)
    {
        out[k++] = *(*p)++;
    }
    out[k] = 0;
    return k > 0;
}

// UMAPINFO: map MAP01 { levelname = "..." }
// ZDoom MAPINFO: map MAP01 "Name"  /  map MAP01 { levelname = "..." }
static void ParseMapInfo(const char *text)
{
    const char *p = text;
    char word[64], map[16], title[96];

    while (*p)
    {
        if ((p == text || !isalnum((unsigned char) p[-1]))
         && !_strnicmp(p, "map", 3) && (p[3] == ' ' || p[3] == '\t'))
        {
            p += 3;
            if (!Word(&p, map, sizeof(map)))
            {
                continue;
            }
            _strupr(map);
            // Hexen numbers its maps: map 1 "WINNOWING HALL"
            if (isdigit((unsigned char) map[0]))
            {
                const int n = atoi(map);

                _snprintf(map, sizeof(map), "MAP%02d", n);
            }
            SkipSpace(&p);
            if (*p == '"')
            {
                const char *q = Quoted(p, title, sizeof(title));

                if (q != NULL)
                {
                    SetTitle(map, title);
                    p = q;
                }
                continue;
            }
            if (*p == '{')
            {
                const char *end = strchr(p, '}');

                while (end != NULL && p < end)
                {
                    if (!_strnicmp(p, "levelname", 9))
                    {
                        const char *q = Quoted(p, title, sizeof(title));

                        if (q != NULL)
                        {
                            SetTitle(map, title);
                        }
                        break;
                    }
                    p++;
                }
                p = end != NULL ? end : p;
            }
            continue;
        }
        (void) word;
        p++;
    }
}

// DeHackEd / BEX strings: HUSTR_E1M1 = Name, HUSTR_5 = level 5: Name
static void ParseDeh(const char *text, int mission)
{
    const char *p = text;

    while (*p)
    {
        const char *line = p;
        const char *eol = strchr(p, '\n');
        char key[32], value[128];
        int k = 0;

        if (eol == NULL)
        {
            eol = p + strlen(p);
        }
        p = *eol ? eol + 1 : eol;
        while (line < eol && (*line == ' ' || *line == '\t'))
        {
            line++;
        }
        while (line < eol && (isalnum((unsigned char) *line) || *line == '_')
               && k < (int) sizeof(key) - 1)
        {
            key[k++] = (char) toupper((unsigned char) *line++);
        }
        key[k] = 0;
        while (line < eol && (*line == ' ' || *line == '\t'))
        {
            line++;
        }
        if (line >= eol || *line != '=')
        {
            continue;
        }
        line++;
        while (line < eol && (*line == ' ' || *line == '\t'))
        {
            line++;
        }
        k = 0;
        while (line < eol && *line != '\r' && k < (int) sizeof(value) - 1)
        {
            value[k++] = *line++;
        }
        value[k] = 0;
        {
            const char *colon = strstr(value, ": ");
            const char *name = colon != NULL ? colon + 2 : value;
            char map[16];
            int n;

            if (!strncmp(key, "HUSTR_E", 7) && strlen(key) <= 11)
            {
                SetTitle(key + 6, name);
            }
            else if ((!strncmp(key, "HUSTR_", 6) && (mission == M_DOOM2
                        || mission == M_DOOM2F || mission == M_HACX))
                     || (!strncmp(key, "PHUSTR_", 7) && mission == M_PLUT)
                     || (!strncmp(key, "THUSTR_", 7) && mission == M_TNT))
            {
                n = atoi(strchr(key, '_') + 1);
                if (n > 0 && n < 100)
                {
                    sprintf(map, "MAP%02d", n);
                    SetTitle(map, name);
                }
            }
        }
    }
}

static int CompareLevels(const void *a, const void *b)
{
    return strcmp(((const level_t *) a)->map, ((const level_t *) b)->map);
}

// The title picture and palette, from the last file that has them.
static char *pic_lump, *pal_lump;
static int pic_size, pal_size;

static void TakeLump(wad_t *w, const char *name, char **lump, int *size)
{
    int n;
    char *data = WadRead(w, WadFind(w, name), &n);

    if (data != NULL)
    {
        free(*lump);
        *lump = data;
        *size = n;
    }
}

static void DecodePicture(void)
{
    int x;
    const unsigned char *pal = (const unsigned char *) pal_lump;
    const unsigned char *pic = (const unsigned char *) pic_lump;

    have_picture = FALSE;
    if (pic == NULL || pal == NULL || pal_size < 768)
    {
        return;
    }
    for (x = 0; x < 320 * 200; x++)
    {
        picture[x] = 0;
    }
    if (pic_size == 64000)  // a raw screen
    {
        for (x = 0; x < 64000; x++)
        {
            const unsigned char *c = pal + pic[x] * 3;

            picture[x] = (c[0] << 16) | (c[1] << 8) | c[2];
        }
        have_picture = TRUE;
        return;
    }
    {
        const int w = pic[0] | (pic[1] << 8), h = pic[2] | (pic[3] << 8);

        if (w <= 0 || w > 320 || h <= 0 || h > 200 || 8 + w * 4 > pic_size)
        {
            return;
        }
        for (x = 0; x < w; x++)
        {
            int ofs, top = -1;

            memcpy(&ofs, pic + 8 + x * 4, 4);
            while (ofs > 0 && ofs < pic_size && pic[ofs] != 0xff)
            {
                const int len = ofs + 1 < pic_size ? pic[ofs + 1] : 0;
                int y;

                top = pic[ofs] <= top ? top + pic[ofs] : pic[ofs];
                for (y = 0; y < len && ofs + 3 + y < pic_size; y++)
                {
                    const int yy = top + y;

                    if (yy >= 0 && yy < 200)
                    {
                        const unsigned char *c = pal + pic[ofs + 3 + y] * 3;

                        picture[yy * 320 + x] = (c[0] << 16) | (c[1] << 8) | c[2];
                    }
                }
                ofs += len + 4;
            }
        }
        have_picture = TRUE;
    }
}

static int CurrentGame(void)
{
    const int i = (int) SendMessageW(w_game, CB_GETCURSEL, 0, 0);

    return i >= 0 && i < numgames ? i : -1;
}

// The levels of a GZDoom-family game: its maps/NAME.wad files, read from
// the zip archive's central directory (names only, nothing to unpack).
static void ScanZipMaps(const wchar_t *path, BOOL from_mod)
{
    DWORD size = 0;
    unsigned char *z = ReadAll(path, &size);
    long i, eocd = -1;
    unsigned long cd, n, k;

    if (z == NULL)
    {
        return;
    }
    for (i = (long) size - 22; i >= 0 && i >= (long) size - 65557; i--)
    {
        if (z[i] == 'P' && z[i + 1] == 'K' && z[i + 2] == 5 && z[i + 3] == 6)
        {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
    {
        free(z);
        return;
    }
    n = z[eocd + 10] | (z[eocd + 11] << 8);
    cd = z[eocd + 16] | (z[eocd + 17] << 8) | (z[eocd + 18] << 16)
       | ((unsigned long) z[eocd + 19] << 24);
    for (k = 0; k < n && cd + 46 <= size; k++)
    {
        const unsigned char *e = z + cd;
        const unsigned nl = e[28] | (e[29] << 8);
        const unsigned xl = e[30] | (e[31] << 8);
        const unsigned cl = e[32] | (e[33] << 8);
        char name[260], map[9];
        unsigned j;

        if (e[0] != 'P' || e[1] != 'K' || e[2] != 1 || e[3] != 2
         || cd + 46 + nl > size)
        {
            break;
        }
        memcpy(name, e + 46, nl < 259 ? nl : 259);
        name[nl < 259 ? nl : 259] = 0;
        if (!_strnicmp(name, "maps/", 5) && strchr(name + 5, '/') == NULL)
        {
            const char *dot = strrchr(name + 5, '.');

            if (dot != NULL && !_stricmp(dot, ".wad") && dot - (name + 5) <= 8
             && dot > name + 5)
            {
                for (j = 0; name + 5 + j < dot; j++)
                {
                    map[j] = (char) toupper((unsigned char) name[5 + j]);
                }
                map[j] = 0;
                AddLevel(map, from_mod);
            }
        }
        cd += 46 + nl + xl + cl;
    }
    free(z);
}

static const wchar_t *GamePath(int mission);
static int AlphaVersionOf(const wchar_t *wad, char maps[][9], int *nmaps);

// The alphas and the console versions show PC Doom's title.
static void PcTitlePicture(void)
{
    const wchar_t *path = GamePath(M_DOOM);
    wad_t w;

    path = path != NULL ? path : GamePath(M_DOOM2);
    if (path != NULL && WadOpen(path, &w))
    {
        TakeLump(&w, "TITLEPIC", &pic_lump, &pic_size);
        TakeLump(&w, "PLAYPAL", &pal_lump, &pal_size);
        WadClose(&w);
    }
    DecodePicture();
}

static void ScanLevels(void)
{
    const int g = CurrentGame();
    wad_t w;
    int i, j;
    char *text;
    int size;

    numlevels = 0;
    free(pic_lump);
    free(pal_lump);
    pic_lump = pal_lump = NULL;
    if (g >= 0 && games[g].mission == M_IPK3)
    {
        ScanZipMaps(games[g].path, FALSE);
        qsort(levels, numlevels, sizeof(levels[0]), CompareLevels);
        have_picture = FALSE;
        return;
    }
    if (g < 0)
    {
        have_picture = FALSE;
        return;
    }
    // the alphas: their maps in the slots -alpha plays them in
    if (IS_ALPHA(games[g].mission))
    {
        char maps[64][9];
        int nm, k;

        AlphaVersionOf(games[g].path, maps, &nm);
        for (k = 0; k < nm && k < 36; k++)
        {
            char slot[9];

            snprintf(slot, sizeof(slot), "E%dM%d", 1 + k / 9, 1 + k % 9);
            AddLevel(slot, FALSE);
            Utf8ToWide(maps[k], levels[numlevels - 1].title, 96);
        }
        PcTitlePicture();
        return;
    }
    // The console versions have their own levels
    if (games[g].mission == M_PSX || games[g].mission == M_SNES
     || IS_CART(games[g].mission))
    {
        const levelname_t *t;
        const levelname_t *table = games[g].mission == M_SNES ? names_snes
                                 : IS_CART(games[g].mission) ? NameTable(games[g].mission)
                                 : names_psx;

        for (t = table; t->map != NULL; t++)
        {
            AddLevel(t->map, FALSE);
            Utf8ToWide(t->name, levels[numlevels - 1].title, 96);
        }
        PcTitlePicture();
        return;
    }

    // Deathkings: Hexen's own WAD for the title picture and palette,
    // hexdd.wad for its levels and their names
    if (games[g].mission == M_HEXDD && GamePath(M_HEXEN) != NULL
     && WadOpen(GamePath(M_HEXEN), &w))
    {
        TakeLump(&w, "TITLE", &pic_lump, &pic_size);
        TakeLump(&w, "PLAYPAL", &pal_lump, &pal_size);
        WadClose(&w);
    }
    if (WadOpen(games[g].path, &w))
    {
        for (i = 0; i < w.num; i++)
        {
            if (IsMapName(w.dir[i].name))
            {
                AddLevel(w.dir[i].name, FALSE);
            }
        }
        TakeLump(&w, "TITLEPIC", &pic_lump, &pic_size);
        TakeLump(&w, "TITLE", &pic_lump, &pic_size);    // Heretic, Hexen
        TakeLump(&w, "PLAYPAL", &pal_lump, &pal_size);
        if (games[g].mission == M_HEXEN || games[g].mission == M_HEXDD)
        {
            for (i = 0; i < w.num; i++)
            {
                if (!strcmp(w.dir[i].name, "MAPINFO")
                 && (text = WadRead(&w, i, &size)) != NULL)
                {
                    ParseMapInfo(text);
                    free(text);
                }
            }
        }
        WadClose(&w);
    }
    {
        const levelname_t *t = NameTable(games[g].mission);

        for (; t != NULL && t->map != NULL; t++)
        {
            level_t *l = FindLevel(t->map);

            if (l != NULL)
            {
                Utf8ToWide(t->name, l->title, 96);
            }
        }
    }

    // Mods, in load order: later ones win.
    for (i = 0; i < nummods; i++)
    {
        wchar_t path[MAX_PATH];

        if (!mods[i].on)
        {
            continue;
        }
        ModPath(&mods[i], path);
        if (IsDeh(mods[i].file))
        {
            DWORD n;

            text = ReadAll(path, &n);
            if (text != NULL)
            {
                ParseDeh(text, games[g].mission);
                free(text);
            }
            continue;
        }
        if (IsPk(mods[i].file) && !IsPk7(mods[i].file))
        {
            ScanZipMaps(path, TRUE);
            continue;
        }
        if (!WadOpen(path, &w))
        {
            continue;
        }
        for (j = 0; j < w.num; j++)
        {
            if (IsMapName(w.dir[j].name))
            {
                AddLevel(w.dir[j].name, TRUE);
            }
        }
        TakeLump(&w, "TITLEPIC", &pic_lump, &pic_size);
        TakeLump(&w, "PLAYPAL", &pal_lump, &pal_size);
        for (j = 0; j < w.num; j++)
        {
            if (!strcmp(w.dir[j].name, "DEHACKED")
             && (text = WadRead(&w, j, &size)) != NULL)
            {
                ParseDeh(text, games[g].mission);
                free(text);
            }
        }
        for (j = 0; j < w.num; j++)
        {
            if ((!strcmp(w.dir[j].name, "UMAPINFO")
              || !strcmp(w.dir[j].name, "MAPINFO")
              || !strcmp(w.dir[j].name, "ZMAPINFO"))
             && (text = WadRead(&w, j, &size)) != NULL)
            {
                ParseMapInfo(text);
                free(text);
            }
        }
        WadClose(&w);
    }
    qsort(levels, numlevels, sizeof(levels[0]), CompareLevels);
    DecodePicture();
}

// ---------------------------------------------------------------------
// Settings file

static void IniGet(const wchar_t *key, wchar_t *out, int n, const wchar_t *def)
{
    GetPrivateProfileStringW(L"launcher", key, def, out, n, inipath);
}

static int IniInt(const wchar_t *key, int def)
{
    return GetPrivateProfileIntW(L"launcher", key, def, inipath);
}

static void IniSet(const wchar_t *key, const wchar_t *value)
{
    WritePrivateProfileStringW(L"launcher", key, value, inipath);
}

static void IniSetInt(const wchar_t *key, int value)
{
    wchar_t buf[16];

    _snwprintf(buf, 16, L"%d", value);
    IniSet(key, buf);
}

// vid_hardware from the game's config, for the first run.
static int GameConfigHardware(void)
{
    wchar_t path[MAX_PATH];
    DWORD n;
    char *text, *p;
    int hw = 1;     // hardware unless the game's config says otherwise

    _snwprintf(path, MAX_PATH, L"%s\\daniel-doom.cfg", exedir);
    text = ReadAll(path, &n);
    if (text != NULL && (p = strstr(text, "vid_hardware")) != NULL)
    {
        hw = atoi(p + 12 + strspn(p + 12, " \t"));
    }
    free(text);
    return hw;
}

// ---------------------------------------------------------------------
// Finding games and mods

static int CurrentEngine(void)
{
    const int i = w_engine != NULL
                ? (int) SendMessageW(w_engine, CB_GETCURSEL, 0, 0) : 0;

    return i > 0 && i < numengines ? i : 0;
}

static void DirOf(const wchar_t *path, wchar_t *dir)
{
    wchar_t *slash;

    wcsncpy(dir, path, MAX_PATH - 1);
    dir[MAX_PATH - 1] = 0;
    slash = wcsrchr(dir, L'\\');
    if (slash != NULL)
    {
        *slash = 0;
    }
}

// The player chose the engine: that stands for this game, until another
// game is chosen or the ticked mods start or stop needing UZDoom.
static BOOL engine_picked;

// "a|b|c" lists of paths in the settings.
static BOOL IniListHas(const wchar_t *key, const wchar_t *path)
{
    wchar_t list[8192], *p, *ctx = NULL;

    IniGet(key, list, 8192, L"");
    for (p = wcstok_s(list, L"|", &ctx); p != NULL; p = wcstok_s(NULL, L"|", &ctx))
    {
        if (!_wcsicmp(p, path))
        {
            return TRUE;
        }
    }
    return FALSE;
}

static void IniListSet(const wchar_t *key, const wchar_t *path, BOOL in)
{
    wchar_t list[8192], out[8192], *p, *ctx = NULL;

    IniGet(key, list, 8192, L"");
    out[0] = 0;
    for (p = wcstok_s(list, L"|", &ctx); p != NULL; p = wcstok_s(NULL, L"|", &ctx))
    {
        if (_wcsicmp(p, path))
        {
            wcscat(out, out[0] ? L"|" : L"");
            wcscat(out, p);
        }
    }
    if (in && wcslen(out) + wcslen(path) < 8000)
    {
        wcscat(out, out[0] ? L"|" : L"");
        wcscat(out, path);
    }
    IniSet(key, out);
}

// The UZDoom that comes with Daniel DOOM: uzdoom\uzdoom.exe beside it.
static void OurEnginePath(wchar_t *out)
{
    _snwprintf(out, MAX_PATH, L"%s\\uzdoom\\uzdoom.exe", exedir);
    out[MAX_PATH - 1] = 0;
}

static BOOL IsOurEngine(const wchar_t *path)
{
    wchar_t ours[MAX_PATH];

    OurEnginePath(ours);
    return !_wcsicmp(ours, path);
}

static int AddEngine(const wchar_t *path)
{
    wchar_t dir[MAX_PATH], kind[64];
    const wchar_t *base, *folder;
    int i;

    for (i = 1; i < numengines; i++)
    {
        if (!_wcsicmp(engines[i].path, path))
        {
            return i;
        }
    }
    if (numengines >= 24 || !FileExists(path))
    {
        return -1;
    }
    base = wcsrchr(path, L'\\');
    base = base != NULL ? base + 1 : path;
    DirOf(path, dir);
    folder = wcsrchr(dir, L'\\');
    folder = folder != NULL ? folder + 1 : dir;
    if (!_wcsnicmp(base, L"uzdoom", 6))
    {
        wcscpy(kind, L"UZDoom");
    }
    else if (!_wcsnicmp(base, L"gzdoom", 6))
    {
        wcscpy(kind, L"GZDoom");
    }
    else if (!_wcsnicmp(base, L"vkdoom", 6))
    {
        wcscpy(kind, L"VKDoom");
    }
    else if (!_wcsnicmp(base, L"lzdoom", 6))
    {
        wcscpy(kind, L"LZDoom");
    }
    else
    {
        _snwprintf(kind, 64, L"%s", base);
        kind[63] = 0;
    }
    wcscpy(engines[numengines].path, path);
    if (IsOurEngine(path))
    {
        _snwprintf(engines[numengines].name, 160, L"%s (included)", kind);
    }
    else
    {
        _snwprintf(engines[numengines].name, 160, L"%s (%s)", kind, folder);
    }
    engines[numengines].name[159] = 0;
    return numengines++;
}

// Look for engines in DIR and, DEPTH levels down, its folders.
static void ScanEngineDir(const wchar_t *dir, int depth)
{
    static const wchar_t *exes[] = {
        L"uzdoom.exe", L"gzdoom.exe", L"vkdoom.exe", L"lzdoom.exe"
    };
    wchar_t path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int i;

    for (i = 0; i < 4; i++)
    {
        _snwprintf(path, MAX_PATH, L"%s\\%s", dir, exes[i]);
        path[MAX_PATH - 1] = 0;
        AddEngine(path);
    }
    if (depth <= 0)
    {
        return;
    }
    _snwprintf(path, MAX_PATH, L"%s\\*", dir);
    h = FindFirstFileW(path, &fd);
    while (h != INVALID_HANDLE_VALUE)
    {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
         && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
        {
            _snwprintf(path, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
            path[MAX_PATH - 1] = 0;
            ScanEngineDir(path, depth - 1);
        }
        if (!FindNextFileW(h, &fd))
        {
            break;
        }
    }
    if (h != INVALID_HANDLE_VALUE)
    {
        FindClose(h);
    }
}

static void PutAway(const wchar_t *path, const wchar_t *name, int mission)
{
    if (numaway < 72)
    {
        wcscpy(away[numaway].path, path);
        wcsncpy(away[numaway].name, name, 127);
        away[numaway].name[127] = 0;
        away[numaway].mission = mission;
        numaway++;
    }
}

// Leave out the engines the player removed and, as UZDoom comes with
// Daniel DOOM, any other copy on this PC that was not asked for.
static void TidyEngines(void)
{
    wchar_t ours[MAX_PATH];
    BOOL have;
    int i, n = 1;

    OurEnginePath(ours);
    have = FileExists(ours);
    for (i = 1; i < numengines; i++)
    {
        const wchar_t *path = engines[i].path;

        if (!IsOurEngine(path) && (IniListHas(L"removed", path)
                                || (have && !IniListHas(L"kept", path))))
        {
            PutAway(path, engines[i].name, M_ENGINE);
        }
        else
        {
            engines[n++] = engines[i];
        }
    }
    numengines = n;
}

static void FindEngines(void)
{
    wchar_t saved[8192], dir[MAX_PATH], *p, *ctx = NULL;
    DWORD n;

    numengines = 1;
    numaway = 0;
    engines[0].path[0] = 0;
    wcscpy(engines[0].name, L"Daniel DOOM");

    // The one that comes with it, ones picked with the ... button, then the
    // usual places.
    OurEnginePath(dir);
    AddEngine(dir);
    IniGet(L"engines", saved, 8192, L"");
    for (p = wcstok_s(saved, L"|", &ctx); p != NULL; p = wcstok_s(NULL, L"|", &ctx))
    {
        AddEngine(p);
    }
    ScanEngineDir(exedir, 1);
    n = GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH - 16)
    {
        wcscat(dir, L"\\Downloads");
        ScanEngineDir(dir, 1);
        GetEnvironmentVariableW(L"USERPROFILE", dir, MAX_PATH);
        wcscat(dir, L"\\Desktop");
        ScanEngineDir(dir, 1);
    }
    n = GetEnvironmentVariableW(L"ProgramFiles", dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH)
    {
        ScanEngineDir(dir, 1);
    }
    TidyEngines();
}

// GZDoom-family games (.ipk3) in DIR.
static void AddIpk3Games(const wchar_t *dir)
{
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int i;

    _snwprintf(pattern, MAX_PATH, L"%s\\*.ipk3", dir);
    pattern[MAX_PATH - 1] = 0;
    h = FindFirstFileW(pattern, &fd);
    while (h != INVALID_HANDLE_VALUE && numgames < 47)
    {
        wchar_t path[MAX_PATH], *dot;
        BOOL have = FALSE;

        _snwprintf(path, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        path[MAX_PATH - 1] = 0;
        for (i = 0; i < numgames; i++)
        {
            have |= !_wcsicmp(games[i].path, path);
        }
        if (!have && EndsWithI(fd.cFileName, L".ipk3"))
        {
            wcscpy(games[numgames].path, path);
            _snwprintf(games[numgames].name, 128, L"%s  (GZDoom/UZDoom game)",
                       fd.cFileName);
            games[numgames].name[127] = 0;
            dot = wcsstr(games[numgames].name, L".ipk3");
            if (dot != NULL)
            {
                memmove(dot, dot + 5, (wcslen(dot + 5) + 1) * sizeof(wchar_t));
            }
            games[numgames].mission = M_IPK3;
            numgames++;
        }
        if (!FindNextFileW(h, &fd))
        {
            break;
        }
    }
    if (h != INVALID_HANDLE_VALUE)
    {
        FindClose(h);
    }
}

// --- the 1993 alphas ------------------------------------------------------
// Their DOOM.WAD is found in alphas\0.x beside the launcher (where Browse
// unpacks doom0_x.zip), doom0_x beside it, or where it was picked before.

static int AlphaVersionOf(const wchar_t *wad, char maps[][9], int *nmaps)
{
    DWORD size;
    unsigned char *w = ReadAll(wad, &size);
    int v = ALPHA_NONE;

    *nmaps = 0;
    if (w != NULL)
    {
        v = alpha_detect(w, size, maps, 64, nmaps);
        free(w);
    }
    return v;
}

// Where an alpha's DOOM.WAD may be below base: alphas\0.x (Browse unpacks
// there), doom0_x, or doom0_x\doom0_x (a zip unpacked into its own folder).
static BOOL FindAlphaIn(const wchar_t *base, int ver, wchar_t *out)
{
    static const wchar_t *const forms[] = {
        L"%s\\alphas\\0.%d\\DOOM.WAD", L"%s\\doom0_%d\\DOOM.WAD",
        L"%s\\doom0_%d\\doom0_%d\\DOOM.WAD", L"%s\\0.%d\\DOOM.WAD",
    };
    int f;

    for (f = 0; f < 4; f++)
    {
        char maps[64][9];
        int nm;

        _snwprintf(out, MAX_PATH, forms[f], base, ver, ver);
        if (FileExists(out) && AlphaVersionOf(out, maps, &nm) == ver)
        {
            return TRUE;
        }
    }
    return FALSE;
}

// The folders looked in: this one and the one above it, Downloads and the
// Desktop, and the folders around the alphas picked before.
static int AlphaSearchDirs(wchar_t dirs[][MAX_PATH], int max)
{
    wchar_t home[MAX_PATH], tmp[MAX_PATH], key[16];
    int n = 0, v;

    wcscpy(dirs[n++], exedir);
    DirOf(exedir, dirs[n]);
    n++;
    if (GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH) > 0)
    {
        _snwprintf(dirs[n++], MAX_PATH, L"%s\\Downloads", home);
        _snwprintf(dirs[n++], MAX_PATH, L"%s\\Desktop", home);
    }
    for (v = 3; v <= 5 && n < max - 2; v++)
    {
        _snwprintf(key, 16, L"alpha%d", v);
        IniGet(key, tmp, MAX_PATH, L"");
        if (tmp[0])
        {
            DirOf(tmp, dirs[n]);        // doom0_3
            DirOf(dirs[n], dirs[n + 1]);        // the folder doom0_3 is in
            n += 2;
        }
    }
    return n;
}

static void AddAlphaGames(void)
{
    static const wchar_t *const names[] = {
        L"Doom 0.5 alpha (May 1993): maps", L"Doom 0.4 alpha (April 1993): maps",
        L"Doom 0.3 alpha (February 1993): maps" };
    static const int vers[] = { ALPHA_05, ALPHA_04, ALPHA_03 };
    static const int missions[] = { M_ALPHA5, M_ALPHA4, M_ALPHA3 };
    wchar_t dirs[16][MAX_PATH];
    const int ndirs = AlphaSearchDirs(dirs, 16);
    int b;

    for (b = 0; b < 3 && numgames < 31; b++)
    {
        wchar_t path[MAX_PATH], key[16];
        char maps[64][9];
        int d, nm;
        BOOL have = FALSE;

        _snwprintf(key, 16, L"alpha%d", vers[b]);
        IniGet(key, path, MAX_PATH, L"");
        have = path[0] && FileExists(path)
            && AlphaVersionOf(path, maps, &nm) == vers[b];
        for (d = 0; d < ndirs && !have; d++)
        {
            have = FindAlphaIn(dirs[d], vers[b], path);
        }
        // the old alpha launcher's folders
        if (!have)
        {
            wchar_t ini[MAX_PATH], dir[MAX_PATH], k[16];

            _snwprintf(ini, MAX_PATH, L"%s\\daniel-doom-alphas.ini", exedir);
            _snwprintf(k, 16, L"path0%d", vers[b]);
            GetPrivateProfileStringW(L"launcher", k, L"", dir, MAX_PATH, ini);
            _snwprintf(path, MAX_PATH, L"%s\\DOOM.WAD", dir);
            have = dir[0] && FileExists(path)
                && AlphaVersionOf(path, maps, &nm) == vers[b];
        }
        if (have)
        {
            wcscpy(games[numgames].path, path);
            wcscpy(games[numgames].name, names[b]);
            games[numgames].mission = missions[b];
            numgames++;
        }
    }
}

typedef struct
{
    wchar_t dir[MAX_PATH];
    unsigned char *wad;
    size_t wadn;
    int pass;
} unzip_t;

static int UnzipFile(void *c, const char *name, const unsigned char *d, size_t n)
{
    unzip_t *u = c;
    wchar_t p[MAX_PATH];
    FILE *f;
    BOOL ok;

    if (u->pass == 0)
    {
        // first: the WAD, to see which alpha this is
        if (!_stricmp(name, "DOOM.WAD"))
        {
            u->wad = malloc(n);
            if (u->wad != NULL)
            {
                memcpy(u->wad, d, n);
                u->wadn = n;
            }
            return 1;
        }
        return 0;
    }
    _snwprintf(p, MAX_PATH, L"%s\\%S", u->dir, name);
    f = _wfopen(p, L"wb");
    if (f == NULL)
    {
        return -1;
    }
    ok = fwrite(d, 1, n, f) == n;
    if (fclose(f) != 0)
    {
        ok = FALSE;
    }
    return ok ? 0 : -1;
}

static void FillGames(const wchar_t *want);
static void GameChanged(const wchar_t *want_version, const char *want_level);
static void FindGames(void);

// An alpha's zip (unpacked into alphas\0.x here) or DOOM.WAD: remembered.
// Returns its version, or ALPHA_NONE with *err set.
static int ImportAlpha(const wchar_t *file, const char **err)
{
    wchar_t wad[MAX_PATH], key[16];
    const wchar_t *ext = wcsrchr(file, L'.');
    char maps[64][9];
    int nm, ver;

    *err = NULL;
    if (ext != NULL && !_wcsicmp(ext, L".zip"))
    {
        DWORD n;
        unsigned char *z = ReadAll(file, &n);
        unzip_t u;

        if (z == NULL)
        {
            *err = "Could not read that file.";
            return ALPHA_NONE;
        }
        memset(&u, 0, sizeof(u));
        *err = zip_each(z, n, UnzipFile, &u);
        ver = u.wad != NULL ? alpha_detect(u.wad, u.wadn, maps, 64, &nm) : ALPHA_NONE;
        free(u.wad);
        if (*err == NULL && ver == ALPHA_NONE)
        {
            *err = "That zip has no Doom 0.3, 0.4 or 0.5 alpha DOOM.WAD in it.";
        }
        if (*err == NULL)
        {
            _snwprintf(u.dir, MAX_PATH, L"%s\\alphas", exedir);
            CreateDirectoryW(u.dir, NULL);
            _snwprintf(u.dir, MAX_PATH, L"%s\\alphas\\0.%d", exedir, ver);
            CreateDirectoryW(u.dir, NULL);
            u.pass = 1;
            *err = zip_each(z, n, UnzipFile, &u);
        }
        free(z);
        if (*err != NULL)
        {
            return ALPHA_NONE;
        }
        _snwprintf(wad, MAX_PATH, L"%s\\DOOM.WAD", u.dir);
    }
    else
    {
        wcscpy(wad, file);
        ver = AlphaVersionOf(wad, maps, &nm);
        if (ver == ALPHA_NONE)
        {
            *err = "That is not a Doom 0.3, 0.4 or 0.5 alpha DOOM.WAD.";
            return ALPHA_NONE;
        }
    }
    _snwprintf(key, 16, L"alpha%d", ver);
    IniSet(key, wad);
    IniListSet(L"removed", wad, FALSE);     // added again
    return ver;
}

// The other alphas beside one just picked: doom0_x.zip, or doom0_x
// folders, in the same folder (or the one above a doom0_x folder).
static void ImportAlphaSiblings(const wchar_t *file)
{
    wchar_t dirs[2][MAX_PATH], path[MAX_PATH], key[16], have[MAX_PATH];
    int d, v;

    DirOf(file, dirs[0]);
    DirOf(dirs[0], dirs[1]);
    for (v = 3; v <= 5; v++)
    {
        _snwprintf(key, 16, L"alpha%d", v);
        IniGet(key, have, MAX_PATH, L"");
        if (have[0] && FileExists(have))
        {
            continue;
        }
        for (d = 0; d < 2; d++)
        {
            const char *err;

            _snwprintf(path, MAX_PATH, L"%s\\doom0_%d.zip", dirs[d], v);
            if (FileExists(path) && ImportAlpha(path, &err) == v)
            {
                break;
            }
            if (FindAlphaIn(dirs[d], v, path) && ImportAlpha(path, &err) == v)
            {
                break;
            }
        }
    }
}

// Pick one or more of doom0_3.zip, doom0_4.zip, doom0_5.zip (or an
// alpha's DOOM.WAD); the others beside it come along.
static void AddAlpha(void)
{
    wchar_t files[8192] = L"", path[MAX_PATH], first[MAX_PATH] = L"";
    OPENFILENAMEW ofn;
    const wchar_t *p;
    const char *err = NULL;
    int added = 0;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = wnd;
    ofn.lpstrFilter = L"Doom alphas (doom0_*.zip, DOOM.WAD)\0*.zip;*.wad\0";
    ofn.lpstrFile = files;
    ofn.nMaxFile = 8192;
    ofn.lpstrTitle = L"Pick doom0_3.zip, doom0_4.zip and doom0_5.zip (or an alpha's DOOM.WAD)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR
              | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn))
    {
        return;
    }
    // one file: its path; several: the folder, then each name
    p = files + wcslen(files) + 1;
    if (*p == 0)
    {
        if (ImportAlpha(files, &err) != ALPHA_NONE)
        {
            wcscpy(first, files);
            added++;
        }
    }
    for (; *p; p += wcslen(p) + 1)
    {
        const char *e;

        _snwprintf(path, MAX_PATH, L"%s\\%s", files, p);
        if (ImportAlpha(path, &e) != ALPHA_NONE)
        {
            if (!first[0])
            {
                wcscpy(first, path);
            }
            added++;
        }
        else
        {
            err = e;
        }
    }
    if (added == 0)
    {
        wchar_t msg[400];

        _snwprintf(msg, 400, L"%S", err != NULL ? err : "Nothing was added.");
        MessageBoxW(wnd, msg, L"Daniel DOOM Launcher", MB_ICONERROR);
        return;
    }
    ImportAlphaSiblings(first);
    FindGames();
    FillGames(NULL);
    {
        int i;

        // show the first alpha in the list
        for (i = 0; i < numgames; i++)
        {
            if (IS_ALPHA(games[i].mission))
            {
                SendMessageW(w_game, CB_SETCURSEL, i, 0);
                break;
            }
        }
    }
    GameChanged(NULL, NULL);
}

// Leave out the games the player removed, a second copy of PlayStation
// Doom (the WAD converted from the disc, when the disc is there too), and
// the games beside an engine that is left out.
static void TidyGames(int nearby)
{
    int i, n = 0;
    BOOL psx = FALSE;

    for (i = 0; i < numgames; i++)
    {
        const wchar_t *path = games[i].path;
        BOOL out = IniListHas(L"removed", path);

        if (!out && !IniListHas(L"kept", path))
        {
            out = (games[i].mission == M_PSX && psx) || i >= nearby;
        }
        if (out)
        {
            PutAway(path, games[i].name, games[i].mission);
        }
        else
        {
            if (games[i].mission == M_PSX && !psx)
            {
                wcscpy(games[i].name, L"PlayStation Doom");
                psx = TRUE;
            }
            games[n++] = games[i];
        }
    }
    numgames = n;
}

static void FindGames(void)
{
    int i, k, nearby;
    wchar_t exe[MAX_PATH];
    DWORD n;
    char *text, *line;

    // the game's own IWAD search
    numgames = 0;
    for (i = k = 0; i < numaway; i++)
    {
        if (away[i].mission == M_ENGINE)
        {
            away[k++] = away[i];
        }
    }
    numaway = k;
    text = D_ListIWADs();
    for (line = text; line != NULL && *line && numgames < 31; )
    {
        char *eol = strchr(line, '\n');
        char *t1, *t2;

        if (eol != NULL)
        {
            *eol = 0;
        }
        t1 = strchr(line, '\t');
        t2 = t1 != NULL ? strchr(t1 + 1, '\t') : NULL;
        if (t2 != NULL)
        {
            char *cr = strchr(t2 + 1, '\r');

            if (cr != NULL)
            {
                *cr = 0;
            }
            *t1 = *t2 = 0;
            Utf8ToWide(line, games[numgames].path, MAX_PATH);
            Utf8ToWide(t2 + 1, games[numgames].name, 128);
            games[numgames].mission = atoi(t1 + 1);
            // Heretic and Hexen only where their programs are (the ARM
            // package has Doom alone)
            if (IS_RAVEN(games[numgames].mission))
            {
                wchar_t prog[MAX_PATH];

                _snwprintf(prog, MAX_PATH, L"%s\\%s", exedir,
                           games[numgames].mission == M_HERETIC
                           ? HERETIC_EXE : HEXEN_EXE);
                if (!FileExists(prog))
                {
                    numgames--;
                }
            }
            numgames++;
        }
        line = eol != NULL ? eol + 1 : NULL;
    }
    free(text);

    // PlayStation Doom WADs converted from the disc, beside the game or in
    // its mods folder
    {
        static const wchar_t *const dirs[] = { L"", L"\\mods" };
        int d;

        for (d = 0; d < 2 && numgames < 31; d++)
        {
            wchar_t pattern[MAX_PATH], path[MAX_PATH];
            WIN32_FIND_DATAW fd;
            HANDLE h;

            _snwprintf(pattern, MAX_PATH, L"%s%s\\*.wad", exedir, dirs[d]);
            h = FindFirstFileW(pattern, &fd);
            while (h != INVALID_HANDLE_VALUE && numgames < 31)
            {
                _snwprintf(path, MAX_PATH, L"%s%s\\%s", exedir, dirs[d],
                           fd.cFileName);
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                 && IsPsxConverted(path))
                {
                    wcscpy(games[numgames].path, path);
                    wcscpy(games[numgames].name, L"PlayStation Doom (converted WAD)");
                    games[numgames].mission = M_PSX;
                    numgames++;
                }
                if (!FindNextFileW(h, &fd))
                {
                    break;
                }
            }
            if (h != INVALID_HANDLE_VALUE)
            {
                FindClose(h);
            }
        }
    }

    // Jaguar, 32X and GBA Doom cartridge ROMs, by their file types
    {
        static const struct { const wchar_t *ext; int mission; const wchar_t *name; } carts[] = {
            { L"*.j64", M_JAG, L"Jaguar Doom (cartridge)" },
            { L"*.jag", M_JAG, L"Jaguar Doom (cartridge)" },
            { L"*.32x", M_32X, L"32X Doom (cartridge)" },
            { L"*.gba", M_GBA, L"GBA Doom (cartridge)" },
        };
        static const wchar_t *const dirs[] = { L"", L"\\mods" };
        int d, x, k;

        for (x = 0; x < 4; x++)
        {
            BOOL have = FALSE;

            for (k = 0; k < numgames; k++)
            {
                have |= games[k].mission == carts[x].mission;
            }
            for (d = 0; d < 2 && !have && numgames < 31; d++)
            {
                wchar_t pattern[MAX_PATH], path[MAX_PATH];
                WIN32_FIND_DATAW fd;
                HANDLE h;

                _snwprintf(pattern, MAX_PATH, L"%s%s\\%s", exedir, dirs[d],
                           carts[x].ext);
                h = FindFirstFileW(pattern, &fd);
                while (h != INVALID_HANDLE_VALUE && !have)
                {
                    _snwprintf(path, MAX_PATH, L"%s%s\\%s", exedir, dirs[d],
                               fd.cFileName);
                    // 1 to 16 MB (the carts are 2 to 8 MB)
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                     && fd.nFileSizeHigh == 0 && fd.nFileSizeLow >= 0x100000
                     && fd.nFileSizeLow <= 0x1000000
                     && IsCartDoomRom(path, fd.nFileSizeLow))
                    {
                        wcscpy(games[numgames].path, path);
                        wcscpy(games[numgames].name, carts[x].name);
                        games[numgames].mission = carts[x].mission;
                        numgames++;
                        have = TRUE;
                    }
                    else if (!FindNextFileW(h, &fd))
                    {
                        break;
                    }
                }
                if (h != INVALID_HANDLE_VALUE)
                {
                    FindClose(h);
                }
            }
        }
    }

    // SNES Doom cartridge ROMs, beside the game or in its mods folder
    {
        static const wchar_t *const dirs[] = { L"", L"\\mods" };
        static const wchar_t *const exts[] = { L"*.sfc", L"*.smc" };
        int d, x;
        BOOL have = FALSE;

        for (d = 0; d < 2 && !have; d++)
        {
            for (x = 0; x < 2 && !have && numgames < 31; x++)
            {
                wchar_t pattern[MAX_PATH], path[MAX_PATH];
                WIN32_FIND_DATAW fd;
                HANDLE h;

                _snwprintf(pattern, MAX_PATH, L"%s%s\\%s", exedir, dirs[d],
                           exts[x]);
                h = FindFirstFileW(pattern, &fd);
                while (h != INVALID_HANDLE_VALUE && !have)
                {
                    _snwprintf(path, MAX_PATH, L"%s%s\\%s", exedir, dirs[d],
                               fd.cFileName);
                    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                     && IsSnesRom(path))
                    {
                        wcscpy(games[numgames].path, path);
                        wcscpy(games[numgames].name, L"SNES Doom (cartridge)");
                        games[numgames].mission = M_SNES;
                        numgames++;
                        have = TRUE;
                    }
                    else if (!FindNextFileW(h, &fd))
                    {
                        break;
                    }
                }
                if (h != INVALID_HANDLE_VALUE)
                {
                    FindClose(h);
                }
            }
        }
    }

    // A PlayStation Doom disc picked with the ... button
    {
        wchar_t disc[MAX_PATH];
        int k;
        BOOL have = FALSE;

        IniGet(L"psxdisc", disc, MAX_PATH, L"");
        for (k = 0; k < numgames; k++)
        {
            have |= games[k].mission == M_PSX
                  && !EndsWithI(games[k].path, L".wad");
        }
        if (!have && disc[0] && GetFileAttributesW(disc) != INVALID_FILE_ATTRIBUTES)
        {
            wcscpy(games[numgames].path, disc);
            wcscpy(games[numgames].name, L"PlayStation Doom");
            games[numgames].mission = M_PSX;
            numgames++;
        }
    }

    AddAlphaGames();

    // GZDoom-family games: in the mods folder and beside each engine.
    _snwprintf(exe, MAX_PATH, L"%s\\mods", exedir);
    AddIpk3Games(exe);
    for (n = 1; n < (DWORD) numengines; n++)
    {
        DirOf(engines[n].path, exe);
        AddIpk3Games(exe);
    }
    nearby = numgames;
    for (i = 0; i < numaway; i++)
    {
        if (away[i].mission == M_ENGINE)
        {
            DirOf(away[i].path, exe);
            AddIpk3Games(exe);
        }
    }
    TidyGames(nearby);
}

static int CompareMods(const void *a, const void *b)
{
    return _wcsicmp(((const mod_t *) a)->file, ((const mod_t *) b)->file);
}

static mod_t *FindMod(const wchar_t *file)
{
    int i;

    for (i = 0; i < nummods; i++)
    {
        if (!_wcsicmp(mods[i].file, file))
        {
            return &mods[i];
        }
    }
    return NULL;
}

// A whole game rather than a mod: a WAD converted from the PlayStation
// disc (it is in the Game list), an IWAD, or Doom 64's.
static BOOL IsGameWad(const wchar_t *file)
{
    wchar_t path[MAX_PATH];
    char id[4] = "";
    DWORD got;
    wad_t w;
    BOOL yes;
    int map;

    if (!EndsWithI(file, L".wad"))
    {
        return FALSE;
    }
    _snwprintf(path, MAX_PATH, L"%s\\mods\\%s", exedir, file);
    path[MAX_PATH - 1] = 0;
    if (!WadOpen(path, &w))
    {
        return FALSE;
    }
    SetFilePointer(w.f, 0, NULL, FILE_BEGIN);
    if (!ReadFile(w.f, id, 4, &got, NULL))
    {
        id[0] = 0;
    }
    map = WadFind(&w, "MAP01");
    yes = WadFind(&w, "PSXCONV") >= 0
       || (!memcmp(id, "IWAD", 4)
        && ((WadFind(&w, "PLAYPAL") >= 0 && WadFind(&w, "TEXTURE1") >= 0)
         || (map >= 0 && w.dir[map].size > 0)));   // Doom 64: maps in lumps
    WadClose(&w);
    return yes;
}

// The mods folder; saved order first ("1:a.wad|0:b.deh"), new files after.
static void FindMods(void)
{
    wchar_t pattern[MAX_PATH], saved[8192];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    mod_t found[256];
    int numfound = 0, i;
    wchar_t *p, *ctx = NULL;

    _snwprintf(pattern, MAX_PATH, L"%s\\mods\\*", exedir);
    h = FindFirstFileW(pattern, &fd);
    while (h != INVALID_HANDLE_VALUE && numfound < 256)
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
         && (EndsWithI(fd.cFileName, L".wad") || IsDeh(fd.cFileName)
          || IsPk(fd.cFileName)) && !IsGameWad(fd.cFileName))
        {
            wcsncpy(found[numfound].file, fd.cFileName, MAX_PATH - 1);
            found[numfound].file[MAX_PATH - 1] = 0;
            found[numfound].on = FALSE;
            found[numfound].zscript = -1;
            numfound++;
        }
        if (!FindNextFileW(h, &fd))
        {
            break;
        }
    }
    if (h != INVALID_HANDLE_VALUE)
    {
        FindClose(h);
    }
    qsort(found, numfound, sizeof(found[0]), CompareMods);

    nummods = 0;
    IniGet(L"mods", saved, 8192, L"");
    for (p = wcstok_s(saved, L"|", &ctx); p != NULL; p = wcstok_s(NULL, L"|", &ctx))
    {
        const BOOL on = p[0] == L'1';
        const wchar_t *file = p[0] && p[1] == L':' ? p + 2 : p;

        for (i = 0; i < numfound; i++)
        {
            if (!_wcsicmp(found[i].file, file) && FindMod(file) == NULL)
            {
                mods[nummods] = found[i];
                mods[nummods].on = on;
                nummods++;
            }
        }
    }
    for (i = 0; i < numfound; i++)
    {
        if (FindMod(found[i].file) == NULL)
        {
            mods[nummods++] = found[i];
        }
    }
}

// ---------------------------------------------------------------------
// Filling the controls

typedef struct { const wchar_t *label, *name; } version_t;

static const version_t v_doom[] = {
    {L"Automatic", L""}, {L"1.0", L"1.0"}, {L"1.1", L"1.1"}, {L"1.2", L"1.2"},
    {L"1.666", L"1.666"}, {L"1.9", L"1.9"}, {L"Ultimate Doom", L"ultimate"},
    {NULL, NULL}
};
static const version_t v_doom2[] = {
    {L"Automatic", L""}, {L"1.666", L"1.666"}, {L"1.9", L"1.9"}, {NULL, NULL}
};
static const version_t v_final[] = {
    {L"Automatic", L""}, {L"Final Doom", L"final"},
    {L"Final Doom (alt)", L"final2"}, {NULL, NULL}
};
static const version_t v_auto[] = { {L"Automatic", L""}, {NULL, NULL} };
// Hexen: the box picks the class (-class), not a version
static const version_t v_hexen[] = {
    {L"Fighter", L"0"}, {L"Cleric", L"1"}, {L"Mage", L"2"}, {NULL, NULL}
};

static const version_t *Versions(void)
{
    const int g = CurrentGame();

    switch (g >= 0 ? games[g].mission : -1)
    {
        case M_DOOM:  return v_doom;
        case M_DOOM2: return v_doom2;
        case M_TNT:
        case M_PLUT:  return v_final;
        case M_HEXEN:
        case M_HEXDD: return v_hexen;
        default:      return v_auto;
    }
}

static void FillVersions(const wchar_t *want)
{
    const version_t *v = Versions();
    int i, sel = 0;

    SendMessageW(w_version, CB_RESETCONTENT, 0, 0);
    for (i = 0; v[i].label != NULL; i++)
    {
        SendMessageW(w_version, CB_ADDSTRING, 0, (LPARAM) v[i].label);
        if (want != NULL && !_wcsicmp(v[i].name, want))
        {
            sel = i;
        }
    }
    SendMessageW(w_version, CB_SETCURSEL, sel, 0);
}

static void FillLevels(const char *want)
{
    int i, sel = 0;
    wchar_t text[160];

    SendMessageW(w_level, CB_RESETCONTENT, 0, 0);
    SendMessageW(w_level, CB_ADDSTRING, 0, (LPARAM) L"Title screen (no level)");
    for (i = 0; i < numlevels; i++)
    {
        wchar_t map[16];

        Utf8ToWide(levels[i].map, map, 16);
        if (levels[i].title[0])
        {
            _snwprintf(text, 160, L"%s: %s%s", map, levels[i].title,
                       levels[i].from_mod ? L"  (mod)" : L"");
        }
        else
        {
            _snwprintf(text, 160, L"%s%s", map,
                       levels[i].from_mod ? L"  (mod)" : L"");
        }
        text[159] = 0;
        SendMessageW(w_level, CB_ADDSTRING, 0, (LPARAM) text);
        if (want != NULL && !_stricmp(levels[i].map, want))
        {
            sel = i + 1;
        }
    }
    SendMessageW(w_level, CB_SETCURSEL, sel, 0);
}

static void FillMods(int focus)
{
    int i;

    filling = TRUE;
    SendMessageW(w_mods, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < nummods; i++)
    {
        LVITEMW it;

        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = mods[i].file;
        SendMessageW(w_mods, LVM_INSERTITEMW, 0, (LPARAM) &it);
        ListView_SetCheckState(w_mods, i, mods[i].on);
    }
    if (focus >= 0 && focus < nummods)
    {
        ListView_SetItemState(w_mods, focus, LVIS_SELECTED | LVIS_FOCUSED,
                              LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(w_mods, focus, FALSE);
    }
    filling = FALSE;
}

// ---------------------------------------------------------------------
// The command line

static wchar_t command[8192];

static void Append(const wchar_t *s, BOOL quote)
{
    const size_t n = wcslen(command);

    _snwprintf(command + n, 8192 - n, quote ? L" \"%s\"" : L" %s", s);
    command[8191] = 0;
}

static void CurrentLevel(char *map)
{
    const int l = (int) SendMessageW(w_level, CB_GETCURSEL, 0, 0) - 1;

    map[0] = 0;
    if (l >= 0 && l < numlevels)
    {
        strcpy(map, levels[l].map);
    }
}

// PlayStation Doom in a GZDoom-family engine: Doom II's IWAD, the
// converted WAD and the companion (UDMF maps, MAPINFO, fire sky) that
// Daniel DOOM writes from it before the engine starts.
// Where the game of a mission is, whether it is in the list or was left
// out of it (the console versions need the PC game's WAD); NULL if there
// is none.
static const wchar_t *GamePath(int mission)
{
    int i;

    for (i = 0; i < numgames; i++)
    {
        if (games[i].mission == mission)
        {
            return games[i].path;
        }
    }
    for (i = 0; i < numaway; i++)
    {
        if (away[i].mission == mission)
        {
            return away[i].path;
        }
    }
    return NULL;
}

static void PsxConvertedPath(int g, wchar_t *out)
{
    if (EndsWithI(games[g].path, L".wad"))
    {
        wcscpy(out, games[g].path);
    }
    else
    {
        _snwprintf(out, MAX_PATH, L"%s\\psxdoom-converted.wad", exedir);
        out[MAX_PATH - 1] = 0;
    }
}

static void PsxCompanionPath(wchar_t *out)
{
    _snwprintf(out, MAX_PATH, L"%s\\psxdoom-uzdoom.wad", exedir);
    out[MAX_PATH - 1] = 0;
}

static BOOL FileTime(const wchar_t *path, FILETIME *t)
{
    WIN32_FILE_ATTRIBUTE_DATA a;

    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a))
    {
        return FALSE;
    }
    *t = a.ftLastWriteTime;
    return TRUE;
}

// Build the arguments; returns the game program to run.
static void FindPsxDisc(void);
static void FindEngine(void);

static const wchar_t *BuildCommand(void)
{
    static wchar_t exe[MAX_PATH];
    const int g = CurrentGame();
    const version_t *v = Versions();
    int i, pass, ver;
    char map[16];
    wchar_t buf[MAX_PATH];

    command[0] = 0;
    if (g < 0)
    {
        return NULL;
    }
    if (CurrentEngine() > 0)
    {
        wcscpy(exe, engines[CurrentEngine()].path);
    }
    else
    {
        _snwprintf(exe, MAX_PATH, L"%s\\%s", exedir,
                   games[g].mission == M_HERETIC ? HERETIC_EXE
                   : IS_RAVEN(games[g].mission) ? HEXEN_EXE : GAME_EXE);
    }
    _snwprintf(command, 8192, L"\"%s\"", exe);
    if (CurrentEngine() > 0 && games[g].mission == M_PSX && GamePath(M_DOOM2) != NULL)
    {
        Append(L"-iwad", FALSE);
        Append(GamePath(M_DOOM2), TRUE);
        Append(L"-file", FALSE);
        PsxConvertedPath(g, buf);
        Append(buf, TRUE);
        PsxCompanionPath(buf);
        Append(buf, TRUE);
    }
    else if (IS_CART(games[g].mission))
    {
        // The cartridge's levels and art; menus, music and sounds from DOOM2.WAD
        Append(L"-iwad", FALSE);
        Append(GamePath(M_DOOM2), TRUE);
        Append(games[g].mission == M_32X ? L"-32x"
               : games[g].mission == M_GBA ? L"-gba" : L"-jaguar", FALSE);
        Append(games[g].path, TRUE);
    }
    else if (games[g].mission == M_HEXDD)
    {
        // Deathkings is an add-on: Hexen's IWAD with hexdd.wad over it
        Append(L"-iwad", FALSE);
        Append(GamePath(M_HEXEN) != NULL ? GamePath(M_HEXEN) : L"HEXEN.WAD", TRUE);
        Append(L"-file", FALSE);
        Append(games[g].path, TRUE);
    }
    else if (IS_ALPHA(games[g].mission))
    {
        // the alpha's maps and look; the game itself is DOOM.WAD's
        Append(L"-iwad", FALSE);
        Append(GamePath(M_DOOM) != NULL ? GamePath(M_DOOM) : L"DOOM.WAD", TRUE);
        Append(L"-alpha", FALSE);
        Append(games[g].path, TRUE);
    }
    else if (games[g].mission == M_SNES)
    {
        // The cartridge's levels; the art and sounds still come from DOOM.WAD
        Append(L"-iwad", FALSE);
        Append(GamePath(M_DOOM), TRUE);
        Append(L"-snes", FALSE);
        Append(games[g].path, TRUE);
    }
    else
    {
        Append(games[g].mission == M_PSX && !EndsWithI(games[g].path, L".wad")
               ? L"-psx" : L"-iwad", FALSE);
        Append(games[g].path, TRUE);
    }
    ver = (int) SendMessageW(w_version, CB_GETCURSEL, 0, 0);
    if (v == v_hexen)
    {
        // Hexen: the player class, in Daniel DOOM's Hexen and in GZDoom
        if (ver >= 0 && v[ver].label != NULL)
        {
            Append(CurrentEngine() == 0 ? L"-class" : L"+playerclass", FALSE);
            Append(CurrentEngine() == 0 ? v[ver].name
                   : ver == 0 ? L"fighter" : ver == 1 ? L"cleric" : L"mage", FALSE);
        }
    }
    else if (CurrentEngine() == 0 && ver > 0 && v[ver].label != NULL
     && v[ver].name[0])
    {
        Append(L"-gameversion", FALSE);
        Append(v[ver].name, FALSE);
    }
    for (pass = 0; pass < 2; pass++)
    {
        BOOL first = TRUE;

        for (i = 0; i < nummods; i++)
        {
            if (!mods[i].on || IsDeh(mods[i].file) != (pass == 1))
            {
                continue;
            }
            if (first)
            {
                Append(pass == 0 ? L"-file" : L"-deh", FALSE);
                first = FALSE;
            }
            ModPath(&mods[i], buf);
            Append(buf, TRUE);
        }
    }
    CurrentLevel(map);
    if (map[0] && CurrentEngine() > 0)
    {
        // GZDoom and friends take any level name.
        _snwprintf(buf, MAX_PATH, L"+map %S -skill %d", map,
                   (int) SendMessageW(w_skill, CB_GETCURSEL, 0, 0) + 1);
        Append(buf, FALSE);
    }
    else if (map[0] == 'E')
    {
        _snwprintf(buf, MAX_PATH, L"-warp %c %S -skill %d", map[1], map + 3,
                   (int) SendMessageW(w_skill, CB_GETCURSEL, 0, 0) + 1);
        Append(buf, FALSE);
    }
    else if (map[0] == 'M')
    {
        _snwprintf(buf, MAX_PATH, L"-warp %d -skill %d", atoi(map + 3),
                   (int) SendMessageW(w_skill, CB_GETCURSEL, 0, 0) + 1);
        Append(buf, FALSE);
    }
    if (SendMessageW(w_fast, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        Append(L"-fast", FALSE);
    }
    if (SendMessageW(w_respawn, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        Append(L"-respawn", FALSE);
    }
    if (SendMessageW(w_nomonsters, BM_GETCHECK, 0, 0) == BST_CHECKED)
    {
        Append(L"-nomonsters", FALSE);
    }
    if (CurrentEngine() == 0)
    {
        Append(SendMessageW(w_hard, BM_GETCHECK, 0, 0) == BST_CHECKED
               ? L"-hardware" : L"-software", FALSE);
    }
    // [Daniel DOOM] split screen and bots
    if (IsWindowEnabled(w_players))
    {
        const int pm = (int) SendMessageW(w_players, CB_GETCURSEL, 0, 0);

        if (pm > 0 && pm < (int) (sizeof(player_modes) / sizeof(player_modes[0])))
        {
            Append(player_modes[pm].args, FALSE);
        }
    }
    GetWindowTextW(w_args, buf, MAX_PATH);
    if (buf[0])
    {
        Append(buf, FALSE);
    }
    return exe;
}

// Whether a WAD has a DECORATE or ZSCRIPT lump, or maps in UDMF.
static BOOL WadHasActors(const wchar_t *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, 0, NULL);
    unsigned char head[12];
    unsigned char *dir = NULL;
    DWORD got = 0, num, at, i;
    BOOL found = FALSE;

    if (f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    if (ReadFile(f, head, 12, &got, NULL) && got == 12
     && (!memcmp(head, "PWAD", 4) || !memcmp(head, "IWAD", 4)))
    {
        num = head[4] | head[5] << 8 | head[6] << 16 | (DWORD) head[7] << 24;
        at = head[8] | head[9] << 8 | head[10] << 16 | (DWORD) head[11] << 24;
        if (num < 1000000 && (dir = malloc(num * 16 + 1)) != NULL
         && SetFilePointer(f, (LONG) at, NULL, FILE_BEGIN) == at
         && ReadFile(f, dir, num * 16, &got, NULL) && got == num * 16)
        {
            for (i = 0; i < num && !found; i++)
            {
                const char *name = (const char *) dir + i * 16 + 8;

                found = !_strnicmp(name, "ZSCRIPT", 8)
                     || !_strnicmp(name, "DECORATE", 8)
                     || !_strnicmp(name, "TEXTMAP", 8);
            }
        }
    }
    free(dir);
    CloseHandle(f);
    return found;
}

// A ticked mod with DECORATE or ZScript, which Daniel DOOM loads without
// its actors, or NULL.
static const mod_t *ActorMod(void)
{
    int i;

    for (i = 0; i < nummods; i++)
    {
        if (mods[i].on && !IsDeh(mods[i].file) && !IsPk7(mods[i].file))
        {
            if (mods[i].zscript < 0)
            {
                wchar_t path[MAX_PATH];

                ModPath(&mods[i], path);
                mods[i].zscript = IsPk(mods[i].file) ? ZipHasActors(path)
                                                     : WadHasActors(path);
            }
            if (mods[i].zscript)
            {
                return &mods[i];
            }
        }
    }
    return NULL;
}

// Write the companion unless it is newer than the converted WAD and the
// game program.  FALSE if that failed.
static BOOL MakePsxCompanion(int g)
{
    wchar_t conv[MAX_PATH], comp[MAX_PATH], exe[MAX_PATH];
    wchar_t cmd[MAX_PATH * 4];
    FILETIME tc, tw, te;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HCURSOR old;

    PsxConvertedPath(g, conv);
    PsxCompanionPath(comp);
    _snwprintf(exe, MAX_PATH, L"%s\\%s", exedir, GAME_EXE);
    if (FileTime(comp, &tc) && FileTime(conv, &tw) && FileTime(exe, &te)
     && CompareFileTime(&tc, &tw) > 0 && CompareFileTime(&tc, &te) > 0)
    {
        return TRUE;
    }
    _snwprintf(cmd, MAX_PATH * 4,
               L"\"%s\" -nolauncher -nogui %s \"%s\" -makeuzdoom \"%s\"",
               exe, EndsWithI(games[g].path, L".wad") ? L"-iwad" : L"-psx",
               games[g].path, comp);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL,
                       exedir, &si, &pi))
    {
        WaitForSingleObject(pi.hProcess, 300000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    SetCursor(old);
    return FileTime(comp, &tc) && FileTime(conv, &tw);
}

// Why the chosen game, mods and engine can not go together, or NULL.
static const wchar_t *Blocked(void)
{
    const int g = CurrentGame();
    const BOOL ext = CurrentEngine() > 0;
    int i;

    if (g < 0)
    {
        return NULL;
    }
    if (ext && games[g].mission == M_PSX && GamePath(M_DOOM2) == NULL)
    {
        return L"PlayStation Doom in GZDoom or UZDoom needs DOOM2.WAD "
               L"beside the launcher: add it, or set Engine to Daniel DOOM.";
    }
    if (games[g].mission == M_SNES && GamePath(M_DOOM) == NULL)
    {
        return L"SNES Doom needs DOOM.WAD (the Ultimate or registered one) "
               L"beside the launcher.";
    }
    if (IS_CART(games[g].mission) && GamePath(M_DOOM2) == NULL)
    {
        return L"Jaguar, 32X and GBA Doom need DOOM2.WAD beside the launcher.";
    }
    if (ext && IS_CART(games[g].mission))
    {
        return L"Jaguar, 32X and GBA Doom only run in Daniel DOOM: set Engine "
               L"to Daniel DOOM.";
    }
    if (ext && games[g].mission == M_SNES)
    {
        return L"SNES Doom only runs in Daniel DOOM: set Engine to Daniel DOOM.";
    }
    if (IS_ALPHA(games[g].mission) && GamePath(M_DOOM) == NULL)
    {
        return L"The alphas' maps are played with DOOM.WAD (the Ultimate or "
               L"registered one): put it beside the launcher.";
    }
    if (ext && IS_ALPHA(games[g].mission))
    {
        return L"The alphas' maps only run in Daniel DOOM: set Engine to "
               L"Daniel DOOM.";
    }
    if (!ext && games[g].mission == M_IPK3)
    {
        return L"This game needs GZDoom or UZDoom: pick one under Engine "
               L"(or ... to find one).";
    }
    for (i = 0; !ext && i < nummods; i++)
    {
        if (mods[i].on && IsPk7(mods[i].file))
        {
            return L"Ticked .pk7 mods need GZDoom or UZDoom: pick one under "
                   L"Engine.";
        }
    }
    return NULL;
}

static void UpdateState(void)
{
    const int g = CurrentGame();
    const BOOL ext = CurrentEngine() > 0;
    const BOOL doom = g >= 0;
    const wchar_t *blocked = Blocked();
    char map[16];
    wchar_t text[MAX_PATH * 2 + 16];

    CurrentLevel(map);
    EnableWindow(w_version, doom && (!ext || (g >= 0 && (games[g].mission == M_HEXEN
                                             || games[g].mission == M_HEXDD)))
                            && games[g].mission != M_IPK3
                            && games[g].mission != M_PSX
                            && games[g].mission != M_SNES
                            && !IS_CART(games[g].mission));
    EnableWindow(w_level, doom);
    EnableWindow(w_skill, doom && map[0] != 0);
    EnableWindow(w_players, doom && !ext);
    // Heretic and Hexen: the software renderer only
    EnableWindow(w_soft, doom && !ext);
    EnableWindow(w_hard, doom && !ext);
    EnableWindow(w_fast, doom);
    SetWindowTextW(w_versionlabel, g >= 0 && (games[g].mission == M_HEXEN
                   || games[g].mission == M_HEXDD) ? L"Class" : L"Version");
    EnableWindow(w_respawn, doom);
    EnableWindow(w_nomonsters, doom);
    EnableWindow(w_mods, doom);
    EnableWindow(w_args, doom);
    EnableWindow(w_play, g >= 0 && blocked == NULL);

    BuildCommand();
    SetWindowTextW(w_command, command);
    if (g < 0)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"No games found: put DOOM.WAD, "
                   L"DOOM2.WAD, TNT.WAD, PLUTONIA.WAD, HERETIC.WAD or HEXEN.WAD in %s", exedir);
    }
    else if (blocked != NULL)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"%s", blocked);
    }
    else if (!ext && ActorMod() != NULL)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"%s: maps, art and sounds only "
                   L"(its ZScript/DECORATE needs UZDoom)",
                   ActorMod()->file);
    }
    else if (ext && games[g].mission == M_PSX)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"PlayStation Doom in %s, with psxdoom-uzdoom.wad",
                   engines[CurrentEngine()].name);
    }
    else if (ext && games[g].mission != M_IPK3
          && games[g].mission != M_HERETIC && games[g].mission != M_HEXEN
          && games[g].mission != M_HEXDD)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"%s%s%s: no Multiplayer page",
                   engines[CurrentEngine()].name,
                   ActorMod() != NULL ? L", for " : L"",
                   ActorMod() != NULL ? ActorMod()->file : L"");
    }
    else if (ext)
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"%s, run by %s", games[g].path,
                   engines[CurrentEngine()].name);
    }
    else
    {
        _snwprintf(text, MAX_PATH * 2 + 16, L"%s", games[g].path);
    }
    text[MAX_PATH * 2 + 15] = 0;
    SetWindowTextW(w_path, text);
    InvalidateRect(w_picture, NULL, FALSE);
}

static void GameChanged(const wchar_t *want_version, const char *want_level)
{
    char map[16];

    if (want_level == NULL)
    {
        CurrentLevel(map);
        want_level = map;
    }
    FillVersions(want_version);
    ScanLevels();
    FillLevels(want_level);
    UpdateState();
}

// ---------------------------------------------------------------------
// Saving and starting

static void SaveSettings(void)
{
    const int g = CurrentGame();
    const version_t *v = Versions();
    wchar_t buf[8192], args[MAX_PATH];
    char map[16];
    int i, ver;

    if (g >= 0)
    {
        IniSet(L"game", games[g].path);
    }
    IniSet(L"engine", engines[CurrentEngine()].path);
    IniSetInt(L"engine_picked", engine_picked);
    ver = (int) SendMessageW(w_version, CB_GETCURSEL, 0, 0);
    IniSet(L"version", ver >= 0 && v[ver].label != NULL ? v[ver].name : L"");
    CurrentLevel(map);
    _snwprintf(buf, 64, L"%S", map);
    IniSet(L"level", buf);
    IniSetInt(L"skill", (int) SendMessageW(w_skill, CB_GETCURSEL, 0, 0) + 1);
    IniSetInt(L"players", (int) SendMessageW(w_players, CB_GETCURSEL, 0, 0));
    IniSetInt(L"hardware", SendMessageW(w_hard, BM_GETCHECK, 0, 0) == BST_CHECKED);
    IniSetInt(L"fast", SendMessageW(w_fast, BM_GETCHECK, 0, 0) == BST_CHECKED);
    IniSetInt(L"respawn", SendMessageW(w_respawn, BM_GETCHECK, 0, 0) == BST_CHECKED);
    IniSetInt(L"nomonsters", SendMessageW(w_nomonsters, BM_GETCHECK, 0, 0) == BST_CHECKED);
    buf[0] = 0;
    for (i = 0; i < nummods; i++)
    {
        const size_t n = wcslen(buf);

        _snwprintf(buf + n, 8192 - n, L"%s%d:%s", i ? L"|" : L"",
                   mods[i].on ? 1 : 0, mods[i].file);
    }
    buf[8191] = 0;
    IniSet(L"mods", buf);
    GetWindowTextW(w_args, args, MAX_PATH);
    IniSet(L"args", args);
}

// ---------------------------------------------------------------------
// The included UZDoom gets the settings made in Daniel DOOM: a file of
// console commands beside it, which it runs when they have changed (so
// that what is changed in UZDoom's own menus stays).

static char *cfg_text[2];       // daniel-doom.cfg and default.cfg

static const char *CfgFind(const char *name)
{
    const size_t n = strlen(name);
    int i;

    for (i = 0; i < 2; i++)
    {
        const char *p = cfg_text[i];

        while (p != NULL && *p)
        {
            if (!strncmp(p, name, n) && (p[n] == ' ' || p[n] == '\t'))
            {
                return p + n + strspn(p + n, " \t");
            }
            p = strchr(p, '\n');
            if (p != NULL)
            {
                p++;
            }
        }
    }
    return NULL;
}

static int CfgInt(const char *name, int def)
{
    const char *p = CfgFind(name);

    return p != NULL && *p != '"' ? atoi(p) : def;
}

static double CfgFloat(const char *name, double def)
{
    const char *p = CfgFind(name);

    return p != NULL && *p != '"' ? atof(p) : def;
}

// UZDoom's name of a key, from the scan code in the config.
static const char *KeyName(int code)
{
    static const char *const names[] = {
        NULL, NULL, "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=",
        "backspace", "tab", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p",
        "[", "]", "enter", "ctrl", "a", "s", "d", "f", "g", "h", "j", "k", "l",
        ";", "'", NULL, "shift", "\\", "z", "x", "c", "v", "b", "n",
        "m", ",", ".", "/", "rshift", "kp*", "alt", "space", "capslock", "f1",
        "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "pause",
        "scroll", "home", "uparrow", "pgup", "kp-", "leftarrow", "kp5",
        "rightarrow", "kp+", "end", "downarrow", "pgdn", "ins", "del", NULL,
        NULL, NULL, "f11", "f12"
    };

    return code > 0 && code < (int) (sizeof(names) / sizeof(names[0]))
         ? names[code] : NULL;
}

// ... and of a controller button, from the one a joyb_ setting names.
static const char *PadName(const char *setting)
{
    static const char *const names[] = {
        "pad_a", "pad_b", "pad_x", "pad_y", "pad_back", "guide", "pad_start",
        "lthumb", "rthumb", "lshoulder", "rshoulder", "dpadup", "dpaddown",
        "dpadleft", "dpadright"
    };
    char phys[40];
    int b = CfgInt(setting, -1);

    if (b < 0)
    {
        return NULL;
    }
    snprintf(phys, 40, "joystick_physical_button%d", b);
    b = CfgInt(phys, -1);
    return b == 21 ? "ltrigger" : b == 22 ? "rtrigger"
         : b >= 0 && b < 15 ? names[b] : NULL;
}

static void WriteBind(char *out, size_t max, const char *key, const char *cmd)
{
    const size_t n = strlen(out);

    if (key != NULL && n + 64 < max)
    {
        snprintf(out + n, max - n, "bind \"%s\" \"%s\"\r\n",
                  !strcmp(key, "\\") ? "\\\\" : key, cmd);
    }
}

static void WriteSet(char *out, size_t max, const char *cvar, double value)
{
    const size_t n = strlen(out);

    if (n + 64 < max)
    {
        snprintf(out + n, max - n, "%s %g\r\n", cvar, value);
    }
}

// Write the commands to OUT.
static void EngineSettings(char *out, size_t max)
{
    static const struct { const char *setting, *cmd; } keys[] = {
        {"key_up", "+forward"}, {"key_alt_up", "+forward"},
        {"key_down", "+back"}, {"key_alt_down", "+back"},
        {"key_strafeleft", "+moveleft"}, {"key_alt_strafeleft", "+moveleft"},
        {"key_straferight", "+moveright"}, {"key_alt_straferight", "+moveright"},
        {"key_left", "+left"}, {"key_right", "+right"},
        {"key_strafe", "+strafe"}, {"key_speed", "+speed"},
        {"key_fire", "+attack"}, {"key_use", "+use"}, {"key_jump", "+jump"},
        {"key_crouch", "+crouch"}, {"key_lookup", "+lookup"},
        {"key_lookdown", "+lookdown"}, {"key_lookcenter", "centerview"},
        {"key_weapon1", "slot 1"}, {"key_weapon2", "slot 2"},
        {"key_weapon3", "slot 3"}, {"key_weapon4", "slot 4"},
        {"key_weapon5", "slot 5"}, {"key_weapon6", "slot 6"},
        {"key_weapon7", "slot 7"}, {"key_weapon8", "slot 8"},
        {"key_prevweapon", "weapprev"}, {"key_nextweapon", "weapnext"},
        {"key_toggleautorun", "toggle cl_run"}, {"key_map_toggle", "togglemap"},
    };
    static const struct { const char *setting, *cmd; } mouse[] = {
        {"mouseb_fire", "+attack"}, {"mouseb_use", "+use"},
        {"mouseb_forward", "+forward"}, {"mouseb_backward", "+back"},
        {"mouseb_strafe", "+strafe"}, {"mouseb_speed", "+speed"},
        {"mouseb_jump", "+jump"}, {"mouseb_strafeleft", "+moveleft"},
        {"mouseb_straferight", "+moveright"},
        {"mouseb_prevweapon", "weapprev"}, {"mouseb_nextweapon", "weapnext"},
    };
    static const char *const mousenames[] = {
        "mouse1", "mouse2", "mouse3", "mwheelup", "mwheeldown", "mouse4", "mouse5"
    };
    static const struct { const char *setting, *cmd; } pad[] = {
        {"joyb_fire", "+attack"}, {"joyb_use", "+use"},
        {"joyb_jump", "+jump"}, {"joyb_crouch", "+crouch"},
        {"joyb_speed", "+speed"}, {"joyb_strafe", "+strafe"},
        {"joyb_strafeleft", "+moveleft"}, {"joyb_straferight", "+moveright"},
        {"joyb_prevweapon", "weapprev"}, {"joyb_nextweapon", "weapnext"},
        {"joyb_menu_activate", "menu_main"}, {"joyb_toggle_automap", "togglemap"},
    };
    const double accel = CfgFloat("mouse_acceleration", 2.0);
    // Doom turns 8/65536 of a circle for each count at sensitivity 5;
    // UZDoom 16 for each at 1.  Half of the speed-up of fast moves goes in,
    // as UZDoom has none.
    const double scale = 0.05 * (accel > 1.0 ? (1.0 + accel) / 2.0 : 1.0);
    const char *sf;
    char path[MAX_PATH];
    int i;

    out[0] = 0;
    for (i = 0; i < (int) (sizeof(keys) / sizeof(keys[0])); i++)
    {
        WriteBind(out, max, KeyName(CfgInt(keys[i].setting, 0)), keys[i].cmd);
    }
    for (i = 0; i < (int) (sizeof(mouse) / sizeof(mouse[0])); i++)
    {
        const int b = CfgInt(mouse[i].setting, -1);

        WriteBind(out, max, b >= 0 && b < 7 ? mousenames[b] : NULL, mouse[i].cmd);
    }
    for (i = 0; i < (int) (sizeof(pad) / sizeof(pad[0])); i++)
    {
        WriteBind(out, max, PadName(pad[i].setting), pad[i].cmd);
    }
    WriteSet(out, max, "m_sensitivity_x",
             (CfgInt("mouse_sensitivity", 5) + 5) * scale);
    WriteSet(out, max, "m_sensitivity_y",
             (CfgInt("mouse_sensitivity_y", 5) + 5) * scale);
    WriteSet(out, max, "invertmouse", CfgInt("mouse_y_invert", 0));
    WriteSet(out, max, "freelook", CfgInt("crispy_mouselook", 1) != 0);
    WriteSet(out, max, "cl_run", CfgInt("joyb_speed", 0) >= 20
                              || CfgInt("key_speed", 0) >= 128);
    WriteSet(out, max, "snd_sfxvolume", CfgInt("sfx_volume", 8) / 15.0);
    WriteSet(out, max, "snd_musicvolume", CfgInt("music_volume", 8) / 15.0);
    WriteSet(out, max, "vid_vsync", CfgInt("crispy_vsync", 1) != 0);
    WriteSet(out, max, "vid_maxfps", CfgInt("crispy_fpslimit", 0));
    WriteSet(out, max, "vid_preferbackend", CfgInt("vid_vulkan", 1) ? 1 : 0);
    WriteSet(out, max, "vk_hdr", CfgInt("vid_hdr", 0) != 0);
    WriteSet(out, max, "vk_hdr_paperwhite", CfgInt("vid_hdr_paperwhite", 200));
    WriteSet(out, max, "vid_fullscreen", CfgInt("fullscreen", 1) != 0);
    WriteSet(out, max, "crosshair", CfgInt("crispy_crosshair", 0) != 0 ? 2 : 0);
    // the same SoundFont, by its whole path
    sf = CfgFind("fsynth_sf_path");
    if (sf != NULL && *sf == '"' && sf[1] != '"')
    {
        const size_t n = strcspn(sf + 1, "\"\r\n");
        size_t k, len = strlen(out);

        if (n < sizeof(path) && len + n + 64 < max)
        {
            memcpy(path, sf + 1, n);
            path[n] = 0;
            for (k = 0; k < n; k++)
            {
                path[k] = path[k] == '\\' ? '/' : path[k];
            }
            snprintf(out + len, max - len,
                      "snd_mididevice -5\r\nfluid_patchset \"%s\"\r\n", path);
        }
    }
}

static BOOL WriteAll(const wchar_t *path, const char *text)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wrote = 0;

    if (f == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    WriteFile(f, text, (DWORD) strlen(text), &wrote, NULL);
    CloseHandle(f);
    return wrote == strlen(text);
}

// Before the included UZDoom starts: TRUE if it has settings to take over.
static BOOL PrepareOurEngine(void)
{
    static char text[16384];
    static const wchar_t *const cfgs[2] = {L"daniel-doom.cfg", L"default.cfg"};
    wchar_t path[MAX_PATH];
    char *old;
    DWORD n;
    BOOL changed = FALSE;
    int i;

    // Its settings and saves stay in its own folder.
    _snwprintf(path, MAX_PATH, L"%s\\uzdoom\\uzdoom_portable.ini", exedir);
    if (!FileExists(path))
    {
        WriteAll(path, "[GlobalSettings]\r\nqueryiwad=false\r\n");
        changed = TRUE;
    }
    for (i = 0; i < 2; i++)
    {
        _snwprintf(path, MAX_PATH, L"%s\\%s", exedir, cfgs[i]);
        cfg_text[i] = ReadAll(path, &n);
    }
    if (cfg_text[0] != NULL || cfg_text[1] != NULL)
    {
        EngineSettings(text, sizeof(text));
        _snwprintf(path, MAX_PATH, L"%s\\uzdoom\\daniel-settings.cfg", exedir);
        old = ReadAll(path, &n);
        if (old == NULL || strcmp(old, text) != 0)
        {
            changed = WriteAll(path, text);
        }
        free(old);
    }
    else
    {
        changed = FALSE;
    }
    free(cfg_text[0]);
    free(cfg_text[1]);
    cfg_text[0] = cfg_text[1] = NULL;
    return changed;
}

static void Play(void)
{
    const wchar_t *exe;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    wchar_t dir[MAX_PATH];

    exe = BuildCommand();

    if (exe == NULL)
    {
        return;
    }
    if (Blocked() != NULL)
    {
        return;
    }
    if (CurrentEngine() > 0 && games[CurrentGame()].mission == M_PSX
     && !MakePsxCompanion(CurrentGame()))
    {
        MessageBoxW(wnd, L"Daniel DOOM could not write psxdoom-uzdoom.wad "
                    L"from PlayStation Doom: see daniel-doom.log.",
                    L"Daniel DOOM Launcher", MB_ICONERROR);
        return;
    }
    SaveSettings();
    if (CurrentEngine() > 0 && IsOurEngine(engines[CurrentEngine()].path)
     && PrepareOurEngine())
    {
        Append(L"+exec daniel-settings.cfg", FALSE);
    }
    wcscpy(dir, exedir);
    if (CurrentEngine() > 0)
    {
        wchar_t waddir[MAX_PATH];
        int i;

        // Start it in its own folder, so it finds its own files and any
        // add-ons that sit beside it.  A game that is built on Doom II
        // (PSX DOOM CE) finds DOOM2.WAD through DOOMWADDIR.
        DirOf(engines[CurrentEngine()].path, dir);
        if (GetEnvironmentVariableW(L"DOOMWADDIR", waddir, MAX_PATH) == 0)
        {
            for (i = 0; i < numgames; i++)
            {
                if (games[i].mission == M_DOOM2)
                {
                    DirOf(games[i].path, waddir);
                    SetEnvironmentVariableW(L"DOOMWADDIR", waddir);
                    break;
                }
            }
        }
    }
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, command, NULL, NULL, FALSE, 0, NULL, dir, &si,
                        &pi))
    {
        wchar_t msg[MAX_PATH + 64];

        _snwprintf(msg, MAX_PATH + 64, L"Could not start %s (error %lu).",
                   exe, GetLastError());
        MessageBoxW(wnd, msg, L"Daniel DOOM Launcher", MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DestroyWindow(wnd);
}

static void FillEngines(int sel)
{
    int i;

    SendMessageW(w_engine, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < numengines; i++)
    {
        SendMessageW(w_engine, CB_ADDSTRING, 0, (LPARAM) engines[i].name);
    }
    SendMessageW(w_engine, CB_SETCURSEL, sel >= 0 && sel < numengines ? sel : 0, 0);
}

static void FillGames(const wchar_t *want)
{
    int i, k, sel = 0;
    BOOL found = FALSE;

    SendMessageW(w_game, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < numgames; i++)
    {
        SendMessageW(w_game, CB_ADDSTRING, 0, (LPARAM) games[i].name);
        if (want != NULL && want[0] && !_wcsicmp(games[i].path, want))
        {
            sel = i;
            found = TRUE;
        }
    }
    // the wanted one was a copy that is left out now: the one that is shown
    for (i = 0; want != NULL && !found && i < numaway; i++)
    {
        if (away[i].mission != M_ENGINE && !_wcsicmp(away[i].path, want))
        {
            for (k = 0; k < numgames; k++)
            {
                if (games[k].mission == away[i].mission)
                {
                    sel = k;
                }
            }
        }
    }
    SendMessageW(w_game, CB_SETCURSEL, numgames > 0 ? sel : -1, 0);
}

static void MatchEngine(void);
static void MatchEngineToMods(void);

// Look for games and engines again, and show GAME and ENGINE (paths).
static void Refill(const wchar_t *game, const wchar_t *engine)
{
    wchar_t want_game[MAX_PATH], want_engine[MAX_PATH];
    int i, e = 0;

    wcscpy(want_game, game);        // they may be in the lists that change
    wcscpy(want_engine, engine);
    FindEngines();
    for (i = 1; i < numengines; i++)
    {
        if (!_wcsicmp(engines[i].path, want_engine))
        {
            e = i;
        }
    }
    FillEngines(e);
    FindGames();
    FillGames(want_game);
    if (e == 0 && want_engine[0])
    {
        engine_picked = FALSE;      // it was taken out
    }
    MatchEngine();
    MatchEngineToMods();
    GameChanged(NULL, NULL);
}

static const wchar_t *CurrentGamePath(void)
{
    return CurrentGame() >= 0 ? games[CurrentGame()].path : L"";
}

// Take an entry out of the lists, or have it there again.
static void KeepPath(const wchar_t *path, BOOL keep)
{
    IniListSet(L"removed", path, !keep);
    IniListSet(L"kept", path, keep);
}

static void BringBack(int n)
{
    wchar_t path[MAX_PATH], dir[MAX_PATH], edir[MAX_PATH];
    const int mission = away[n].mission;
    int i;

    wcscpy(path, away[n].path);
    KeepPath(path, TRUE);
    if (mission == M_ENGINE)
    {
        engine_picked = TRUE;
        Refill(CurrentGamePath(), path);
        return;
    }
    // a GZDoom-family game with an engine of its own: that comes with it
    DirOf(path, dir);
    for (i = 0; mission == M_IPK3 && i < numaway; i++)
    {
        DirOf(away[i].path, edir);
        if (away[i].mission == M_ENGINE && !_wcsicmp(dir, edir))
        {
            KeepPath(away[i].path, TRUE);
        }
    }
    engine_picked = FALSE;
    Refill(path, engines[CurrentEngine()].path);
}

static void RemoveGame(void)
{
    const int g = CurrentGame();
    wchar_t dir[MAX_PATH], edir[MAX_PATH];
    int i;

    // a GZDoom-family game takes the engine beside it along
    DirOf(games[g].path, dir);
    for (i = 1; games[g].mission == M_IPK3 && i < numengines; i++)
    {
        DirOf(engines[i].path, edir);
        if (!IsOurEngine(engines[i].path) && !_wcsicmp(dir, edir))
        {
            KeepPath(engines[i].path, FALSE);
        }
    }
    KeepPath(games[g].path, FALSE);
    engine_picked = FALSE;
    Refill(L"", engines[CurrentEngine()].path);
}

static BOOL in_menu;

// The menu of a ... button (or a right click on its list): add, remove,
// bring back.
static void ListMenu(HWND at, BOOL engine)
{
    const HMENU m = CreatePopupMenu(), back = CreatePopupMenu();
    const wchar_t *name = NULL;
    wchar_t text[256];
    RECT r;
    int i, n = 0, cmd;

    if (engine)
    {
        if (CurrentEngine() > 0 && !IsOurEngine(engines[CurrentEngine()].path))
        {
            name = engines[CurrentEngine()].name;
        }
        AppendMenuW(m, MF_STRING, ID_M_ADDENGINE,
                    L"Add another engine (GZDoom, VKDoom, ...)...");
    }
    else
    {
        name = CurrentGame() >= 0 ? games[CurrentGame()].name : NULL;
        AppendMenuW(m, MF_STRING, ID_M_ADDDISC,
                    L"Add the PlayStation Doom disc...");
        AppendMenuW(m, MF_STRING, ID_M_ADDALPHA,
                    L"Add a Doom alpha (doom0_3, 0_4 or 0_5.zip)...");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (name != NULL)
    {
        _snwprintf(text, 256, L"Remove \"%s\" from the list", name);
    }
    else
    {
        wcscpy(text, L"Remove from the list");
    }
    text[255] = 0;
    AppendMenuW(m, name != NULL ? MF_STRING : MF_STRING | MF_GRAYED,
                engine ? ID_M_REMOVEENGINE : ID_M_REMOVEGAME, text);
    for (i = 0; i < numaway; i++)
    {
        if ((away[i].mission == M_ENGINE) == engine)
        {
            const wchar_t *p = away[i].path;

            // the end of a long path says more than its start
            p += wcslen(p) > 70 ? wcslen(p) - 70 : 0;
            _snwprintf(text, 256, L"%s   %s%s", away[i].name,
                       p > away[i].path ? L"..." : L"", p);
            text[255] = 0;
            AppendMenuW(back, MF_STRING, ID_M_BACK + i, text);
            n++;
        }
    }
    AppendMenuW(m, n ? MF_POPUP : MF_STRING | MF_GRAYED, (UINT_PTR) back,
                L"Bring back");
    GetWindowRect(at, &r);
    in_menu = TRUE;
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTBUTTON,
                         r.left, r.bottom, 0, wnd, NULL);
    in_menu = FALSE;
    DestroyMenu(m);
    if (!n)
    {
        DestroyMenu(back);
    }

    switch (cmd)
    {
        case 0:
            return;
        case ID_M_ADDDISC:
            FindPsxDisc();
            return;
        case ID_M_ADDALPHA:
            AddAlpha();
            return;
        case ID_M_ADDENGINE:
            FindEngine();
            return;
        case ID_M_REMOVEGAME:
            RemoveGame();
            return;
        case ID_M_REMOVEENGINE:
            KeepPath(engines[CurrentEngine()].path, FALSE);
            engine_picked = FALSE;
            Refill(CurrentGamePath(), L"");
            return;
        default:
            if (cmd >= ID_M_BACK && cmd < ID_M_BACK + numaway)
            {
                BringBack(cmd - ID_M_BACK);
            }
            return;
    }
}

// Pick a PlayStation Doom disc image (.cue, .bin or .iso).
static void FindPsxDisc(void)
{
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW ofn;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = wnd;
    ofn.lpstrFilter = L"PlayStation Doom disc (*.cue;*.bin;*.iso)\0"
                      L"*.cue;*.bin;*.iso\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Find your PlayStation Doom disc image";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn))
    {
        return;
    }
    IniSet(L"psxdisc", path);
    KeepPath(path, TRUE);
    Refill(path, L"");
}

// Pick a GZDoom-family program anywhere.
static void FindEngine(void)
{
    wchar_t path[MAX_PATH] = L"", saved[8192];
    OPENFILENAMEW ofn;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = wnd;
    ofn.lpstrFilter = L"GZDoom / UZDoom (*.exe)\0*.exe\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Find GZDoom, UZDoom or another ZDoom-family engine";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn))
    {
        return;
    }
    IniGet(L"engines", saved, 8192, L"");
    if (wcsstr(saved, path) == NULL && wcslen(saved) + wcslen(path) < 8000)
    {
        if (saved[0])
        {
            wcscat(saved, L"|");
        }
        wcscat(saved, path);
        IniSet(L"engines", saved);
    }
    KeepPath(path, TRUE);
    engine_picked = TRUE;
    Refill(CurrentGamePath(), path);
}

// A game only one kind of engine runs: switch to it.  A GZDoom-family
// game prefers the engine in its own folder (its add-ons sit there).
static void MatchEngine(void)
{
    const int g = CurrentGame();
    wchar_t gdir[MAX_PATH], edir[MAX_PATH];
    int i, e = -1;

    if (g < 0)
    {
        return;
    }
    if ((IS_ALPHA(games[g].mission)
      || games[g].mission == M_PSX
      || games[g].mission == M_SNES || IS_CART(games[g].mission))
     && CurrentEngine() > 0)
    {
        e = 0;
    }
    else if (games[g].mission == M_IPK3 && numengines > 1)
    {
        DirOf(games[g].path, gdir);
        for (i = 1; i < numengines && e < 0; i++)
        {
            DirOf(engines[i].path, edir);
            if (!_wcsicmp(gdir, edir))
            {
                e = i;
            }
        }
        if (e < 0 && CurrentEngine() == 0)
        {
            e = 1;
        }
    }
    if (e >= 0)
    {
        SendMessageW(w_engine, CB_SETCURSEL, e, 0);
    }
}

// Daniel DOOM plays everything but the ticked mods that need UZDoom, unless
// the player picked otherwise for this game.

static void MatchEngineToMods(void)
{
    static int last_need = -1;
    const int g = CurrentGame();
    BOOL need = FALSE;
    int i;

    if (g < 0 || IS_ALPHA(games[g].mission)
     || games[g].mission == M_SNES || IS_CART(games[g].mission)
     || games[g].mission == M_IPK3)
    {
        return;         // MatchEngine has the say
    }
    need = ActorMod() != NULL;
    for (i = 0; i < nummods; i++)
    {
        need = need || (mods[i].on && IsPk7(mods[i].file));
    }
    if (last_need >= 0 && need != last_need)
    {
        engine_picked = FALSE;
    }
    last_need = need;
    if (!engine_picked && need != (CurrentEngine() > 0)
     && (!need || numengines > 1))
    {
        SendMessageW(w_engine, CB_SETCURSEL, need, 0);
    }
}

static void MoveMod(int dir)
{
    const int i = ListView_GetNextItem(w_mods, -1, LVNI_SELECTED);
    const int j = i + dir;
    mod_t t;

    if (i < 0 || j < 0 || j >= nummods)
    {
        return;
    }
    t = mods[i];
    mods[i] = mods[j];
    mods[j] = t;
    FillMods(j);
    GameChanged(NULL, NULL);
}

// ---------------------------------------------------------------------
// Controller (XInput): D-pad / left stick moves between controls and
// changes them, A presses or ticks, Start plays, B quits.

typedef struct { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } xpad_t;
typedef struct { DWORD packet; xpad_t pad; } xstate_t;
typedef DWORD (WINAPI *xinputgetstate_t)(DWORD, xstate_t *);
static xinputgetstate_t XGetState;
static WORD pad_held;
static DWORD pad_repeat_at;

#define XB_UP    0x0001
#define XB_DOWN  0x0002
#define XB_LEFT  0x0004
#define XB_RIGHT 0x0008
#define XB_START 0x0010
#define XB_A     0x1000
#define XB_B     0x2000
#define XB_LB    0x0100
#define XB_RB    0x0200

static void InitXInput(void)
{
    static const wchar_t *dlls[] = { L"xinput1_4.dll", L"xinput1_3.dll",
                                     L"xinput9_1_0.dll" };
    int i;

    for (i = 0; i < 3 && XGetState == NULL; i++)
    {
        HMODULE m = LoadLibraryW(dlls[i]);

        if (m != NULL)
        {
            XGetState = (xinputgetstate_t) (void *) GetProcAddress(m, "XInputGetState");
        }
    }
}

static void ComboStep(HWND combo, int dir)
{
    const int n = (int) SendMessageW(combo, CB_GETCOUNT, 0, 0);
    int i = (int) SendMessageW(combo, CB_GETCURSEL, 0, 0) + dir;

    if (n <= 0)
    {
        return;
    }
    i = i < 0 ? 0 : i >= n ? n - 1 : i;
    SendMessageW(combo, CB_SETCURSEL, i, 0);
    SendMessageW(wnd, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(combo), CBN_SELCHANGE),
                 (LPARAM) combo);
}

static void FocusStep(int dir)
{
    HWND next = GetNextDlgTabItem(wnd, GetFocus(), dir < 0);

    if (next != NULL)
    {
        SetFocus(next);
    }
}

static void PadPress(WORD b)
{
    HWND f = GetFocus();

    if (in_menu)
    {
        // a ... button's menu takes keys
        const WPARAM key = b & XB_UP ? VK_UP : b & XB_DOWN ? VK_DOWN
                         : b & XB_LEFT ? VK_LEFT : b & XB_RIGHT ? VK_RIGHT
                         : b & XB_A ? VK_RETURN : b & XB_B ? VK_ESCAPE : 0;

        if (key)
        {
            PostMessageW(wnd, WM_KEYDOWN, key, 1);
            PostMessageW(wnd, WM_KEYUP, key, (LPARAM) 0xc0000001);
        }
        return;
    }
    if (b & XB_START)
    {
        Play();
        return;
    }
    if (b & XB_B)
    {
        DestroyWindow(wnd);
        return;
    }
    if (f == w_mods && (b & (XB_UP | XB_DOWN)))
    {
        const int i = ListView_GetNextItem(w_mods, -1, LVNI_FOCUSED);
        const int j = i + ((b & XB_UP) ? -1 : 1);

        if (j >= 0 && j < nummods)
        {
            ListView_SetItemState(w_mods, -1, 0, LVIS_SELECTED);
            ListView_SetItemState(w_mods, j, LVIS_SELECTED | LVIS_FOCUSED,
                                  LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(w_mods, j, FALSE);
            return;
        }
    }
    if (b & XB_UP)
    {
        FocusStep(-1);
    }
    else if (b & XB_DOWN)
    {
        FocusStep(1);
    }
    else if (b & (XB_LEFT | XB_RIGHT))
    {
        const int dir = (b & XB_LEFT) ? -1 : 1;

        if (f == w_game || f == w_version || f == w_level || f == w_skill || f == w_players
         || f == w_engine)
        {
            ComboStep(f, dir);
        }
        else if (f == w_soft || f == w_hard)
        {
            SendMessageW(dir < 0 ? w_soft : w_hard, BM_CLICK, 0, 0);
            SetFocus(dir < 0 ? w_soft : w_hard);
        }
        else
        {
            FocusStep(dir);
        }
    }
    else if (b & (XB_LB | XB_RB))
    {
        if (f == w_level || f == w_game)
        {
            ComboStep(f, (b & XB_LB) ? -10 : 10);
        }
        else if (f == w_mods)
        {
            MoveMod((b & XB_LB) ? -1 : 1);
        }
    }
    else if (b & XB_A)
    {
        if (f == w_mods)
        {
            const int i = ListView_GetNextItem(w_mods, -1, LVNI_FOCUSED);

            if (i >= 0)
            {
                ListView_SetCheckState(w_mods, i, !ListView_GetCheckState(w_mods, i));
            }
        }
        else if (f == w_game || f == w_version || f == w_level || f == w_skill || f == w_players
              || f == w_engine)
        {
            Play();
        }
        else if (f != NULL)
        {
            SendMessageW(f, BM_CLICK, 0, 0);
        }
    }
}

static void PollPad(void)
{
    xstate_t st;
    WORD now = 0;
    DWORD i;
    const DWORD t = GetTickCount();

    if (XGetState == NULL || GetForegroundWindow() != wnd)
    {
        return;
    }
    for (i = 0; i < 4; i++)
    {
        if (XGetState(i, &st) == ERROR_SUCCESS)
        {
            now |= st.pad.buttons;
            if (st.pad.ly > 16000) now |= XB_UP;
            if (st.pad.ly < -16000) now |= XB_DOWN;
            if (st.pad.lx < -16000) now |= XB_LEFT;
            if (st.pad.lx > 16000) now |= XB_RIGHT;
        }
    }
    {
        const WORD pressed = now & ~pad_held;
        const WORD dirs = now & (XB_UP | XB_DOWN | XB_LEFT | XB_RIGHT);

        pad_held = now;     // a press may open a menu, which polls as well
        if (pressed)
        {
            pad_repeat_at = t + 400;
            PadPress(pressed);
        }
        else if (dirs && t >= pad_repeat_at)
        {
            PadPress(dirs);
            pad_repeat_at = t + 90;
        }
    }
}

// ---------------------------------------------------------------------
// The window

static HWND Make(const wchar_t *cls, const wchar_t *text, DWORD style,
                 int x, int y, int w, int h, int id, HFONT f)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(w), S(h), wnd,
                             (HMENU) (INT_PTR) id, GetModuleHandleW(NULL), NULL);

    SendMessageW(c, WM_SETFONT, (WPARAM) f, TRUE);
    return c;
}

static HWND Label(const wchar_t *text, int x, int y, int w)
{
    return Make(L"STATIC", text, 0, x, y, w, 18, 0, font_bold);
}

static void CreateControls(void)
{
    static const wchar_t *skills[] = {
        L"I'm too young to die", L"Hey, not too rough", L"Hurt me plenty",
        L"Ultra-Violence", L"Nightmare!"
    };
    wchar_t want_game[MAX_PATH], want_version[32], want_level16[16];
    wchar_t args[MAX_PATH];
    char want_level[16];
    BOOL gone = FALSE;
    int i;
    LVCOLUMNW col;

    w_picture = Make(L"STATIC", L"", SS_OWNERDRAW, 16, 16, 480, 360,
                     ID_PICTURE, font);
    w_path = Make(L"STATIC", L"", SS_PATHELLIPSIS | SS_NOPREFIX, 16, 384,
                  480, 18, ID_PATH, font_small);
    Make(L"STATIC", L"Command line:", 0, 16, 410, 480, 18, 0, font_small);
    w_command = Make(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL
                     | WS_BORDER, 16, 428, 480, 64, ID_COMMAND, font_small);

    Label(L"Game", 512, 14, 200);
    w_game = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                  512, 34, 352, 300, ID_GAME, font);
    Make(L"BUTTON", L"...", WS_TABSTOP, 868, 34, 36, 25, ID_FINDGAME, font);
    w_versionlabel = Label(L"Version", 512, 66, 180);
    w_version = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL
                     | WS_TABSTOP, 512, 86, 180, 300, ID_VERSION, font);
    Label(L"Engine", 700, 66, 160);
    w_engine = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL
                    | WS_TABSTOP, 700, 86, 164, 300, ID_ENGINE, font);
    w_findengine = Make(L"BUTTON", L"...", WS_TABSTOP, 868, 86, 36, 25,
                        ID_FINDENGINE, font);
    Label(L"Level", 512, 118, 200);
    w_level = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL
                   | WS_TABSTOP, 512, 138, 392, 400, ID_LEVEL, font);
    Label(L"Skill", 512, 170, 200);
    w_skill = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                   512, 190, 190, 200, ID_SKILL, font);
    // [Daniel DOOM] split screen and bots (Doom only)
    Label(L"Players", 708, 170, 196);
    w_players = Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP,
                     708, 190, 196, 200, ID_PLAYERS, font);
    Label(L"Renderer", 512, 224, 200);
    w_soft = Make(L"BUTTON", L"Software (Doom's own)", BS_AUTORADIOBUTTON
                  | WS_GROUP | WS_TABSTOP, 512, 244, 190, 22, ID_SOFTWARE, font);
    w_hard = Make(L"BUTTON", L"Hardware (Vulkan)", BS_AUTORADIOBUTTON,
                  708, 244, 196, 22, ID_HARDWARE, font);
    w_fast = Make(L"BUTTON", L"Fast monsters", BS_AUTOCHECKBOX | WS_GROUP
                  | WS_TABSTOP, 512, 274, 130, 22, ID_FAST, font);
    w_respawn = Make(L"BUTTON", L"Respawning", BS_AUTOCHECKBOX | WS_TABSTOP,
                     646, 274, 120, 22, ID_RESPAWN, font);
    w_nomonsters = Make(L"BUTTON", L"No monsters", BS_AUTOCHECKBOX
                        | WS_TABSTOP, 770, 274, 134, 22, ID_NOMONSTERS, font);

    Label(L"Mods (tick to load; top loads first)", 512, 304, 392);
    w_mods = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT
                             | LVS_NOCOLUMNHEADER | LVS_SINGLESEL
                             | LVS_SHOWSELALWAYS,
                             S(512), S(324), S(340), S(116), wnd,
                             (HMENU) ID_MODS, GetModuleHandleW(NULL), NULL);
    SendMessageW(w_mods, WM_SETFONT, (WPARAM) font, TRUE);
    ListView_SetExtendedListViewStyle(w_mods, LVS_EX_CHECKBOXES
                                      | LVS_EX_FULLROWSELECT);
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_WIDTH;
    col.cx = S(310);
    SendMessageW(w_mods, LVM_INSERTCOLUMNW, 0, (LPARAM) &col);
    w_up = Make(L"BUTTON", L"Up", WS_TABSTOP, 858, 324, 46, 26, ID_UP, font);
    w_down = Make(L"BUTTON", L"Down", WS_TABSTOP, 858, 354, 46, 26, ID_DOWN,
                  font);
    w_modsdir = Make(L"BUTTON", L"Folder", WS_TABSTOP, 858, 414, 46, 26,
                     ID_MODSDIR, font);

    Label(L"Extra arguments", 512, 448, 392);
    w_args = Make(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                  512, 468, 392, 24, ID_ARGS, font);

    w_quit = Make(L"BUTTON", L"Quit", WS_TABSTOP, 700, 508, 96, 34, IDCANCEL,
                  font);
    w_play = Make(L"BUTTON", L"Play", BS_DEFPUSHBUTTON | WS_TABSTOP, 808, 508,
                  96, 34, IDOK, font_bold);

    // Values: the saved ones, or sensible first-run ones.
    for (i = 0; i < 5; i++)
    {
        SendMessageW(w_skill, CB_ADDSTRING, 0, (LPARAM) skills[i]);
    }
    SendMessageW(w_skill, CB_SETCURSEL, IniInt(L"skill", 3) - 1, 0);
    for (i = 0; i < (int) (sizeof(player_modes) / sizeof(player_modes[0])); i++)
    {
        SendMessageW(w_players, CB_ADDSTRING, 0, (LPARAM) player_modes[i].label);
    }
    SendMessageW(w_players, CB_SETCURSEL, IniInt(L"players", 0), 0);
    SendMessageW(IniInt(L"hardware", GameConfigHardware()) ? w_hard : w_soft,
                 BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(w_fast, BM_SETCHECK, IniInt(L"fast", 0), 0);
    SendMessageW(w_respawn, BM_SETCHECK, IniInt(L"respawn", 0), 0);
    SendMessageW(w_nomonsters, BM_SETCHECK, IniInt(L"nomonsters", 0), 0);
    IniGet(L"args", args, MAX_PATH, L"");
    SetWindowTextW(w_args, args);

    FindEngines();
    {
        wchar_t want_engine[MAX_PATH];
        int e = 0;

        IniGet(L"engine", want_engine, MAX_PATH, L"");
        for (i = 1; want_engine[0] && i < numengines; i++)
        {
            if (!_wcsicmp(engines[i].path, want_engine))
            {
                e = i;
            }
        }
        FillEngines(e);
        gone = want_engine[0] && e == 0;
    }
    FindGames();
    FindMods();
    FillMods(0);

    IniGet(L"game", want_game, MAX_PATH, L"");
    IniGet(L"version", want_version, 32, L"");
    IniGet(L"level", want_level16, 16, L"");
    WideCharToMultiByte(CP_UTF8, 0, want_level16, -1, want_level, 16, NULL,
                        NULL);
    FillGames(want_game);
    engine_picked = IniInt(L"engine_picked", 0) && !gone;
    MatchEngine();
    MatchEngineToMods();
    GameChanged(want_version, want_level);
    SetFocus(numgames > 0 ? w_play : w_quit);
}

static void DrawPicture(const DRAWITEMSTRUCT *d)
{
    const RECT *r = &d->rcItem;
    HBRUSH black = (HBRUSH) GetStockObject(BLACK_BRUSH);

    if (!have_picture)
    {
        const wchar_t *text = L"No title picture";

        FillRect(d->hDC, r, black);
        SetTextColor(d->hDC, RGB(200, 200, 200));
        SetBkMode(d->hDC, TRANSPARENT);
        SelectObject(d->hDC, font);
        {
            RECT t = *r;

            t.top += (r->bottom - r->top) / 2 - S(30);
            DrawTextW(d->hDC, text, -1, &t, DT_CENTER | DT_WORDBREAK);
        }
        return;
    }
    {
        BITMAPINFO bi;

        memset(&bi, 0, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = 320;
        bi.bmiHeader.biHeight = -200;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(d->hDC, COLORONCOLOR);
        StretchDIBits(d->hDC, r->left, r->top, r->right - r->left,
                      r->bottom - r->top, 0, 0, 320, 200, picture, &bi,
                      DIB_RGB_COLORS, SRCCOPY);
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE:
            wnd = h;
            CreateControls();
            SetTimer(h, 1, 16, NULL);
            return 0;

        case WM_TIMER:
            PollPad();
            return 0;

        case WM_DRAWITEM:
            if (wp == ID_PICTURE)
            {
                DrawPicture((const DRAWITEMSTRUCT *) lp);
                return TRUE;
            }
            break;

        case WM_CTLCOLORSTATIC:
            if ((HWND) lp == w_command)
            {
                SetBkColor((HDC) wp, GetSysColor(COLOR_WINDOW));
                return (LRESULT) GetSysColorBrush(COLOR_WINDOW);
            }
            break;

        case WM_NOTIFY:
        {
            const NMHDR *n = (const NMHDR *) lp;

            if (n->idFrom == ID_MODS && n->code == LVN_ITEMCHANGED && !filling)
            {
                const NMLISTVIEW *lv = (const NMLISTVIEW *) lp;

                if (lv->iItem >= 0 && lv->iItem < nummods
                 && (lv->uChanged & LVIF_STATE)
                 && ((lv->uNewState ^ lv->uOldState) & LVIS_STATEIMAGEMASK))
                {
                    mods[lv->iItem].on = ListView_GetCheckState(w_mods, lv->iItem);
                    MatchEngineToMods();
                    GameChanged(NULL, NULL);
                }
            }
            break;
        }

        case WM_COMMAND:
            switch (LOWORD(wp))
            {
                case IDOK:
                    Play();
                    return 0;
                case IDCANCEL:
                    DestroyWindow(h);
                    return 0;
                case ID_GAME:
                    if (HIWORD(wp) == CBN_SELCHANGE)
                    {
                        engine_picked = FALSE;
                        MatchEngine();
                        MatchEngineToMods();
                        GameChanged(NULL, NULL);
                    }
                    return 0;
                case ID_ENGINE:
                    if (HIWORD(wp) == CBN_SELCHANGE)
                    {
                        engine_picked = TRUE;
                        GameChanged(NULL, NULL);
                    }
                    return 0;
                case ID_FINDENGINE:
                case ID_FINDGAME:
                    ListMenu((HWND) lp, LOWORD(wp) == ID_FINDENGINE);
                    return 0;
                case ID_VERSION:
                case ID_LEVEL:
                case ID_SKILL:
                case ID_PLAYERS:
                    if (HIWORD(wp) == CBN_SELCHANGE)
                    {
                        UpdateState();
                    }
                    return 0;
                case ID_ARGS:
                    if (HIWORD(wp) == EN_CHANGE)
                    {
                        UpdateState();
                    }
                    return 0;
                case ID_SOFTWARE:
                case ID_HARDWARE:
                case ID_FAST:
                case ID_RESPAWN:
                case ID_NOMONSTERS:
                    UpdateState();
                    return 0;
                case ID_UP:
                    MoveMod(-1);
                    return 0;
                case ID_DOWN:
                    MoveMod(1);
                    return 0;
                case ID_MODSDIR:
                {
                    wchar_t dir[MAX_PATH];

                    _snwprintf(dir, MAX_PATH, L"%s\\mods", exedir);
                    CreateDirectoryW(dir, NULL);
                    ShellExecuteW(h, L"open", dir, NULL, NULL, SW_SHOWNORMAL);
                    return 0;
                }
            }
            break;

        case WM_CONTEXTMENU:
            if ((HWND) wp == w_game || (HWND) wp == w_engine)
            {
                ListMenu((HWND) wp, (HWND) wp == w_engine);
                return 0;
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE)
            {
                // a mod may have been added to the folder meanwhile
                static BOOL first = TRUE;

                if (!first)
                {
                    const int focus = ListView_GetNextItem(w_mods, -1, LVNI_FOCUSED);
                    int before = nummods;

                    SaveSettings();
                    FindMods();
                    if (nummods != before)
                    {
                        FillMods(focus);
                        GameChanged(NULL, NULL);
                    }
                }
                first = FALSE;
            }
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static int GetDpi(void)
{
    typedef UINT (WINAPI *getdpi_t)(void);
    getdpi_t f = (getdpi_t) (void *) GetProcAddress(
        GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
    HDC dc;
    int d;

    if (f != NULL)
    {
        return (int) f();
    }
    dc = GetDC(NULL);
    d = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    return d;
}

int Launcher_Main(void)
{
    const HINSTANCE inst = GetModuleHandleW(NULL);
    INITCOMMONCONTROLSEX icc;
    WNDCLASSEXW wc;
    MSG m;
    RECT r;
    wchar_t *slash;
    HWND h;

    GetModuleFileNameW(NULL, exedir, MAX_PATH);
    slash = wcsrchr(exedir, L'\\');
    if (slash != NULL)
    {
        *slash = 0;
    }
    _snwprintf(inipath, MAX_PATH, L"%s\\%s", exedir, INI_NAME);

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    InitXInput();

    dpi = GetDpi();
    font = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                       DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                       L"Segoe UI");
    font_bold = CreateFontW(-MulDiv(10, dpi, 72), 0, 0, 0, FW_SEMIBOLD, 0, 0,
                            0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe UI");
    font_small = CreateFontW(-MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                             DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                             L"Segoe UI");

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR) IDC_ARROW);
    wc.hbrBackground = (HBRUSH) (COLOR_BTNFACE + 1);
    wc.lpszClassName = L"DanielDoomLauncher";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    r.left = 0;
    r.top = 0;
    r.right = S(920);
    r.bottom = S(558);
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU
                     | WS_MINIMIZEBOX, FALSE);
    h = CreateWindowExW(0, wc.lpszClassName, L"Daniel DOOM Launcher",
                        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU
                        | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
                        r.right - r.left, r.bottom - r.top, NULL, NULL, inst,
                        NULL);
    ShowWindow(h, SW_SHOWNORMAL);
    SetForegroundWindow(h);
    UpdateWindow(h);

    while (GetMessageW(&m, NULL, 0, 0) > 0)
    {
        if (!IsDialogMessageW(h, &m))
        {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return 0;
}
