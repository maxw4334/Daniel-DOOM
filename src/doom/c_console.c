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
//    [Daniel DOOM] The console: a drop-down command line (the ` key by
//    default) for moving between levels, freezing monsters, bringing
//    the player back to life, the usual cheats, and any setting.
//    It pauses a single-player game like the menu does.
//

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"

#include "c_console.h"
#include "i_joystick.h"
#include "crispy.h"
#include "d_main.h"
#include "deh_main.h"
#include "deh_misc.h"
#include "doomdef.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "mp_game.h"
#include "dstrings.h"
#include "g_game.h"
#include "hu_stuff.h"
#include "i_swap.h"
#include "i_glvideo.h"
#include "i_input.h"
#include "i_system.h"
#include "i_video.h"
#include "m_config.h"
#include "m_controls.h"
#include "m_argv.h"
#include "m_misc.h"
#include "p_local.h"
#include "r_gl.h"
#include "r_local.h"
#include "s_sound.h"
#include "st_stuff.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

boolean consoleactive = false;

#define MAXLINES    128     // kept for scrolling back
#define LINELEN     120
#define INPUTLEN    80
#define HISTORY     32
#define CON_HEIGHT  (ORIGHEIGHT / 2)   // in 320x200 units
#define LINE_H      9

static char conlines[MAXLINES][LINELEN];
static int numconlines;        // total ever added (index = n % MAXLINES)
static int scrollback;      // lines scrolled up from the bottom

static char input[INPUTLEN];
static int cursor;

static char history[HISTORY][INPUTLEN];
static int numhistory, histpos;

//
// Text
//

static int CharWidth(char c)
{
    int i = toupper((unsigned char) c) - HU_FONTSTART;

    if (c == ' ' || i < 0 || i >= HU_FONTSIZE || hu_font[i] == NULL)
    {
        return 4;
    }
    return SHORT(hu_font[i]->width);
}

static int TextWidth(const char *s)
{
    int w = 0;

    while (*s)
    {
        w += CharWidth(*s++);
    }
    return w;
}

static int ConsoleWidth(void)
{
    return ORIGWIDTH + 2 * WIDESCREENDELTA - 8;
}

static void AddLine(const char *s)
{
    M_StringCopy(conlines[numconlines % MAXLINES], s, LINELEN);
    numconlines++;
    scrollback = 0;
}

// Add text, breaking it into lines that fit (at spaces where it can).
static void AddText(const char *text)
{
    char buf[LINELEN];
    const char *p = text;

    while (*p)
    {
        int n = 0, w = 0, lastspace = -1;
        const char *nl = strchr(p, '\n');
        int maxn = nl ? (int) (nl - p) : (int) strlen(p);

        while (n < maxn && n < LINELEN - 1)
        {
            int cw = CharWidth(p[n]);

            if (w + cw > ConsoleWidth())
            {
                break;
            }
            if (p[n] == ' ')
            {
                lastspace = n;
            }
            w += cw;
            n++;
        }
        if (n < maxn && lastspace > 0)
        {
            n = lastspace;
        }
        memcpy(buf, p, n);
        buf[n] = '\0';
        AddLine(buf);
        p += n;
        if (*p == ' ' || *p == '\n')
        {
            p++;
        }
    }
}

void C_Printf(const char *fmt, ...)
{
    char buf[512];
    va_list args;

    va_start(args, fmt);
    M_vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    AddText(buf);
}

//
// Opening and closing
//

static void Open(void)
{
    consoleactive = true;
    scrollback = 0;
    I_StartTextInput(0, 0, SCREENWIDTH, SCREENHEIGHT / 2);
#ifdef __ANDROID__
    // The phone's keyboard comes up only for SDL's own text input.
    SDL_StartTextInput();
#endif
    if (numconlines == 0)
    {
        C_Printf("Daniel DOOM console, build " __DATE__ " " __TIME__ " UTC.");
        C_Printf("Type HELP for the commands.");
    }
}

void C_Open(void)
{
    if (!consoleactive)
    {
        Open();
    }
}

static void Close(void)
{
    consoleactive = false;
    I_StopTextInput();
#ifdef __ANDROID__
    SDL_StopTextInput();
#endif
}

//
// Levels
//

static void MapLumpName(char *buf, int episode, int map)
{
    if (gamemode == commercial)
    {
        M_snprintf(buf, 9, "MAP%02d", map);
    }
    else
    {
        M_snprintf(buf, 9, "E%dM%d", episode, map);
    }
}

