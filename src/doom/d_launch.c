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
//    [Daniel DOOM] Change Game: the game, version and mods to start with.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "doomtype.h"
#include "d_iwad.h"
#include "d_launch.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"

char *launcher_game = "";
char *launcher_version = "";
char *launcher_mods = "";

extern char *iwadfile;

void D_BindLauncherVariables(void)
{
    M_BindStringVariable("launcher_game", &launcher_game);
    M_BindStringVariable("launcher_version", &launcher_version);
    M_BindStringVariable("launcher_mods", &launcher_mods);
}

boolean D_CanRelaunch(void)
{
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    return false;
#else
    return true;
#endif
}

// The folder of the executable, without a trailing separator.
static char *ExeDir(void)
{
    char *base = SDL_GetBasePath();
    char *dir = M_StringDuplicate(base != NULL ? base : ".");
    size_t n = strlen(dir);

    SDL_free(base);
    while (n > 1 && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
    {
        dir[--n] = '\0';
    }
    return dir;
}

static char *ModsDir(void)
{
    char *exe = ExeDir();
    char *dir = M_StringJoin(exe, DIR_SEPARATOR_S, "mods", NULL);

    free(exe);
    return dir;
}

static boolean IsDeh(const char *name)
{
    return M_StringEndsWith(name, ".deh") || M_StringEndsWith(name, ".DEH")
        || M_StringEndsWith(name, ".bex") || M_StringEndsWith(name, ".BEX");
}

static boolean IsMod(const char *name)
{
    return M_StringEndsWith(name, ".wad") || M_StringEndsWith(name, ".WAD")
        || IsDeh(name);
}

// Whether a mod's file name is in the '|' list.
static boolean ListHas(const char *list, const char *name)
{
    const size_t len = strlen(name);
    const char *p = list;

    while (p != NULL && *p != '\0')
    {
        const char *end = strchr(p, '|');
        const size_t n = end != NULL ? (size_t) (end - p) : strlen(p);

        if (n == len && !strncasecmp(p, name, n))
        {
            return true;
        }
        p = end != NULL ? end + 1 : NULL;
    }
    return false;
}

static void AddArg(const char *arg)
{
    char **args = malloc((myargc + 1) * sizeof(char *));

    memcpy(args, myargv, myargc * sizeof(char *));
    args[myargc] = M_StringDuplicate(arg);
    myargv = args;   // the old array may be the C runtime's: left as it is
    ++myargc;
}

void D_ApplyLauncherChoice(void)
{
    char *dir;
    const char *p;

    if (!D_CanRelaunch() || M_CheckParm("-iwad") || launcher_game == NULL
     || launcher_game[0] == '\0' || !M_FileExists(launcher_game))
    {
        return;
    }

    printf("Change Game: starting %s%s%s\n", launcher_game,
           launcher_version[0] ? " as " : "", launcher_version);
    AddArg("-iwad");
    AddArg(launcher_game);

    if (launcher_version[0] != '\0' && !M_CheckParm("-gameversion"))
    {
        AddArg("-gameversion");
        AddArg(launcher_version);
    }

    // mods: WADs with -file, DeHackEd patches with -deh
    dir = ModsDir();
    for (int pass = 0; pass < 2; pass++)
    {
        boolean first = true;

        for (p = launcher_mods; p != NULL && *p != '\0'; )
        {
            const char *end = strchr(p, '|');
            const size_t n = end != NULL ? (size_t) (end - p) : strlen(p);
            char *name = malloc(n + 1);
            char *path;

            memcpy(name, p, n);
            name[n] = '\0';
            path = M_StringJoin(dir, DIR_SEPARATOR_S, name, NULL);
            if (n > 0 && IsDeh(name) == (pass == 1) && M_FileExists(path))
            {
                if (first)
                {
                    AddArg(pass == 0 ? "-file" : "-deh");
                    first = false;
                }
                AddArg(path);
            }
            free(path);
            free(name);
            p = end != NULL ? end + 1 : NULL;
        }
    }
    free(dir);
}

// ---------------------------------------------------------------------
// The menu page

static const iwad_t **games;
static int numgames, game;

typedef struct { const char *label, *name; } version_t;

static const version_t versions_doom[] = {
    {"Automatic", ""}, {"1.0", "1.0"}, {"1.2", "1.2"}, {"1.666", "1.666"},
    {"1.9", "1.9"}, {"Ultimate Doom", "ultimate"},
};
static const version_t versions_doom2[] = {
    {"Automatic", ""}, {"1.666", "1.666"}, {"1.9", "1.9"},
};
static const version_t versions_final[] = {
    {"Automatic", ""}, {"Final Doom", "final"}, {"Final Doom (alt)", "final2"},
};
static const version_t versions_auto[] = {
    {"Automatic", ""},
};
static int version;

static char *mods[LAUNCH_MAX_MODS];
static boolean mod_on[LAUNCH_MAX_MODS];
static int nummods;

static const version_t *Versions(int *count)
{
    GameMission_t mission = numgames > 0 ? games[game]->mission : none;

    switch (mission)
    {
        case doom:
            *count = arrlen(versions_doom);
            return versions_doom;
        case doom2:
            *count = arrlen(versions_doom2);
            return versions_doom2;
        case pack_tnt:
        case pack_plut:
            *count = arrlen(versions_final);
            return versions_final;
        default:
            *count = arrlen(versions_auto);
            return versions_auto;
    }
}

static void PickVersion(const char *name)
{
    int count, i;
    const version_t *v = Versions(&count);

    version = 0;
    for (i = 0; i < count; i++)
    {
        if (!strcasecmp(v[i].name, name))
        {
            version = i;
        }
    }
}

static int CompareNames(const void *a, const void *b)
{
    return strcasecmp(*(char *const *) a, *(char *const *) b);
}

void D_LauncherOpen(void)
{
    const char *current = iwadfile != NULL ? M_BaseName(iwadfile) : "";
    char *dir;
    char **list;
    int i;

    free(games);
    games = D_FindAllIWADs(IWAD_MASK_DOOM);
    for (numgames = 0; games[numgames] != NULL; numgames++);

    // start at the game being played
    game = 0;
    for (i = 0; i < numgames; i++)
    {
        if (!strcasecmp(games[i]->name, current))
        {
            game = i;
        }
    }
    PickVersion(launcher_version);

    for (i = 0; i < nummods; i++)
    {
        free(mods[i]);
    }
    nummods = 0;
    dir = ModsDir();
    list = M_ListFolder(dir, 1000);
    for (i = 0; list != NULL && list[i] != NULL; i++)
    {
        if (list[i][0] != '.' && IsMod(list[i]) && nummods < LAUNCH_MAX_MODS)
        {
            mods[nummods++] = M_StringDuplicate(list[i]);
        }
    }
    M_FreeFolderList(list);
    printf("Change Game: %d games; %d mods in %s%s\n", numgames, nummods,
           dir, list == NULL ? " (no such folder)" : "");
    free(dir);
    qsort(mods, nummods, sizeof(char *), CompareNames);
    for (i = 0; i < nummods; i++)
    {
        mod_on[i] = ListHas(launcher_mods, mods[i]);
    }
}

int D_LauncherNumGames(void)
{
    return numgames;
}

const char *D_LauncherGameName(int i)
{
    return i >= 0 && i < numgames ? games[i]->description : "None found";
}

int D_LauncherGame(void)
{
    return game;
}

void D_LauncherCycleGame(int dir)
{
    if (numgames > 0)
    {
        game = (game + (dir < 0 ? numgames - 1 : 1)) % numgames;
        version = 0;
    }
}

const char *D_LauncherVersionName(void)
{
    int count;
    const version_t *v = Versions(&count);

    return v[version < count ? version : 0].label;
}

void D_LauncherCycleVersion(int dir)
{
    int count;

    Versions(&count);
    version = (version + (dir < 0 ? count - 1 : 1)) % count;
}

int D_LauncherNumMods(void)
{
    return nummods;
}

const char *D_LauncherModName(int i)
{
    return i < nummods ? mods[i] : "";
}

boolean D_LauncherModOn(int i)
{
    return i < nummods && mod_on[i];
}

void D_LauncherToggleMod(int i)
{
    if (i < nummods)
    {
        mod_on[i] = !mod_on[i];
    }
}

// Start this program again, with no arguments: the saved choice is used.
static void Relaunch(void)
{
#ifdef _WIN32
    wchar_t exe[MAX_PATH + 2];
    wchar_t cmd[MAX_PATH + 4];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);

    if (n == 0 || n >= MAX_PATH)
    {
        return;
    }
    _snwprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
    cmd[MAX_PATH + 3] = L'\0';
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#elif !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    char *const args[] = { myargv[0], NULL };

    execv("/proc/self/exe", args);
    execvp(myargv[0], args);
#endif
}

