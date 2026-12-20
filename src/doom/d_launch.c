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
#include "psx_conv.h" // [Daniel DOOM]
#include "d_launch.h"
#include "i_system.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"
#include "i_video.h"
#include "doomstat.h"

char *launcher_game = "";
char *launcher_version = "";
char *launcher_mods = "";
int launcher_at_startup = 1;

// The choice this run was started with (by D_ApplyLauncherChoice), so a
// Start with nothing changed just goes on instead of starting again.
static char *started_with;

extern char *iwadfile;

void D_BindLauncherVariables(void)
{
    M_BindStringVariable("launcher_game", &launcher_game);
    M_BindStringVariable("launcher_version", &launcher_version);
    M_BindStringVariable("launcher_mods", &launcher_mods);
    M_BindIntVariable("launcher_at_startup", &launcher_at_startup);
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

static char *Signature(const char *game, const char *ver, const char *mods,
                       int hw)
{
    return M_StringJoin(game, "|", ver, "|", mods, hw ? "|hw" : "|sw", NULL);
}

static int plain_start = -1;

static void Relaunch(void);
static char *relaunch_exe;          // NULL: this program
static char *relaunch_args[64];
static int relaunch_argc;

// [Daniel DOOM] The launcher program, run before the game (Windows).
#ifdef _WIN32
#define LAUNCHER_EXE "daniel-doom-launcher.exe"
#endif

static char *ExternalLauncher(void)
{
#ifdef LAUNCHER_EXE
    char *exe = ExeDir();
    char *path = M_StringJoin(exe, DIR_SEPARATOR_S, LAUNCHER_EXE, NULL);

    free(exe);
    if (M_FileExists(path))
    {
        return path;
    }
    free(path);
#endif
    return NULL;
}

boolean D_HasExternalLauncher(void)
{
    char *path = ExternalLauncher();

    free(path);
    return path != NULL;
}

void D_OpenExternalLauncher(void)
{
    relaunch_exe = ExternalLauncher();
    if (relaunch_exe == NULL)
    {
        return;
    }
    relaunch_argc = 0;
    relaunch_args[0] = NULL;
    I_AfterQuit = Relaunch;
    I_Quit();
}

// -listiwads file: write every IWAD found (path, mission, name), one a
// line, for the launcher, and stop.
static void ListIWADs(const char *file)
{
    // [Daniel DOOM] Heretic and Hexen too: the launcher starts their own
    // programs for them
    const iwad_t **list = D_FindAllIWADs(IWAD_MASK_DOOM | IWAD_MASK_HERETIC
                                         | IWAD_MASK_HEXEN);
    FILE *f = M_fopen(file, "w");
    int i;

    for (i = 0; f != NULL && list[i] != NULL; i++)
    {
        char *path = D_FindWADByName(list[i]->name);

        if (path != NULL)
        {
#ifdef _WIN32
            char *full = _fullpath(NULL, path, 0);
#else
            char *full = realpath(path, NULL);
#endif
            fprintf(f, "%s\t%d\t%s\n", full != NULL ? full : path,
                    (int) list[i]->mission, list[i]->description);
        }
    }
    // Hexen: Deathkings of the Dark Citadel (mission 2010), an add-on WAD
    // played over HEXEN.WAD
    if (f != NULL && D_FindWADByName("hexen.wad") != NULL)
    {
        char *dk = D_FindWADByName("hexdd.wad");

        if (dk != NULL)
        {
#ifdef _WIN32
            char *full = _fullpath(NULL, dk, 0);
#else
            char *full = realpath(dk, NULL);
#endif
            fprintf(f, "%s\t%d\t%s\n", full != NULL ? full : dk, 2010,
                    "Hexen: Deathkings of the Dark Citadel");
        }
    }
    // PlayStation Doom (mission 2000 for the launcher), which needs
    // DOOM2.WAD beside it for menus and sounds
    if (f != NULL && D_FindWADByName("doom2.wad") != NULL)
    {
        char *psx = PSX_FindDisc();

        if (psx != NULL)
        {
#ifdef _WIN32
            char *full = _fullpath(NULL, psx, 0);
#else
            char *full = realpath(psx, NULL);
#endif
            fprintf(f, "%s\t%d\t%s\n", full != NULL ? full : psx, 2000,
                    "PlayStation Doom");
        }
    }
    if (f != NULL)
    {
        fclose(f);
    }
    exit(0);
}

// Started with no arguments (or only the ones the launcher gives).
boolean D_LauncherAtStartup(void)
{
    return D_CanRelaunch() && launcher_at_startup && plain_start == true;
}

void D_ApplyLauncherChoice(void)
{
    char *dir;
    const char *p;

    if (plain_start == -1)
    {
        plain_start = myargc <= 1;
    }
    {
        const int p = M_CheckParmWithArgs("-listiwads", 1);

        if (p > 0)
        {
            ListIWADs(myargv[p + 1]);
        }
    }
    // Started plainly: the launcher program picks what to play, then
    // starts the game with it.
    if (plain_start == true && launcher_at_startup
     && !M_ParmExists("-nolauncher"))
    {
        relaunch_exe = ExternalLauncher();
        if (relaunch_exe != NULL)
        {
            relaunch_argc = 0;
            relaunch_args[0] = NULL;
            Relaunch();
            exit(0);
        }
    }
    if (M_CheckParm("-fromlauncher"))
    {
        // started by the launcher: its arguments are the saved choice
        started_with = Signature(launcher_game, launcher_version,
                                 launcher_mods, M_CheckParm("-hardware") != 0);
    }
    if (!D_CanRelaunch() || M_CheckParm("-iwad") || launcher_game == NULL
     || launcher_game[0] == '\0' || !M_FileExists(launcher_game))
    {
        return;
    }
    started_with = Signature(launcher_game, launcher_version, launcher_mods,
                             vid_hardware);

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
    {"Automatic", ""}, {"1.0", "1.0"}, {"1.1", "1.1"}, {"1.2", "1.2"}, {"1.666", "1.666"},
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

// The Doom alphas and the press beta have their own program; listed after
// the IWADs when it is in the same folder.
#ifdef _WIN32
#define ALPHAS_EXE "daniel-doom-alphas.exe"
#else
#define ALPHAS_EXE "daniel-doom-alphas"
#endif
static char *alphas_exe;
static int launch_hw;

static boolean IsAlphas(int i)
{
    return alphas_exe != NULL && i == numgames;
}

static char *mods[LAUNCH_MAX_MODS];
static boolean mod_on[LAUNCH_MAX_MODS];
static int nummods;

static const version_t *Versions(int *count)
{
    GameMission_t mission = numgames > 0 && game < numgames
                          ? games[game]->mission : none;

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

    launch_hw = vid_hardware != 0;
    {
        char *exe = ExeDir();

        free(alphas_exe);
        alphas_exe = M_StringJoin(exe, DIR_SEPARATOR_S, ALPHAS_EXE, NULL);
        free(exe);
        if (!M_FileExists(alphas_exe))
        {
            free(alphas_exe);
            alphas_exe = NULL;
        }
    }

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
    return numgames + (alphas_exe != NULL);
}

const char *D_LauncherGameName(int i)
{
    if (IsAlphas(i))
    {
        return "Doom alphas / press beta";
    }
    return i >= 0 && i < numgames ? games[i]->description : "None found";
}

boolean D_LauncherHardware(void)
{
    return launch_hw;
}

void D_LauncherToggleHardware(void)
{
    launch_hw = !launch_hw;
}

boolean D_LauncherGameIsAlphas(void)
{
    return IsAlphas(game);
}

int D_LauncherGame(void)
{
    return game;
}

void D_LauncherCycleGame(int dir)
{
    const int n = D_LauncherNumGames();

    if (n > 0)
    {
        game = (game + (dir < 0 ? n - 1 : 1)) % n;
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

// Start this program again (or the alphas' program) with the arguments
// for the choice: given on the command line, so the choice holds even
// where the config file cannot be written.

static void AddRelaunchArg(const char *arg)
{
    if (relaunch_argc < (int) arrlen(relaunch_args) - 1)
    {
        relaunch_args[relaunch_argc++] = M_StringDuplicate(arg);
        relaunch_args[relaunch_argc] = NULL;
    }
}

#ifdef _WIN32
static wchar_t *Widen(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc(n * sizeof(wchar_t));

    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
#endif

static void Relaunch(void)
{
#ifdef _WIN32
    wchar_t exe[MAX_PATH + 2];
    wchar_t *cmd;
    size_t len;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    int i;

    if (relaunch_exe != NULL)
    {
        wchar_t *w = Widen(relaunch_exe);

        wcsncpy(exe, w, MAX_PATH);
        exe[MAX_PATH] = L'\0';
        free(w);
    }
    else
    {
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);

        if (n == 0 || n >= MAX_PATH)
        {
            return;
        }
    }

    // "exe" "arg" "arg" ... (no argument here holds a quote)
    len = wcslen(exe) + 3;
    for (i = 0; i < relaunch_argc; i++)
    {
        len += strlen(relaunch_args[i]) + 3;
    }
    cmd = calloc(len + 1, sizeof(wchar_t));
    wcscat(cmd, L"\"");
    wcscat(cmd, exe);
    wcscat(cmd, L"\"");
    for (i = 0; i < relaunch_argc; i++)
    {
        wchar_t *w = Widen(relaunch_args[i]);

        wcscat(cmd, L" \"");
        wcscat(cmd, w);
        wcscat(cmd, L"\"");
        free(w);
    }

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    free(cmd);
#elif !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
    char *args[arrlen(relaunch_args) + 1];
    int i;

    args[0] = relaunch_exe != NULL ? relaunch_exe : myargv[0];
    for (i = 0; i <= relaunch_argc; i++)
    {
        args[i + 1] = relaunch_args[i];
    }
    if (relaunch_exe != NULL)
    {
        execv(relaunch_exe, args);
        return;
    }
    execv("/proc/self/exe", args);
    execvp(myargv[0], args);
#endif
}

// [Daniel DOOM] Start this program again with the same game (IWAD, mods,
// version) and these options in place of any multiplayer ones: hosting
// or joining a LAN game is set up when the program starts.
void D_RelaunchWith(const char **extra, int n_extra)
{
    static const char *const drop[] = {
        "-server", "-connect", "-autojoin", "-privateserver", "-nodes",
        "-deathmatch", "-altdeath", "-warp", "-skill", "-nomonsters",
        "-timer", "-splitscreen", "-bots", "-dedicated", "-port",
    };
    int i, k;

    relaunch_exe = NULL;
    relaunch_argc = 0;
    for (i = 1; i < myargc; i++)
    {
        boolean skip = false;

        for (k = 0; k < (int) arrlen(drop); k++)
        {
            if (!strcasecmp(myargv[i], drop[k]))
            {
                skip = true;
            }
        }
        if (skip)
        {
            // and the option's values
            while (i + 1 < myargc && myargv[i + 1][0] != '-')
            {
                i++;
            }
            continue;
        }
        if (relaunch_argc < (int) arrlen(relaunch_args) - n_extra - 1)
        {
            relaunch_args[relaunch_argc++] = myargv[i];
        }
    }
    for (i = 0; i < n_extra && relaunch_argc < (int) arrlen(relaunch_args) - 1; i++)
    {
        relaunch_args[relaunch_argc++] = (char *) extra[i];
    }
    relaunch_args[relaunch_argc] = NULL;
    I_AfterQuit = Relaunch;
    I_Quit();
}

boolean D_LauncherStart(void)
{
    if (D_CanRelaunch() && IsAlphas(game))
    {
        relaunch_exe = alphas_exe;
        relaunch_argc = 0;
        relaunch_args[0] = NULL;
        I_AfterQuit = Relaunch;
        I_Quit();
    }
    if (D_CanRelaunch() && numgames > 0)
    {
        static char *mods_list;
        int count, i;
        const version_t *v;
        char *path = D_FindWADByName(games[game]->name);
        char *now;
        char *dir;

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
        vid_hardware = launch_hw;

        // nothing changed from how this run started: just go on
        now = Signature(launcher_game, launcher_version, launcher_mods,
                        vid_hardware);
        if (started_with != NULL && !strcmp(now, started_with))
        {
            free(now);
            M_SaveDefaults();
            return false;
        }
        free(now);

        relaunch_exe = NULL;
        relaunch_argc = 0;
        AddRelaunchArg("-iwad");
        AddRelaunchArg(launcher_game);
        if (launcher_version[0] != '\0')
        {
            AddRelaunchArg("-gameversion");
            AddRelaunchArg(launcher_version);
        }
        dir = ModsDir();
        for (int pass = 0; pass < 2; pass++)
        {
            boolean first = true;

            for (i = 0; i < nummods; i++)
            {
                char *mpath;

                if (!mod_on[i] || IsDeh(mods[i]) != (pass == 1))
                {
                    continue;
                }
                if (first)
                {
                    AddRelaunchArg(pass == 0 ? "-file" : "-deh");
                    first = false;
                }
                mpath = M_StringJoin(dir, DIR_SEPARATOR_S, mods[i], NULL);
                AddRelaunchArg(mpath);
                free(mpath);
            }
        }
        free(dir);
        AddRelaunchArg(launch_hw ? "-hardware" : "-software");
        AddRelaunchArg("-fromlauncher");

        I_AfterQuit = Relaunch;   // after the config is saved and SDL is down
    }
#ifdef __EMSCRIPTEN__
    // the web page: save the settings, then reload to its game picker
    M_SaveDefaults();
    EM_ASM(
        try { FS.syncfs(false, function () { location.reload(); }); }
        catch (e) { location.reload(); }
    );
    return true;
#endif
    I_Quit();   // on Android the game's own process ends: back to the picker
    return true;
}