static boolean MapExists(int episode, int map)
{
    char name[9];

    if (gamemode == commercial)
    {
        if (map < 1 || map > 99)
        {
            return false;
        }
    }
    else if (episode < 1 || episode > 6 || map < 1 || map > 9
          || (gamemode == shareware && episode > 1))
    {
        return false;
    }
    MapLumpName(name, episode, map);
    return W_CheckNumForName(name) >= 0;
}

// Every level of the game in order (E1M1..E6M9 or MAP01..MAP99).
static int ListMaps(int *eps, int *maps, int max)
{
    int n = 0, e, m;

    if (gamemode == commercial)
    {
        for (m = 1; m <= 99 && n < max; m++)
        {
            if (MapExists(1, m))
            {
                eps[n] = 1;
                maps[n++] = m;
            }
        }
    }
    else
    {
        for (e = 1; e <= 6; e++)
        {
            for (m = 1; m <= 9 && n < max; m++)
            {
                if (MapExists(e, m))
                {
                    eps[n] = e;
                    maps[n++] = m;
                }
            }
        }
    }
    return n;
}

static boolean CanChangeLevel(void)
{
    if (netgame)
    {
        C_Printf("Not in a net game.");
        return false;
    }
    return true;
}

static void GoTo(int episode, int map)
{
    char name[9];
    skill_t skill = gamestate == GS_LEVEL ? gameskill : startskill;

    MapLumpName(name, episode, map);
    C_Printf("Going to %s.", name);
    G_DeferedInitNew(skill, episode, map);
    Close();
}

static void StepLevel(int dir)
{
    int eps[600], maps[600];
    int n = ListMaps(eps, maps, 600), i, cur = -1;

    if (!CanChangeLevel())
    {
        return;
    }
    if (n == 0)
    {
        C_Printf("No levels found.");
        return;
    }
    if (gamestate == GS_LEVEL)
    {
        for (i = 0; i < n; i++)
        {
            if (maps[i] == gamemap
             && (gamemode == commercial || eps[i] == gameepisode))
            {
                cur = i;
                break;
            }
        }
    }
    if (cur < 0)
    {
        i = dir > 0 ? 0 : n - 1;
    }
    else
    {
        i = (cur + dir + n) % n;
    }
    GoTo(eps[i], maps[i]);
}

// "e2m3", "map15", "15", "2 3", "23" (episode 2, map 3, as IDCLEV).
static boolean ParseMap(int argc, char **argv, int *episode, int *map)
{
    const char *a = argv[1];

    if (argc >= 3)
    {
        *episode = atoi(argv[1]);
        *map = atoi(argv[2]);
    }
    else if ((a[0] == 'e' || a[0] == 'E') && (a[2] == 'm' || a[2] == 'M'))
    {
        *episode = a[1] - '0';
        *map = atoi(a + 3);
    }
    else if (!strncasecmp(a, "map", 3))
    {
        *episode = 1;
        *map = atoi(a + 3);
    }
    else if (gamemode == commercial)
    {
        *episode = 1;
        *map = atoi(a);
    }
    else if (strlen(a) == 2 && isdigit((unsigned char) a[0]))
    {
        *episode = a[0] - '0';
        *map = a[1] - '0';
    }
    else
    {
        *episode = gamestate == GS_LEVEL ? gameepisode : 1;
        *map = atoi(a);
    }
    if (gamemode == commercial)
    {
        *episode = 1;
    }
    return MapExists(*episode, *map);
}

//
// Commands
//

typedef struct
{
    const char *name;
    const char *alias;
    void (*func) (int argc, char **argv);
    const char *usage;
    const char *help;
} command_t;

static player_t *Player(void)
{
    return &players[consoleplayer];
}

// The cheats need a level, a single player, and no demo playing.
static boolean CanCheat(void)
{
    if (gamestate != GS_LEVEL)
    {
        C_Printf("Start a game first.");
        return false;
    }
    if (netgame)
    {
        C_Printf("Not in a net game.");
        return false;
    }
    if (demoplayback)
    {
        C_Printf("Not while a demo plays.");
        return false;
    }
    return true;
}

static boolean NeedLive(void)
{
    if (Player()->playerstate != PST_LIVE)
    {
        C_Printf("You are dead. RESURRECT first.");
        return false;
    }
    return true;
}