void D_LauncherStart(void)
{
    if (D_CanRelaunch() && numgames > 0)
    {
        static char *mods_list;
        int count, i;
        const version_t *v;
        char *path = D_FindWADByName(games[game]->name);

        if (path != NULL)
        {
            // absolute, so a start from another folder finds it
#ifdef _WIN32
            char *full = _fullpath(NULL, path, 0);
#else
            char *full = realpath(path, NULL);
#endif
            launcher_game = full != NULL ? full : path;
        }
        v = Versions(&count);
        launcher_version = M_StringDuplicate(v[version < count ? version : 0].name);

        free(mods_list);
        mods_list = M_StringDuplicate("");
        for (i = 0; i < nummods; i++)
        {
            if (mod_on[i])
            {
                char *joined = M_StringJoin(mods_list, mods_list[0] ? "|" : "",
                                            mods[i], NULL);
                free(mods_list);
                mods_list = joined;
            }
        }
        launcher_mods = mods_list;

        I_AfterQuit = Relaunch;   // after the config is saved and SDL is down
    }
#ifdef __EMSCRIPTEN__
    // the web page: save the settings, then reload to its game picker
    M_SaveDefaults();
    EM_ASM(
        try { FS.syncfs(false, function () { location.reload(); }); }
        catch (e) { location.reload(); }
    );
    return;
#endif
    I_Quit();   // on Android the game's own process ends: back to the picker
}
