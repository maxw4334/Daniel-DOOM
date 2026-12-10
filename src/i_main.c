//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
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
//	Main program, simply calls D_DoomMain high level loop.
//

#include "config.h"
#include "crispy.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <locale.h> // [crispy] setlocale
#ifdef __ANDROID__
#include <unistd.h>
#endif

#include "SDL.h"

#include "doomtype.h"

// [Daniel DOOM] on laptops with two GPUs, ask the NVIDIA and AMD drivers
// for the fast one, so OpenGL does not land on the integrated graphics.
#ifdef _WIN32
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif
#include "i_system.h"
#include "m_argv.h"
#include "m_misc.h"

#if defined(_WIN32)
#include <io.h>
#endif


//
// D_DoomMain()
// Not a globally visible function, just included for source reference,
// calls all startup code, parses command line options.
//

void D_DoomMain (void);

int main(int argc, char **argv)
{
    // save arguments

    myargc = argc;
    myargv = malloc(argc * sizeof(char *));
    assert(myargv != NULL);

    for (int i = 0; i < argc; i++)
    {
        myargv[i] = M_StringDuplicate(argv[i]);
    }

    // [crispy] Print date and time in the Load/Save Game menus in the current locale
    setlocale(LC_TIME, "");

    //!
    // Print the program version and exit.
    //
    if (M_ParmExists("-version") || M_ParmExists("--version")) {
        puts(PACKAGE_STRING);
        exit(0);
    }

    {
        char buf[16];
        SDL_version version;
        SDL_GetVersion(&version);
        M_snprintf(buf, sizeof(buf), "%d.%d.%d", version.major, version.minor, version.patch);
        crispy->sdlversion = M_StringDuplicate(buf);
        crispy->platform = SDL_GetPlatform();
    }

#if defined(_WIN32)
    // compose a proper command line from loose file paths passed as arguments
    // to allow for loading WADs and DEHACKED patches by drag-and-drop
    M_AddLooseFiles();
#endif

    M_FindResponseFile();
    M_SetExeDir();

#ifdef __ANDROID__
    // [Daniel DOOM] Android: touches are the overlay's, not a mouse; the
    // back button opens the menu; landscape only.  Everything lives in
    // the app's folder, and the log goes there too.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    if (chdir(exedir) == 0)
    {
        setenv("DOOMWADDIR", exedir, 1);
        if (freopen("daniel-doom.log", "w", stdout) != NULL)
        {
            setvbuf(stdout, NULL, _IONBF, 0);
            dup2(fileno(stdout), fileno(stderr));
            setvbuf(stderr, NULL, _IONBF, 0);
        }
    }
#endif

#if defined(_WIN32)
    // Daniel DOOM: a Windows GUI program has no console, so keep the
    // startup messages (sound, video, WAD loading) in daniel-doom.log next
    // to the executable, unless -console asks for them on screen.
    if (!M_ParmExists("-console"))
    {
        char *log = M_StringJoin(exedir, PROGRAM_PREFIX "doom.log", NULL);

        if (freopen(log, "w", stdout) != NULL)
        {
            setvbuf(stdout, NULL, _IONBF, 0);
            dup2(fileno(stdout), fileno(stderr));
            setvbuf(stderr, NULL, _IONBF, 0);
        }
        free(log);
    }
#endif

    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");

    // start doom

    D_DoomMain ();

    return 0;
}


#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <string.h>

#include "d_event.h"
#include "i_joystick.h"
#include "m_fixed.h"
#include "m_controls.h"
#include "doomkeys.h"
#include "i_touch.h"

//
// Daniel DOOM web build: the page calls this (ccall, async) once the WADs
// are in the virtual filesystem, passing the command line as one string of
// space-separated arguments.  Some Emscripten/clang pairs drop a two-argument
// main() from the exports, so this is the entry point the page uses.
//
EMSCRIPTEN_KEEPALIVE int daniel_web_main(const char *cmdline)
{
    static char *args[64];
    static char buf[1024];
    int argc = 0;
    char *p;

    args[argc++] = "daniel-doom";
    M_StringCopy(buf, cmdline, sizeof(buf));
    for (p = strtok(buf, " "); p != NULL && argc < 63; p = strtok(NULL, " "))
    {
        args[argc++] = p;
    }
    args[argc] = NULL;

    return main(argc, args);
}

//
// Touch controls (web/touch.js).  Movement comes from an on-screen stick as
// analog joystick axes (-100..100), turning from swipes as mouse movement,
// and buttons as key presses.
//

EMSCRIPTEN_KEEPALIVE void daniel_web_move(int forward, int strafe, int turn)
{
    event_t ev = {0};

    // [Daniel DOOM] the page's touch controls are in use: level view and
    // autoaim unless Touch Look is on (see i_touch.c).
    if (forward != 0 || strafe != 0 || turn != 0)
    {
        I_Touch_External();
    }

    use_analog = 1;
    ev.type = ev_joystick;
    ev.data2 = 0;
    ev.data3 = -forward * FRACUNIT / 100;
    ev.data4 = strafe * FRACUNIT / 100;
    D_PostEvent(&ev);

    if (turn != 0)
    {
        event_t mev = {0};

        mev.type = ev_mouse;
        mev.data2 = turn;
        D_PostEvent(&mev);
    }
}

// 1 while the touch overlay should show menu controls (menu open, title
// screen, intermission, finale), 0 during play.  Only the Doom game is
// built for the web, so its globals can be named here.

extern boolean menuactive;
extern boolean consoleactive;
extern int gamestate;

EMSCRIPTEN_KEEPALIVE int daniel_web_menumode(void)
{
    return menuactive || consoleactive || gamestate != 0;   // 0 = GS_LEVEL
}

// 1 while the console is open and wants typed text.
EMSCRIPTEN_KEEPALIVE int daniel_web_typing(void)
{
    return consoleactive;
}

EMSCRIPTEN_KEEPALIVE void daniel_web_key(int key, int down)
{
    static int enter_as = KEY_ENTER;
    event_t ev = {0};

    // OK on the tally or a finale's text: those move on from use or
    // fire in the player's ticcmd, never from Enter.
    if (key == KEY_ENTER)
    {
        if (down)
        {
            enter_as = (I_Touch_StartScreen != NULL
                     && I_Touch_StartScreen() == 2 && key_use > 0)
                     ? key_use : KEY_ENTER;
        }
        key = enter_as;
    }

    ev.type = down ? ev_keydown : ev_keyup;
    ev.data1 = key;
    ev.data2 = key;
    ev.data3 = down ? key : 0;
    D_PostEvent(&ev);
}

// Touch buttons name an action; the key sent is whatever the player has
// bound to it, so rebinding on a keyboard never breaks the touch layout.
EMSCRIPTEN_KEEPALIVE void daniel_web_action(int action, int down)
{
    int key;

    I_Touch_External();

    switch (action)
    {
        case 0: key = key_fire; break;
        case 1: key = key_use; break;
        case 2: key = key_prevweapon; break;
        case 3: key = key_nextweapon; break;
        case 4: key = key_map_toggle; break;
        case 5: key = KEY_ESCAPE; break;
        case 6: key = key_speed; break;
        case 7: key = key_console; break;
        default: return;
    }

    if (key > 0)
    {
        daniel_web_key(key, down);
    }
}
#endif