static void Cmd_Help(int argc, char **argv);

static void Cmd_Map(int argc, char **argv)
{
    int episode, map;

    if (argc < 2)
    {
        if (gamestate == GS_LEVEL)
        {
            char name[9];

            MapLumpName(name, gameepisode, gamemap);
            C_Printf("Now on %s.", name);
        }
        C_Printf("Usage: MAP E1M1 / MAP 7 / MAP MAP07");
        return;
    }
    if (!CanChangeLevel())
    {
        return;
    }
    if (!ParseMap(argc, argv, &episode, &map))
    {
        C_Printf("No such level in this game.");
        return;
    }
    GoTo(episode, map);
}

static void Cmd_Next(int argc, char **argv)
{
    StepLevel(1);
}

static void Cmd_Prev(int argc, char **argv)
{
    StepLevel(-1);
}

static void Cmd_Restart(int argc, char **argv)
{
    if (gamestate != GS_LEVEL)
    {
        C_Printf("Start a game first.");
        return;
    }
    if (CanChangeLevel())
    {
        GoTo(gameepisode, gamemap);
    }
}

static void Cmd_Skill(int argc, char **argv)
{
    int s;

    if (argc < 2)
    {
        C_Printf("Skill %d. SKILL 1-5 restarts the level at that skill.",
                 (gamestate == GS_LEVEL ? gameskill : startskill) + 1);
        return;
    }
    s = atoi(argv[1]);
    if (s < 1 || s > 5)
    {
        C_Printf("Skill is 1 to 5.");
        return;
    }
    if (gamestate != GS_LEVEL)
    {
        startskill = s - 1;
        C_Printf("New games start at skill %d.", s);
        return;
    }
    if (CanChangeLevel())
    {
        G_DeferedInitNew(s - 1, gameepisode, gamemap);
        C_Printf("Restarting at skill %d.", s);
        Close();
    }
}

static void Cmd_Freeze(int argc, char **argv)
{
    if (!CanCheat())
    {
        return;
    }
    freeze_mode = !freeze_mode;
    C_Printf(freeze_mode ? "Monsters and projectiles frozen."
                         : "Everything moves again.");
    Player()->message = freeze_mode ? "FREEZE ON" : "FREEZE OFF";
}

static void Cmd_Resurrect(int argc, char **argv)
{
    if (!CanCheat())
    {
        return;
    }
    if (ST_ConsoleResurrect())
    {
        C_Printf("Back from the dead.");
        Close();
    }
    else
    {
        C_Printf("You are not dead.");
    }
}

static void Cmd_God(int argc, char **argv)
{
    player_t *p = Player();

    if (!CanCheat())
    {
        return;
    }
    if (p->playerstate == PST_DEAD)
    {
        ST_ConsoleResurrect();
    }
    p->cheats ^= CF_GODMODE;
    if (p->cheats & CF_GODMODE)
    {
        p->health = deh_god_mode_health;
        if (p->mo)
        {
            p->mo->health = p->health;
        }
    }
    p->message = DEH_String((p->cheats & CF_GODMODE) ? STSTR_DQDON
                                                      : STSTR_DQDOFF);
    C_Printf("God mode %s.", (p->cheats & CF_GODMODE) ? "on" : "off");
}

static void Cmd_Noclip(int argc, char **argv)
{
    player_t *p = Player();

    if (!CanCheat())
    {
        return;
    }
    p->cheats ^= CF_NOCLIP;
    p->message = DEH_String((p->cheats & CF_NOCLIP) ? STSTR_NCON : STSTR_NCOFF);
    C_Printf("No clipping %s.", (p->cheats & CF_NOCLIP) ? "on" : "off");
}

static void Cmd_Give(int argc, char **argv)
{
    int i, h = 0, a = 0, w = 0, am = 0, k = 0, b = 0;

    if (!CanCheat() || !NeedLive())
    {
        return;
    }
    if (argc < 2)
    {
        C_Printf("Usage: GIVE ALL / HEALTH / ARMOR / WEAPONS / AMMO / "
                 "KEYS / BACKPACK (any of them)");
        return;
    }
    for (i = 1; i < argc; i++)
    {
        const char *s = argv[i];

        if (!strcasecmp(s, "all"))
            h = a = w = am = k = b = 1;
        else if (!strncasecmp(s, "health", 6))
            h = 1;
        else if (!strncasecmp(s, "armo", 4))
            a = 1;
        else if (!strncasecmp(s, "weapon", 6))
            w = 1;
        else if (!strcasecmp(s, "ammo"))
            am = 1;
        else if (!strncasecmp(s, "key", 3))
            k = 1;
        else if (!strcasecmp(s, "backpack"))
            b = 1;
        else
        {
            C_Printf("Nothing called %s to give.", s);
            return;
        }
    }
    ST_ConsoleGive(h, a, w, am, k, b);
    C_Printf("Given.");
}

// Names for spawn; any thing's editor number works too.
static const struct { const char *name; mobjtype_t type; } spawnnames[] = {
    {"zombieman", MT_POSSESSED}, {"zombie", MT_POSSESSED},
    {"shotgunguy", MT_SHOTGUY}, {"sergeant", MT_SHOTGUY},
    {"chaingunner", MT_CHAINGUY}, {"imp", MT_TROOP},
    {"demon", MT_SERGEANT}, {"pinky", MT_SERGEANT},
    {"spectre", MT_SHADOWS}, {"lostsoul", MT_SKULL},
    {"cacodemon", MT_HEAD}, {"caco", MT_HEAD},
    {"hellknight", MT_KNIGHT}, {"baron", MT_BRUISER},
    {"revenant", MT_UNDEAD}, {"mancubus", MT_FATSO},
    {"arachnotron", MT_BABY}, {"painelemental", MT_PAIN},
    {"archvile", MT_VILE}, {"cyberdemon", MT_CYBORG},
    {"spidermastermind", MT_SPIDER}, {"ss", MT_WOLFSS},
    {"barrel", MT_BARREL},
};

static void Cmd_Spawn(int argc, char **argv)
{
    player_t *p = Player();
    mobjtype_t type = NUMMOBJTYPES;
    mobj_t *mo;
    fixed_t dist;
    angle_t an;
    int i;

    if (!CanCheat())
    {
        return;
    }
    if (argc < 2 || p->mo == NULL)
    {
        C_Printf("Usage: SPAWN NAME (IMP, DEMON, SPECTRE ...) or number.");
        return;
    }
    for (i = 0; i < arrlen(spawnnames); i++)
    {
        if (!strcasecmp(argv[1], spawnnames[i].name))
        {
            type = spawnnames[i].type;
        }
    }
    if (type == NUMMOBJTYPES && isdigit((unsigned char) argv[1][0]))
    {
        const int num = atoi(argv[1]);

        for (i = 0; i < NUMMOBJTYPES; i++)
        {
            if (mobjinfo[i].doomednum == num)
            {
                type = i;
                break;
            }
        }
    }
    if (type == NUMMOBJTYPES)
    {
        C_Printf("No thing called %s.", argv[1]);
        return;
    }
    an = p->mo->angle >> ANGLETOFINESHIFT;
    dist = p->mo->radius + mobjinfo[type].radius + 32 * FRACUNIT;
    mo = P_SpawnMobj(p->mo->x + FixedMul(dist, finecosine[an]),
                     p->mo->y + FixedMul(dist, finesine[an]),
                     ONFLOORZ, type);
    mo->angle = p->mo->angle + ANG180;
    if (mo->flags & MF_COUNTKILL)
    {
        totalkills++;
    }
    C_Printf("Spawned.");
}

static void Cmd_Tp(int argc, char **argv)
{
    player_t *p = Player();
    fixed_t x, y;

    if (!CanCheat())
    {
        return;
    }
    if (argc < 3 || p->mo == NULL)
    {
        C_Printf("Usage: TP X Y [ANGLE]. POS shows where you are.");
        return;
    }
    x = atoi(argv[1]) * FRACUNIT;
    y = atoi(argv[2]) * FRACUNIT;
    if (!P_TeleportMove(p->mo, x, y))
    {
        C_Printf("Something is in the way there.");
        return;
    }
    p->mo->z = p->mo->floorz;
    p->viewz = p->mo->z + p->viewheight;
    if (argc > 3)
    {
        p->mo->angle = (angle_t) (((int64_t) atoi(argv[3]) % 360) * ANG1);
    }
    // No interpolation from the old place.
    p->mo->oldx = p->mo->x;
    p->mo->oldy = p->mo->y;
    p->mo->oldz = p->mo->z;
    p->mo->oldangle = p->mo->angle;
    p->oldviewz = p->viewz;
    C_Printf("X %d  Y %d", x >> FRACBITS, y >> FRACBITS);
}

static void Cmd_Kill(int argc, char **argv)
{
    int n;

    if (!CanCheat())
    {
        return;
    }
    n = ST_ConsoleMassacre();
    C_Printf("%d monster%s killed.", n, n == 1 ? "" : "s");
}

static void Cmd_Die(int argc, char **argv)
{
    player_t *p = Player();

    if (!CanCheat())
    {
        return;
    }
    if (p->playerstate == PST_DEAD || p->mo == NULL)
    {
        C_Printf("You are already dead.");
        return;
    }
    // 10000 gets past god mode and invulnerability, as in the original.
    P_DamageMobj(p->mo, NULL, NULL, 10000);
    C_Printf("You died. RESURRECT brings you back.");
}

static void Cmd_Pad(int argc, char **argv)
{
    I_DescribeGamepad(C_Printf);
}

static void Cmd_Pos(int argc, char **argv)
{
    mobj_t *mo = Player()->mo;

    if (gamestate != GS_LEVEL || mo == NULL)
    {
        C_Printf("Start a game first.");
        return;
    }
    C_Printf("X %d  Y %d  Z %d  ANGLE %d  EYES %d  HEIGHT %d",
             mo->x >> FRACBITS, mo->y >> FRACBITS, mo->z >> FRACBITS,
             (int) ((uint64_t) mo->angle * 360 >> 32),
             (Player()->viewz - mo->z) >> FRACBITS, mo->height >> FRACBITS);
}

static void Cmd_Fov(int argc, char **argv)
{
    if (argc >= 2)
    {
        crispy->fov = atoi(argv[1]);
        crispy->fov = R_FieldOfView();
        setsizeneeded = true;
    }
    C_Printf("Field of view %d (Doom's own is 90; 60 to 130).",
             R_FieldOfView());
}

// Look up (positive) or down; the units are those of the look keys.
static void Cmd_Look(int argc, char **argv)
{
    player_t *p = Player();

    if (argc >= 2)
    {
        const int up = P_TruePitch() ? TRUEPITCH_MAX : LOOKDIRMAX;
        const int down = P_TruePitch() ? TRUEPITCH_MAX : LOOKDIRMIN;

        p->lookdir = BETWEEN(-down * MLOOKUNIT, up * MLOOKUNIT,
                             atoi(argv[1]) * MLOOKUNIT);
        p->oldlookdir = p->lookdir;
    }
    C_Printf("Looking %d (up to %d up, %d down).", p->lookdir / MLOOKUNIT,
             P_TruePitch() ? TRUEPITCH_MAX : LOOKDIRMAX,
             P_TruePitch() ? TRUEPITCH_MAX : LOOKDIRMIN);
}

static void Cmd_Fps(int argc, char **argv)
{
    crispy->showfps = !crispy->showfps;
    C_Printf("FPS counter %s.", crispy->showfps ? "on" : "off");
}

static void Cmd_Set(int argc, char **argv)
{
    const char *v;
    char value[256];
    int i;

    if (argc < 2)
    {
        C_Printf("Usage: SET NAME [VALUE]. CVARLIST shows the names.");
        return;
    }
    v = M_GetVariableText(argv[1]);
    if (v == NULL)
    {
        C_Printf("No setting called %s.", argv[1]);
        return;
    }
    if (argc < 3)
    {
        C_Printf("%s is %s", argv[1], v);
        return;
    }
    value[0] = '\0';
    for (i = 2; i < argc; i++)
    {
        if (i > 2)
        {
            M_StringConcat(value, " ", sizeof(value));
        }
        M_StringConcat(value, argv[i], sizeof(value));
    }
    M_SetVariable(argv[1], value);
    C_Printf("%s is now %s", argv[1], M_GetVariableText(argv[1]));
}

static void Cmd_CvarList(int argc, char **argv)
{
    const char *name;
    int i, n = 0;

    for (i = 0; (name = M_GetVariableName(i)) != NULL; i++)
    {
        if (argc >= 2 && M_StrCaseStr(name, argv[1]) == NULL)
        {
            continue;
        }
        C_Printf("%s %s", name, M_GetVariableText(name));
        n++;
    }
    C_Printf("%d setting%s. PGUP/PGDN scroll.", n, n == 1 ? "" : "s");
}

static void Cmd_Clear(int argc, char **argv)
{
    numconlines = 0;
    scrollback = 0;
}

// Finishes the level as its exit would; "secret" takes the secret exit.
static void Cmd_ExitLevel(int argc, char **argv)
{
    if (gamestate != GS_LEVEL || (!MP_Active() && !CanChangeLevel()))
    {
        C_Printf("Start a game first.");
        return;
    }
    if (argc > 1 && !strcasecmp(argv[1], "secret"))
    {
        G_SecretExitLevel();
    }
    else
    {
        G_ExitLevel();
    }
    Close();
}

static void Cmd_Quit(int argc, char **argv)
{
    I_Quit();
}

static const command_t commands[] = {
    {"help",      "?",        Cmd_Help,      "[COMMAND]",  "list the commands"},
    {"map",       "warp",     Cmd_Map,       "LEVEL",      "go to a level: E1M3, MAP07, 7"},
    {"next",      "nextmap",  Cmd_Next,      "",           "go to the next level"},
    {"prev",      "prevmap",  Cmd_Prev,      "",           "go to the previous level"},
    {"exitlevel", "endlevel", Cmd_ExitLevel, "[SECRET]",   "finish the level, with the intermission"},
    {"restart",   NULL,       Cmd_Restart,   "",           "start this level again"},
    {"skill",     NULL,       Cmd_Skill,     "[1-5]",      "show or change the skill"},
    {"freeze",    NULL,       Cmd_Freeze,    "",           "stop or start monsters and projectiles"},
    {"resurrect", "revive",   Cmd_Resurrect, "",           "come back to life where you died"},
    {"god",       "iddqd",    Cmd_God,       "",           "god mode on or off"},
    {"noclip",    "idclip",   Cmd_Noclip,    "",           "walk through walls on or off"},
    {"give",      NULL,       Cmd_Give,      "WHAT",       "ALL HEALTH ARMOR WEAPONS AMMO KEYS BACKPACK"},
    {"kill",      "killem",   Cmd_Kill,      "",           "kill every monster"},
    {"die",       "suicide",  Cmd_Die,       "",           "kill yourself"},
    {"spawn",     "summon",   Cmd_Spawn,     "NAME",       "put a monster or thing in front of you"},
    {"pos",       NULL,       Cmd_Pos,       "",           "where you are"},
    {"pad",       NULL,       Cmd_Pad,       "",           "the gamepad, as the game sees it"},
    {"tp",        "teleport", Cmd_Tp,        "X Y [ANGLE]", "go to a place on the map"},
    {"fov",       NULL,       Cmd_Fov,       "[DEGREES]",  "field of view"},
    {"look",      NULL,       Cmd_Look,      "[AMOUNT]",   "look up (+) or down (-)"},
    {"fps",       NULL,       Cmd_Fps,       "",           "FPS counter on or off"},
    {"set",       "get",      Cmd_Set,       "NAME [VALUE]", "show or change any setting"},
    {"cvarlist",  NULL,       Cmd_CvarList,  "[PART]",     "list the settings"},
    {"clear",     "cls",      Cmd_Clear,     "",           "clear the console"},
    {"quit",      "exit",     Cmd_Quit,      "",           "quit the game"},
};

static void Cmd_Help(int argc, char **argv)
{
    int i;

    for (i = 0; i < (int) arrlen(commands); i++)
    {
        if (argc >= 2 && strcasecmp(argv[1], commands[i].name))
        {
            continue;
        }
        C_Printf("%s %s - %s", commands[i].name, commands[i].usage,
                 commands[i].help);
    }
    if (argc < 2)
    {
        C_Printf("UP/DOWN: earlier commands. TAB completes. "
                 "PGUP/PGDN scroll. ESC or the console key closes.");
    }
}

void C_Execute(const char *line)
{
    char buf[INPUTLEN];
    char *argv[16];
    int argc = 0, i;
    char *p;

    M_StringCopy(buf, line, sizeof(buf));
    for (p = strtok(buf, " \t"); p != NULL && argc < 16; p = strtok(NULL, " \t"))
    {
        argv[argc++] = p;
    }
    if (argc == 0)
    {
        return;
    }
    for (i = 0; i < (int) arrlen(commands); i++)
    {
        if (!strcasecmp(argv[0], commands[i].name)
         || (commands[i].alias && !strcasecmp(argv[0], commands[i].alias)))
        {
            commands[i].func(argc, argv);
            return;
        }
    }
    // A setting's name alone shows it; with a value, sets it.
    if (M_GetVariableText(argv[0]) != NULL)
    {
        char *setargv[16];

        setargv[0] = "set";
        for (i = 0; i < argc && i < 15; i++)
        {
            setargv[i + 1] = argv[i];
        }
        Cmd_Set(argc + 1 > 16 ? 16 : argc + 1, setargv);
        return;
    }
    C_Printf("Unknown command %s. Type HELP.", argv[0]);
}

// Commands given with -command, run once the first level has started.
void C_StartupCommands(void)
{
    static boolean done;
    char buf[1024];
    char *cmd, *next;
    int p;

    if (done)
    {
        return;
    }
    done = true;

    //!
    // @arg <commands>
    // @category game
    //
    // Console commands to run when the first level starts, separated by
    // semicolons, e.g. -command "tp 0 0 90; freeze".
    //
    p = M_CheckParmWithArgs("-command", 1);
    if (p == 0)
    {
        return;
    }
    M_StringCopy(buf, myargv[p + 1], sizeof(buf));
    for (cmd = buf; cmd != NULL; cmd = next)
    {
        next = strchr(cmd, ';');
        if (next != NULL)
        {
            *next++ = '\0';
        }
        while (*cmd == ' ')
        {
            cmd++;
        }
        C_Execute(cmd);
    }
}

//
// Input
//

static void Complete(void)
{
    const char *match = NULL, *name;
    int matches = 0, i, len = (int) strlen(input);

    if (len == 0 || strchr(input, ' ') != NULL)
    {
        return;
    }
    for (i = 0; i < (int) arrlen(commands); i++)
    {
        if (!strncasecmp(input, commands[i].name, len))
        {
            match = commands[i].name;
            matches++;
        }
    }
    for (i = 0; (name = M_GetVariableName(i)) != NULL; i++)
    {
        if (!strncasecmp(input, name, len))
        {
            match = name;
            matches++;
        }
    }
    if (matches == 1)
    {
        M_snprintf(input, sizeof(input), "%s ", match);
        cursor = (int) strlen(input);
    }
    else if (matches > 1)
    {
        for (i = 0; i < (int) arrlen(commands); i++)
        {
            if (!strncasecmp(input, commands[i].name, len))
            {
                C_Printf("  %s", commands[i].name);
            }
        }
        for (i = 0; (name = M_GetVariableName(i)) != NULL; i++)
        {
            if (!strncasecmp(input, name, len))
            {
                C_Printf("  %s", name);
            }
        }
    }
}

static void Submit(void)
{
    char line[INPUTLEN];

    M_StringCopy(line, input, sizeof(line));
    input[0] = '\0';
    cursor = 0;

    C_Printf("] %s", line);
    if (line[0] != '\0'
     && (numhistory == 0
      || strcmp(history[(numhistory - 1) % HISTORY], line)))
    {
        M_StringCopy(history[numhistory % HISTORY], line, INPUTLEN);
        numhistory++;
    }
    histpos = numhistory;
    C_Execute(line);
}

static void History(int dir)
{
    int oldest = numhistory > HISTORY ? numhistory - HISTORY : 0;

    histpos += dir;
    if (histpos < oldest)
    {
        histpos = oldest;
    }
    if (histpos >= numhistory)
    {
        histpos = numhistory;
        input[0] = '\0';
    }
    else
    {
        M_StringCopy(input, history[histpos % HISTORY], sizeof(input));
    }
    cursor = (int) strlen(input);
}

boolean C_Responder(event_t *ev)
{
    int key, len;

    if (!consoleactive)
    {
        if (ev->type == ev_keydown && key_console > 0
         && ev->data1 == key_console && !menuactive)
        {
            Open();
            return true;
        }
        return false;
    }

    // Let go of held keys normally, so nothing stays pressed; everything
    // else is the console's while it is open.
    if (ev->type == ev_keyup)
    {
        return false;
    }
    if (ev->type == ev_joystick)
    {
        // B on a gamepad closes the console (it may have been opened
        // from the menu with no keyboard at hand).
        static boolean back_held = true;
        boolean back = (ev->data1 & JOY_MENU_BACK_BIT) != 0;

        if (back && !back_held)
        {
            back_held = true;
            Close();
            return true;
        }
        back_held = back;
        return true;
    }
    if (ev->type != ev_keydown)
    {
        return ev->type == ev_mouse;
    }

    key = ev->data1;
    len = (int) strlen(input);

    if (key == KEY_ESCAPE || (key_console > 0 && key == key_console))
    {
        Close();
        return true;
    }
    switch (key)
    {
        case KEY_ENTER:
            Submit();
            return true;
        case KEY_BACKSPACE:
            if (cursor > 0)
            {
                memmove(input + cursor - 1, input + cursor, len - cursor + 1);
                cursor--;
            }
            return true;
        case KEY_DEL:
            if (cursor < len)
            {
                memmove(input + cursor, input + cursor + 1, len - cursor);
            }
            return true;
        case KEY_LEFTARROW:
            if (cursor > 0)
                cursor--;
            return true;
        case KEY_RIGHTARROW:
            if (cursor < len)
                cursor++;
            return true;
        case KEY_HOME:
            cursor = 0;
            return true;
        case KEY_END:
            cursor = len;
            return true;
        case KEY_UPARROW:
            History(-1);
            return true;
        case KEY_DOWNARROW:
            History(1);
            return true;
        case KEY_PGUP:
            scrollback += 5;
            return true;
        case KEY_PGDN:
            scrollback = scrollback > 5 ? scrollback - 5 : 0;
            return true;
        case KEY_TAB:
            Complete();
            return true;
        default:
            break;
    }

    if (ev->data3 >= 32 && ev->data3 < 127 && len < INPUTLEN - 1)
    {
        memmove(input + cursor + 1, input + cursor, len - cursor + 1);
        input[cursor++] = (char) ev->data3;
    }
    return true;
}

//
// Drawing
//

static void DrawString(int x, int y, const char *s)
{
    for (; *s; s++)
    {
        int c = toupper((unsigned char) *s) - HU_FONTSTART;

        if (*s != ' ' && c >= 0 && c < HU_FONTSIZE && hu_font[c] != NULL)
        {
            V_DrawPatch(x, y, hu_font[c]);
        }
        x += CharWidth(*s);
    }
}

// Darken the top of the screen. In the hardware renderer the 3D view
// shows through the 2D layer; there the shadow marker darkens it.
static void DrawBackground(int h)
{
    const boolean gl = R_GL_Active();
    pixel_t *p = I_VideoBuffer, *end = I_VideoBuffer + SCREENWIDTH * h;

    for (; p < end; p++)
    {
#ifndef CRISPY_TRUECOLOR
        if (gl && (*p == I_GL_HOLE || *p == I_GL_SHADOW
                || *p == I_GL_SHADOW_LIGHT))
        {
            *p = I_GL_SHADOW;
        }
        else
        {
            *p = colormaps[22 * 256 + *p];
        }
#else
        *p = I_BlendDark(*p, 0x50);
#endif
    }
    // a red rule along the bottom
    V_DrawFilledBox(0, h - HIRES(1) < 0 ? 0 : h - HIRES(1), SCREENWIDTH,
                    HIRES(1) > 0 ? HIRES(1) : 1,
#ifndef CRISPY_TRUECOLOR
                    176
#else
                    pal_color[176]
#endif
                    );
}

void C_Drawer(void)
{
    int x0 = 4 - WIDESCREENDELTA;
    int y, i, n, rows;
    char shown[INPUTLEN + 2];

    if (!consoleactive)
    {
        return;
    }

    DrawBackground(HIRES(CON_HEIGHT));

    // the input line, with a cursor that blinks
    y = CON_HEIGHT - LINE_H;
    DrawString(x0, y, "]");
    M_StringCopy(shown, input, sizeof(shown));
    DrawString(x0 + 8, y, shown);
    if ((I_GetTime() / 8) & 1)
    {
        shown[cursor] = '\0';
        DrawString(x0 + 8 + TextWidth(shown), y + 1, "_");
    }

    // the output, newest at the bottom
    rows = (CON_HEIGHT - LINE_H - 2) / LINE_H;
    n = numconlines < MAXLINES ? numconlines : MAXLINES;
    if (scrollback > n - rows)
    {
        scrollback = n - rows > 0 ? n - rows : 0;
    }
    for (i = 0; i < rows && i < n - scrollback; i++)
    {
        int idx = numconlines - 1 - scrollback - i;

        DrawString(x0, CON_HEIGHT - LINE_H * (i + 2) - 2,
                   conlines[idx % MAXLINES]);
    }
}
