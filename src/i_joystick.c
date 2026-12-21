//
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
//       SDL Joystick code.
//


#include "SDL.h"
#include "SDL_joystick.h"
#include "SDL_gamecontroller.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "doomtype.h"
#include "d_event.h"
#include "i_joystick.h"
#include "i_system.h"

#include "m_config.h"
#include "m_controls.h"
#include "d_loop.h"
#include "m_fixed.h"
#include "m_misc.h"

static SDL_GameController *gamepad = NULL;
// [Daniel DOOM] split screen: the second player's controller
// [Daniel DOOM] split screen: players 2 to 4's controllers
#define EXTRA_PADS 3
static SDL_GameController *extra_pads[EXTRA_PADS];

// which player's controller I_Rumble and friends shake (0: player 1's)
int i_rumble_player = 0;

// [Daniel DOOM] people playing at this PC (bots are not counted): with 2,
// the second one gets a controller
int i_pad_players = 1;
static SDL_Joystick *joystick = NULL;
static int GetAxisState(int axis, int invert, int dead_zone);
static boolean gamepad_subsystem = false;

// Configuration variables:

// Standard default.cfg Joystick enable/disable

static int usejoystick = 0;

// Use SDL_gamecontroller interface for the selected device
static int use_gamepad = 0;

// SDL_GameControllerType of gamepad
static int gamepad_type = 0;

// SDL GUID and index of the joystick to use.
static char *joystick_guid = "";
static int joystick_index = -1;

// Which joystick axis to use for horizontal movement, and whether to
// invert the direction:

static int joystick_x_axis = 0;
static int joystick_x_invert = 0;

// Which joystick axis to use for vertical movement, and whether to
// invert the direction:

static int joystick_y_axis = 1;
static int joystick_y_invert = 0;

// Which joystick axis to use for strafing?

static int joystick_strafe_axis = -1;
static int joystick_strafe_invert = 0;

// Which joystick axis to use for looking?

static int joystick_look_axis = -1;
static int joystick_look_invert = 0;

// Configurable dead zone for each axis, specified as a percentage of the axis
// max value.
static int joystick_x_dead_zone = 33;
static int joystick_y_dead_zone = 33;
static int joystick_strafe_dead_zone = 33;
static int joystick_look_dead_zone = 33;

int use_analog = 1; // [crispy] use analog by default

int joystick_turn_sensitivity = 10;
int joystick_move_sensitivity = 10;
int joystick_look_sensitivity = 10;

// Daniel DOOM: controller rumble strength, 0 (off) to 3 (full).
int joystick_rumble = 3;

// Daniel DOOM: DualSense adaptive trigger effects on (1) or off (0).
int joystick_triggers = 1;

// Virtual to physical button joystick button mapping. By default this
// is a straight mapping.
static int joystick_physical_buttons[NUM_VIRTUAL_BUTTONS] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
};

static void ResetTriggerEffects(void);

void I_ShutdownGamepad(void)
{
    {
        int k;

        for (k = 0; k < EXTRA_PADS; k++)
        {
            if (extra_pads[k] != NULL)
            {
                SDL_GameControllerClose(extra_pads[k]);
                extra_pads[k] = NULL;
            }
        }
    }

    if (gamepad != NULL)
    {
        ResetTriggerEffects();   // the pad keeps an effect after we quit
        SDL_GameControllerClose(gamepad);
        gamepad = NULL;
    }

    if (SDL_WasInit(SDL_INIT_GAMECONTROLLER))
    {
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
}

// The controller page (I_PadSetup): how long it stays "on screen", and the
// choices made there, by controller (-1: none for that player)
static Uint32 pad_setup_until;      // SDL_GetTicks
static boolean pads_chosen = false;
static SDL_JoystickID pad_choice[EXTRA_PADS + 1];

static SDL_JoystickID PadID(SDL_GameController *pad)
{
    return pad != NULL
           ? SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) : -1;
}

// [Daniel DOOM] the device is already one of the players' controllers
static boolean IndexTaken(int index)
{
    const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);

    int k;

    if (gamepad != NULL && id == PadID(gamepad))
    {
        return true;
    }
    for (k = 0; k < EXTRA_PADS; k++)
    {
        if (extra_pads[k] != NULL && id == PadID(extra_pads[k]))
        {
            return true;
        }
    }
    return false;
}

static int PadPlayers(void)
{
    return !SDL_TICKS_PASSED(SDL_GetTicks(), pad_setup_until)
           ? EXTRA_PADS + 1 : i_pad_players;
}

// The player among those playing who was given this controller on the
// controller page, or -1.
static int PadOwner(SDL_JoystickID id)
{
    int k;

    for (k = 0; pads_chosen && k < EXTRA_PADS + 1 && k < PadPlayers(); k++)
    {
        if (pad_choice[k] == id)
        {
            return k;
        }
    }
    return -1;
}

static int FindGamepadFor(int player)
{
    int i, owner, any = -1;

    for (i = 0; i < SDL_NumJoysticks(); ++i)
    {
        if (!SDL_IsGameController(i) || IndexTaken(i))
        {
            continue;
        }
        owner = PadOwner(SDL_JoystickGetDeviceInstanceID(i));
        if (owner == player)
        {
            return i;
        }
        if (owner < 0 && any < 0)
        {
            any = i;
        }
    }
    return any;
}

static int FindFirstGamepad(void)
{
    int i;
    int gamepadindex = -1;

    for (i = 0; i < SDL_NumJoysticks(); ++i)
    {
        if (SDL_IsGameController(i) && !IndexTaken(i))
        {
            gamepadindex = i;
            break;
        }
    }

    return gamepadindex;
}

static int FindSpecificGamepad(SDL_JoystickGUID guid)
{
    SDL_JoystickGUID dev_guid;
    int i;
    int gamepadindex = -1;

    for (i = 0; i < SDL_NumJoysticks(); ++i)
    {
        dev_guid = SDL_JoystickGetDeviceGUID(i);
        if (!memcmp(&guid, &dev_guid, sizeof(SDL_JoystickGUID)))
        {
            gamepadindex = i;
            break;
        }
    }

    return gamepadindex;
}

static int DeviceIndexGamepad(void)
{
    SDL_JoystickGUID guid, dev_guid;
    int index = -1;

    if (strcmp(joystick_guid, ""))
    {
        guid = SDL_JoystickGetGUIDFromString(joystick_guid);

        // First, look for the gamepad at the previously-used index.
        if (joystick_index >= 0 && joystick_index < SDL_NumJoysticks())
        {
            dev_guid = SDL_JoystickGetDeviceGUID(joystick_index);
            if (!memcmp(&guid, &dev_guid, sizeof(SDL_JoystickGUID))
             && !IndexTaken(joystick_index))
            {
                return joystick_index;
            }
        }

        // Maybe the index has moved?
        index = FindSpecificGamepad(guid);
        if (index >= 0 && IndexTaken(index))
        {
            index = -1;
        }
    }

    // If the previous gamepad isn't present, see if a different one is
    // available.
    if (index < 0)
    {
        index = FindFirstGamepad();
    }

    return index;
}

// Daniel DOOM: say in the log what the pad can do, so missing rumble
// (for instance trigger rumble on an Xbox pad reached through plain
// XInput) can be told apart from a bug.

static void LogRumbleSupport(void)
{
#if SDL_VERSION_ATLEAST(2, 0, 18)
    printf("  rumble: %s, trigger rumble: %s, type %d\n",
           SDL_GameControllerHasRumble(gamepad) ? "yes" : "no",
           SDL_GameControllerHasRumbleTriggers(gamepad) ? "yes" : "no",
           (int) SDL_GameControllerGetType(gamepad));
#endif
}

void I_InitGamepad(void)
{
    SDL_JoystickGUID guid;
    int index;

    if (!use_gamepad)
    {
        return;
    }

    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) < 0)
    {
        return;
    }

    gamepad_subsystem = true;
    index = DeviceIndexGamepad();

    // Daniel DOOM: keep the subsystem running with no pad attached, so a
    // controller plugged in later is picked up (see PollForGamepad).
    I_AtExit(I_ShutdownGamepad, true);

    if (index < 0)
    {
        printf("I_InitGamepad: No gamepad found (plug one in at any time).\n");
        return;
    }

    gamepad = SDL_GameControllerOpen(index);

    if (gamepad == NULL)
    {
        printf("I_InitGamepad: Failed to open gamepad: %s\n", SDL_GetError());
        return;
    }

    joystick_index = index;
    gamepad_type = SDL_GameControllerTypeForIndex(index);

    if (!strcmp(joystick_guid, ""))
    {
        joystick_guid = malloc(GUID_STRING_BUF_SIZE);
    }

    guid = SDL_JoystickGetDeviceGUID(joystick_index);
    SDL_JoystickGetGUIDString(guid, joystick_guid, GUID_STRING_BUF_SIZE);

    // GameController events do not fire if Joystick events are disabled.
    SDL_JoystickEventState(SDL_ENABLE);
    SDL_GameControllerEventState(SDL_ENABLE);

    printf("I_InitGamepad: %s\n", SDL_GameControllerName(gamepad));
    LogRumbleSupport();
}

// Daniel DOOM: hot-plugging.  Called once a tic while gamepad mode is on.

static void PollForGamepad(void)
{
    static int countdown = 0;
    int index;

    if (gamepad != NULL)
    {
        if (!SDL_GameControllerGetAttached(gamepad))
        {
            printf("I_UpdateGamepad: gamepad disconnected\n");
            ResetTriggerEffects();
            SDL_GameControllerClose(gamepad);
            gamepad = NULL;
        }
        return;
    }

    if (!gamepad_subsystem || --countdown > 0)
    {
        return;
    }

    countdown = 35;

    index = FindGamepadFor(0);

    if (index >= 0)
    {
        gamepad = SDL_GameControllerOpen(index);

        if (gamepad != NULL)
        {
            joystick_index = index;
            gamepad_type = SDL_GameControllerTypeForIndex(index);
            SDL_JoystickEventState(SDL_ENABLE);
            SDL_GameControllerEventState(SDL_ENABLE);
            printf("I_UpdateGamepad: connected %s\n",
                   SDL_GameControllerName(gamepad));
            LogRumbleSupport();
        }
    }
}

static int GetTriggerStateGamepad(SDL_GameControllerAxis trigger)
{
    return (SDL_GameControllerGetAxis(gamepad, trigger) > TRIGGER_THRESHOLD);
}

// Get the state of the given virtual button.

static int ReadButtonStateGamepad(int vbutton)
{
    int physbutton, state;

    // Map from virtual button to physical (SDL) button.
    if (vbutton < NUM_VIRTUAL_BUTTONS)
    {
        physbutton = joystick_physical_buttons[vbutton];
    }
    else
    {
        physbutton = vbutton;
    }

    switch (physbutton)
    {
        case GAMEPAD_BUTTON_TRIGGERLEFT:
            state = GetTriggerStateGamepad(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
            break;

        case GAMEPAD_BUTTON_TRIGGERRIGHT:
            state = GetTriggerStateGamepad(SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
            break;

        default:
            state = SDL_GameControllerGetButton(gamepad, physbutton);
            break;
    }

    return state;
}

// Get a bitmask of all currently-pressed buttons

static int GetButtonsStateGamepad(void)
{
    int i;
    int result = 0;

    for (i = 0; i < MAX_VIRTUAL_BUTTONS; ++i)
    {
        if (ReadButtonStateGamepad(i))
        {
            result |= 1u << i;
        }
    }

    return result;
}

// Read the state of an axis, inverting if necessary.

static int GetAxisStateGamepad(const int *axis_values, int axis, int invert,
                               int dead_zone)
{
    int result;

    // Axis -1 means disabled.

    if (axis < 0)
    {
        return 0;
    }

    // Dead zone is expressed as percentage of axis max value
    dead_zone = 32768 * dead_zone / 100;

    result = axis_values[axis];

    if (result < dead_zone && result > -dead_zone)
    {
        return 0;
    }

    if (invert)
    {
        result = -result;
    }

    result *= FRACUNIT / 32768; // Want FXP number between -1 and 1

    return result;
}

#define DIRECTION_DEADZONE (50 * 32768 / 100)

static int GetDirectionalInputGamepad(const int *axis_values)
{
    int value;
    int dpad = JOY_DIR_NONE;
    int leftstick = JOY_DIR_NONE;
    int rightstick = JOY_DIR_NONE;

    // Dpad.
    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_UP))
    {
        dpad |=  JOY_DIR_UP;
    }

    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_DOWN))
    {
        dpad |=  JOY_DIR_DOWN;
    }

    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_LEFT))
    {
        dpad |=  JOY_DIR_LEFT;
    }

    if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT))
    {
        dpad |= JOY_DIR_RIGHT;
    }

    // Left stick.
    value = axis_values[SDL_CONTROLLER_AXIS_LEFTY];

    if (value > DIRECTION_DEADZONE || value < -DIRECTION_DEADZONE)
    {
        if (value > 0)
        {
            leftstick |= JOY_DIR_DOWN;
        }
        else
        {
            leftstick |= JOY_DIR_UP;
        }
    }

    value = axis_values[SDL_CONTROLLER_AXIS_LEFTX];

    if (value > DIRECTION_DEADZONE || value < -DIRECTION_DEADZONE)
    {
        if (value > 0)
        {
            leftstick |= JOY_DIR_RIGHT;
        }
        else
        {
            leftstick |= JOY_DIR_LEFT;
        }
    }

    // Right stick.
    value = axis_values[SDL_CONTROLLER_AXIS_RIGHTX];

    if (value > DIRECTION_DEADZONE || value < -DIRECTION_DEADZONE)
    {
        if (value > 0)
        {
            rightstick |= JOY_DIR_RIGHT;
        }
        else
        {
            rightstick |= JOY_DIR_LEFT;
        }
    }

    value = axis_values[SDL_CONTROLLER_AXIS_RIGHTY];

    if (value > DIRECTION_DEADZONE || value < -DIRECTION_DEADZONE)
    {
        if (value > 0)
        {
            rightstick |= JOY_DIR_DOWN;
        }
        else
        {
            rightstick |= JOY_DIR_UP;
        }
    }

    return ((dpad << DPAD_SHIFT) | (leftstick << LSTICK_SHIFT) |
            (rightstick << RSTICK_SHIFT));
}

// [Daniel DOOM] Split screen: the first controller is player 1's (with the
// keyboard and mouse); the next ones connected are players 2 to 4's.
static void PollForExtraPads(void)
{
    static int countdown = 0;
    int k, index;
    const int players = PadPlayers();

    // player 1 holds the controller chosen for another who now plays
    if (gamepad != NULL && (k = PadOwner(PadID(gamepad))) > 0)
    {
        SDL_GameController *const t = gamepad;

        ResetTriggerEffects();
        gamepad = extra_pads[k - 1];
        extra_pads[k - 1] = t;
        if (gamepad != NULL)
        {
            gamepad_type = SDL_GameControllerGetType(gamepad);
        }
    }

    for (k = 0; k < EXTRA_PADS; k++)
    {
        SDL_GameController **pad = &extra_pads[k];

        if (*pad == NULL)
        {
            continue;
        }
        if (k + 1 >= players)
        {
            // fewer players now: back to player 1 if they have none
            if (gamepad == NULL)
            {
                gamepad = *pad;
            }
            else
            {
                SDL_GameControllerClose(*pad);
            }
            *pad = NULL;
        }
        else if (!SDL_GameControllerGetAttached(*pad))
        {
            printf("I_UpdateGamepad: player %d's gamepad disconnected\n", k + 2);
            SDL_GameControllerClose(*pad);
            *pad = NULL;
        }
    }
    // the first controller stays player 1's; the others get the next ones
    if (players < 2 || (gamepad == NULL && !pads_chosen) || !gamepad_subsystem
     || --countdown > 0)
    {
        return;
    }
    countdown = 35;
    for (k = 0; k + 1 < players && k < EXTRA_PADS; k++)
    {
        if (extra_pads[k] != NULL || (index = FindGamepadFor(k + 1)) < 0)
        {
            continue;
        }
        extra_pads[k] = SDL_GameControllerOpen(index);
        if (extra_pads[k] != NULL)
        {
            SDL_JoystickEventState(SDL_ENABLE);
            SDL_GameControllerEventState(SDL_ENABLE);
            printf("I_UpdateGamepad: %s is player %d's\n",
                   SDL_GameControllerName(extra_pads[k]), k + 2);
        }
    }
}

// The controller page: which controller is whose.  I_PadSetup is called
// while it is on screen, and opens up to four controllers.
void I_PadSetup(void)
{
    pad_setup_until = SDL_GetTicks() + 500;
}

static SDL_GameController **PadSlot(int player)
{
    return player == 0 ? &gamepad : &extra_pads[player - 1];
}

// The name of a player's controller, or NULL without one.
const char *I_PlayerPadName(int player)
{
    SDL_GameController *const pad = *PadSlot(player);
    const char *name;

    if (pad == NULL)
    {
        return NULL;
    }
    name = SDL_GameControllerName(pad);
    return name != NULL ? name : "Controller";
}

// Whether any button is held on it, to tell like ones apart.
boolean I_PlayerPadPressed(int player)
{
    SDL_GameController *const pad = *PadSlot(player);
    int b;

    for (b = 0; pad != NULL && b < SDL_CONTROLLER_BUTTON_MAX; b++)
    {
        if (SDL_GameControllerGetButton(pad, b))
        {
            return true;
        }
    }
    return false;
}

// Change places with the next (DIR 1) or previous (-1) player whose
// controller is another one, or who has one when this player has none.
void I_SwapPlayerPad(int player, int dir)
{
    const int n = EXTRA_PADS + 1;
    int s;

    for (s = 1; s < n; s++)
    {
        const int other = (player + dir * s + n * n) % n;
        SDL_GameController **const a = PadSlot(player), **const b = PadSlot(other);
        SDL_GameController *const t = *a;

        if (*a == *b)
        {
            continue;       // both without
        }
        if (gamepad != NULL && (player == 0 || other == 0))
        {
            ResetTriggerEffects();
        }
        *a = *b;
        *b = t;
        if (gamepad != NULL)
        {
            gamepad_type = SDL_GameControllerGetType(gamepad);
        }
        pads_chosen = true;
        for (s = 0; s < n; s++)
        {
            pad_choice[s] = PadID(*PadSlot(s));
        }
        return;
    }
}

boolean I_LookInverted(void)
{
    return joystick_look_invert != 0;
}

static void PostGamepadEvent(evtype_t type, int player);

void I_UpdateGamepad(void)
{
    int k;

    PollForExtraPads();
    PollForGamepad();

    if (gamepad != NULL)
    {
        PostGamepadEvent(ev_joystick, 0);
    }
    for (k = 0; k < EXTRA_PADS; k++)
    {
        if (extra_pads[k] != NULL)
        {
            SDL_GameController *const first = gamepad;

            // the same reading, from that player's controller
            gamepad = extra_pads[k];
            PostGamepadEvent(ev_joystick2, k + 1);
            gamepad = first;
        }
    }
}

static void PostGamepadEvent(evtype_t type, int player)
{
    {
        event_t ev;
        int axis_values[SDL_CONTROLLER_AXIS_MAX];

        axis_values[SDL_CONTROLLER_AXIS_LEFTX] =
            SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTX);

        axis_values[SDL_CONTROLLER_AXIS_LEFTY] =
            SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_LEFTY);

        axis_values[SDL_CONTROLLER_AXIS_RIGHTX] =
            SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_RIGHTX);

        axis_values[SDL_CONTROLLER_AXIS_RIGHTY] =
            SDL_GameControllerGetAxis(gamepad, SDL_CONTROLLER_AXIS_RIGHTY);

        ev.type = type;
        ev.data1 = GetButtonsStateGamepad();
        ev.data2 = GetAxisStateGamepad(axis_values, joystick_x_axis,
                                       joystick_x_invert, joystick_x_dead_zone);
        ev.data3 = GetAxisStateGamepad(axis_values, joystick_y_axis,
                                       joystick_y_invert, joystick_y_dead_zone);
        ev.data4 = GetAxisStateGamepad(axis_values, joystick_strafe_axis,
                                       joystick_strafe_invert,
                                       joystick_strafe_dead_zone);
        ev.data5 = GetAxisStateGamepad(axis_values, joystick_look_axis,
                                       joystick_look_invert,
                                       joystick_look_dead_zone);
        ev.data6 = GetDirectionalInputGamepad(axis_values)
                  | (player << 28);     // [Daniel DOOM] whose (ev_joystick2)

        // Daniel DOOM: A and B always confirm / go back in menus,
        // whatever the in-game bindings are.
        if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_A))
        {
            ev.data1 |= JOY_MENU_SELECT_BIT;
        }
        if (SDL_GameControllerGetButton(gamepad, SDL_CONTROLLER_BUTTON_B))
        {
            ev.data1 |= JOY_MENU_BACK_BIT;
        }

        D_PostEvent(&ev);
    }
}

// Daniel DOOM: the turn axis as it stands now, read once a frame so that
// turning on a stick is as smooth as on a mouse.  Returns false when there
// is no stick to read.
boolean I_ReadJoystickTurn(int *value)
{
    if (!usejoystick)
    {
        return false;
    }

    if (use_gamepad)
    {
        int axis_values[SDL_CONTROLLER_AXIS_MAX];
        int i;

        if (gamepad == NULL || joystick_x_axis >= SDL_CONTROLLER_AXIS_MAX)
        {
            return false;
        }
        for (i = 0; i < SDL_CONTROLLER_AXIS_MAX; i++)
        {
            axis_values[i] = SDL_GameControllerGetAxis(gamepad, i);
        }
        *value = GetAxisStateGamepad(axis_values, joystick_x_axis,
                                     joystick_x_invert, joystick_x_dead_zone);
        return true;
    }

    if (joystick == NULL)
    {
        return false;
    }
    *value = GetAxisState(joystick_x_axis, joystick_x_invert,
                          joystick_x_dead_zone);
    return true;
}

void I_ShutdownJoystick(void)
{
    if (joystick != NULL)
    {
        SDL_JoystickClose(joystick);
        joystick = NULL;
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    }
}

static boolean IsValidAxis(int axis)
{
    int num_axes;

    if (axis < 0)
    {
        return true;
    }

    if (IS_BUTTON_AXIS(axis))
    {
        return true;
    }

    if (IS_HAT_AXIS(axis))
    {
        return HAT_AXIS_HAT(axis) < SDL_JoystickNumHats(joystick);
    }

    num_axes = SDL_JoystickNumAxes(joystick);

    return axis < num_axes;
}

static int DeviceIndex(void)
{
    SDL_JoystickGUID guid, dev_guid;
    int i;

    guid = SDL_JoystickGetGUIDFromString(joystick_guid);

    // GUID identifies a class of device rather than a specific device.
    // Check if joystick_index has the expected GUID, as this can act
    // as a tie-breaker in case there are multiple identical devices.
    if (joystick_index >= 0 && joystick_index < SDL_NumJoysticks())
    {
        dev_guid = SDL_JoystickGetDeviceGUID(joystick_index);
        if (!memcmp(&guid, &dev_guid, sizeof(SDL_JoystickGUID)))
        {
            return joystick_index;
        }
    }

    // Check all devices to look for one with the expected GUID.
    for (i = 0; i < SDL_NumJoysticks(); ++i)
    {
        dev_guid = SDL_JoystickGetDeviceGUID(i);
        if (!memcmp(&guid, &dev_guid, sizeof(SDL_JoystickGUID)))
        {
            printf("I_InitJoystick: Joystick moved to index %d.\n", i);
            return i;
        }
    }

    // No joystick found with the expected GUID.
    return -1;
}

void I_InitJoystick(void)
{
    int index;

    if (!usejoystick)
    {
        return;
    }

    // Daniel DOOM: gamepad mode needs no saved device; the first
    // controller found is used.
    if (use_gamepad)
    {
        I_InitGamepad();
        return;
    }

    if (!strcmp(joystick_guid, ""))
    {
        return;
    }

    if (SDL_InitSubSystem(SDL_INIT_JOYSTICK) < 0)
    {
        return;
    }

    index = DeviceIndex();

    if (index < 0)
    {
        printf("I_InitJoystick: Couldn't find joystick with GUID \"%s\": "
               "device not found or not connected?\n",
               joystick_guid);
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
        return;
    }

    // Open the joystick

    joystick = SDL_JoystickOpen(index);

    if (joystick == NULL)
    {
        printf("I_InitJoystick: Failed to open joystick #%i: %s\n", index,
               SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
        return;
    }

    if (!IsValidAxis(joystick_x_axis)
     || !IsValidAxis(joystick_y_axis)
     || !IsValidAxis(joystick_strafe_axis)
     || !IsValidAxis(joystick_look_axis))
    {
        printf("I_InitJoystick: Invalid joystick axis for configured joystick "
               "(run joystick setup again)\n");

        SDL_JoystickClose(joystick);
        joystick = NULL;
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    }

    SDL_JoystickEventState(SDL_ENABLE);

    // Initialized okay!

    printf("I_InitJoystick: %s\n", SDL_JoystickName(joystick));

    I_AtExit(I_ShutdownJoystick, true);
}

static boolean IsAxisButton(int physbutton)
{
    if (IS_BUTTON_AXIS(joystick_x_axis))
    {
        if (physbutton == BUTTON_AXIS_NEG(joystick_x_axis)
         || physbutton == BUTTON_AXIS_POS(joystick_x_axis))
        {
            return true;
        }
    }
    if (IS_BUTTON_AXIS(joystick_y_axis))
    {
        if (physbutton == BUTTON_AXIS_NEG(joystick_y_axis)
         || physbutton == BUTTON_AXIS_POS(joystick_y_axis))
        {
            return true;
        }
    }
    if (IS_BUTTON_AXIS(joystick_strafe_axis))
    {
        if (physbutton == BUTTON_AXIS_NEG(joystick_strafe_axis)
         || physbutton == BUTTON_AXIS_POS(joystick_strafe_axis))
        {
            return true;
        }
    }
    if (IS_BUTTON_AXIS(joystick_look_axis))
    {
        if (physbutton == BUTTON_AXIS_NEG(joystick_look_axis)
         || physbutton == BUTTON_AXIS_POS(joystick_look_axis))
        {
            return true;
        }
    }

    return false;
}

// Get the state of the given virtual button.

static int ReadButtonState(int vbutton)
{
    int physbutton;

    // Map from virtual button to physical (SDL) button.
    if (vbutton < NUM_VIRTUAL_BUTTONS)
    {
        physbutton = joystick_physical_buttons[vbutton];
    }
    else
    {
        physbutton = vbutton;
    }

    // Never read axis buttons as buttons.
    if (IsAxisButton(physbutton))
    {
        return 0;
    }

    return SDL_JoystickGetButton(joystick, physbutton);
}

// Get a bitmask of all currently-pressed buttons

static int GetButtonsState(void)
{
    int i;
    int result = 0;

    for (i = 0; i < MAX_VIRTUAL_BUTTONS; ++i)
    {
        if (ReadButtonState(i))
        {
            result |= 1 << i;
        }
    }

    return result;
}

// Read the state of an axis, inverting if necessary.

static int GetAxisState(int axis, int invert, int dead_zone)
{
    int result;

    // Axis -1 means disabled.

    if (axis < 0)
    {
        return 0;
    }

    // Is this a button axis, or a hat axis?
    // If so, we need to handle it specially.

    result = 0;

    if (IS_BUTTON_AXIS(axis))
    {
        if (SDL_JoystickGetButton(joystick, BUTTON_AXIS_NEG(axis)))
        {
            result -= 32767;
        }
        if (SDL_JoystickGetButton(joystick, BUTTON_AXIS_POS(axis)))
        {
            result += 32767;
        }
    }
    else if (IS_HAT_AXIS(axis))
    {
        int direction = HAT_AXIS_DIRECTION(axis);
        int hatval = SDL_JoystickGetHat(joystick, HAT_AXIS_HAT(axis));

        if (direction == HAT_AXIS_HORIZONTAL)
        {
            if ((hatval & SDL_HAT_LEFT) != 0)
            {
                result -= 32767;
            }
            else if ((hatval & SDL_HAT_RIGHT) != 0)
            {
                result += 32767;
            }
        }
        else if (direction == HAT_AXIS_VERTICAL)
        {
            if ((hatval & SDL_HAT_UP) != 0)
            {
                result -= 32767;
            }
            else if ((hatval & SDL_HAT_DOWN) != 0)
            {
                result += 32767;
            }
        }
    }
    else
    {
        result = SDL_JoystickGetAxis(joystick, axis);

        // Dead zone is expressed as percentage of axis max value
        dead_zone = 32768 * dead_zone / 100;

        if (result < dead_zone && result > -dead_zone)
        {
            result = 0;
        }
    }

    if (invert)
    {
        result = -result;
    }

    result *= FRACUNIT / 32768; // Want FXP number between -1 and 1

    return result;
}

static int GetDirectionalInput(int x, int y)
{
    int retval = JOY_DIR_NONE;

    if (x > 0)
    {
        retval |= JOY_DIR_RIGHT;
    }
    else if (x < 0)
    {
        retval |= JOY_DIR_LEFT;
    }

    if (y > 0)
    {
        retval |= JOY_DIR_DOWN;
    }
    else if (y < 0)
    {
        retval |= JOY_DIR_UP;
    }

    return (retval << DPAD_SHIFT);
}

void I_UpdateJoystick(void)
{
    if (use_gamepad)
    {
        I_UpdateGamepad();
        return;
    }

    if (joystick != NULL)
    {
        event_t ev;

        ev.type = ev_joystick;
        ev.data1 = GetButtonsState();
        ev.data2 = GetAxisState(joystick_x_axis, joystick_x_invert,
                                joystick_x_dead_zone);
        ev.data3 = GetAxisState(joystick_y_axis, joystick_y_invert,
                                joystick_y_dead_zone);
        ev.data4 = GetAxisState(joystick_strafe_axis, joystick_strafe_invert,
                                joystick_strafe_dead_zone);
        ev.data5 = GetAxisState(joystick_look_axis, joystick_look_invert,
                                joystick_look_dead_zone);
        ev.data6 = GetDirectionalInput(ev.data2, ev.data3);
        D_PostEvent(&ev);
    }
}

// Daniel DOOM: modern twin-stick layout, applied once by the controls
// upgrade.  Left stick moves and strafes, right stick turns, RT fires,
// LT runs, A uses, LB/RB change weapon, Start opens the menu and Back
// shows the automap.

void I_SetModernGamepadDefaults(void)
{
    static const struct { int *var; int physical; } buttons[] =
    {
        { &joybfire,        GAMEPAD_BUTTON_TRIGGERRIGHT },
        { &joybspeed,       GAMEPAD_BUTTON_TRIGGERLEFT },
        { &joybuse,         SDL_CONTROLLER_BUTTON_A },
        { &joybprevweapon,  SDL_CONTROLLER_BUTTON_LEFTSHOULDER },
        { &joybnextweapon,  SDL_CONTROLLER_BUTTON_RIGHTSHOULDER },
        { &joybmenu,        SDL_CONTROLLER_BUTTON_START },
        { &joybautomap,     SDL_CONTROLLER_BUTTON_BACK },
        { &joybjump,        SDL_CONTROLLER_BUTTON_X },
        { &joybcrouch,      SDL_CONTROLLER_BUTTON_B },
    };
    int *unbound[] =
    {
        &joybstrafe, &joybstrafeleft, &joybstraferight,
        &joybuseartifact, &joybinvleft, &joybinvright,
        &joybflyup, &joybflydown, &joybflycenter,
    };
    int i;

    usejoystick = 1;
    use_gamepad = 1;
    use_analog = 1;

    joystick_x_axis = SDL_CONTROLLER_AXIS_RIGHTX;
    joystick_x_invert = 0;
    joystick_y_axis = SDL_CONTROLLER_AXIS_LEFTY;
    joystick_y_invert = 0;
    joystick_strafe_axis = SDL_CONTROLLER_AXIS_LEFTX;
    joystick_strafe_invert = 0;
    joystick_look_axis = SDL_CONTROLLER_AXIS_RIGHTY;
    joystick_look_invert = 0;
    joystick_look_dead_zone = 15;
    joystick_x_dead_zone = 15;
    joystick_y_dead_zone = 20;
    joystick_strafe_dead_zone = 20;
    joystick_turn_sensitivity = 10;
    joystick_move_sensitivity = 10;

    for (i = 0; i < NUM_VIRTUAL_BUTTONS; ++i)
    {
        joystick_physical_buttons[i] = i;
    }

    for (i = 0; i < arrlen(unbound); ++i)
    {
        *unbound[i] = -1;
    }

    for (i = 0; i < arrlen(buttons); ++i)
    {
        *buttons[i].var = i;
        joystick_physical_buttons[i] = buttons[i].physical;
    }
}

// [Daniel DOOM] The same twin-stick layout for Heretic and Hexen, with
// their own actions: B uses the selected artifact, the d-pad picks it
// (left/right) and flies (up/down); X jumps in Hexen.
void I_SetRavenGamepadDefaults(boolean hexen)
{
    int i, n = 0;

    I_SetModernGamepadDefaults();

    // Doom's crouch and (in Heretic) jump buttons go to Raven's actions.
    joybcrouch = -1;
    if (!hexen)
    {
        joybjump = -1;
    }
    {
        static const struct { int *var; int physical; } raven[] =
        {
            { &joybuseartifact, SDL_CONTROLLER_BUTTON_B },
            { &joybinvleft,     SDL_CONTROLLER_BUTTON_DPAD_LEFT },
            { &joybinvright,    SDL_CONTROLLER_BUTTON_DPAD_RIGHT },
            { &joybflyup,       SDL_CONTROLLER_BUTTON_DPAD_UP },
            { &joybflydown,     SDL_CONTROLLER_BUTTON_DPAD_DOWN },
            { &joybflycenter,   SDL_CONTROLLER_BUTTON_RIGHTSTICK },
        };
        // virtual buttons after Doom's nine
        n = 9;
        for (i = 0; i < (int) arrlen(raven) && n < NUM_VIRTUAL_BUTTONS; ++i, ++n)
        {
            *raven[i].var = n;
            joystick_physical_buttons[n] = raven[i].physical;
        }
    }
}

// Daniel DOOM: haptic feedback.  Effects that overlap are merged: the
// stronger motor speeds win and the longer effect keeps running.

static const float rumble_scale[] = { 0.0f, 0.35f, 0.7f, 1.0f };
static Uint32 rumble_end, trigger_end;
static float rumble_low, rumble_high, trigger_left, trigger_right;

static float RumbleScale(void)
{
    if (gamepad == NULL || joystick_rumble <= 0)
    {
        return 0.0f;
    }
    return rumble_scale[joystick_rumble > 3 ? 3 : joystick_rumble];
}

static void MergeEffect(float *a, float *b, Uint32 *end,
                        float *cur_a, float *cur_b, int *ms)
{
    const Uint32 now = SDL_GetTicks();

    if (now < *end)
    {
        if (*a < *cur_a)
        {
            *a = *cur_a;
        }
        if (*b < *cur_b)
        {
            *b = *cur_b;
        }
        if ((int) (*end - now) > *ms)
        {
            *ms = *end - now;
        }
    }
    *cur_a = *a;
    *cur_b = *b;
    *end = now + *ms;
}

static Uint16 MotorSpeed(float v, float scale)
{
    v *= scale;
    return v <= 0.0f ? 0 : v >= 1.0f ? 0xffff : (Uint16) (v * 65535.0f);
}

static SDL_GameController *RumblePad(void)
{
    return i_rumble_player > 0 && i_rumble_player <= EXTRA_PADS
           ? extra_pads[i_rumble_player - 1] : gamepad;
}

void I_Rumble(float low, float high, int ms)
{
    const float scale = RumbleScale();

    if (scale <= 0.0f || ms <= 0)
    {
        return;
    }
    MergeEffect(&low, &high, &rumble_end, &rumble_low, &rumble_high, &ms);
    if (i_rumble_player > 0)
    {
        // another player's controller: its own effect, unmerged
        SDL_GameControllerRumble(RumblePad(), MotorSpeed(low, scale),
                                 MotorSpeed(high, scale), ms);
        return;
    }
    SDL_GameControllerRumble(gamepad, MotorSpeed(low, scale),
                             MotorSpeed(high, scale), ms);
}

void I_RumbleTriggers(float left, float right, int ms)
{
#if SDL_VERSION_ATLEAST(2, 0, 14)
    const float scale = RumbleScale();

    if (scale <= 0.0f || ms <= 0)
    {
        return;
    }
    if (i_rumble_player > 0)
    {
        SDL_GameControllerRumbleTriggers(RumblePad(), MotorSpeed(left, scale),
                                         MotorSpeed(right, scale), ms);
        return;
    }
    MergeEffect(&left, &right, &trigger_end, &trigger_left, &trigger_right,
                &ms);
    SDL_GameControllerRumbleTriggers(gamepad, MotorSpeed(left, scale),
                                     MotorSpeed(right, scale), ms);
#endif
}

void I_StopRumble(void)
{
    if (gamepad != NULL)
    {
        SDL_GameControllerRumble(gamepad, 0, 0, 0);
#if SDL_VERSION_ATLEAST(2, 0, 14)
        SDL_GameControllerRumbleTriggers(gamepad, 0, 0, 0);
#endif
    }
    rumble_end = trigger_end = 0;
}

// Daniel DOOM: DualSense adaptive triggers.  SDL has no API of its own
// for them, so the raw output report is sent, laid out as in SDL's
// test/testgamecontroller.c (DS5EffectsState_t).  Effects are 11 bytes:
// the mode, then its parameters.  The first send turns on the pad's
// extended reports (needed over Bluetooth); SDL does that itself.

#define DS5_TRIGGER_BYTES 11

static Uint8 trigger_sent[2][DS5_TRIGGER_BYTES];
static boolean trigger_known;    // trigger_sent is what the pad has
static Uint32 trigger_time;      // when it was last sent
static int trigger_sends, trigger_fails;
static char trigger_error[128];

static boolean IsDualSense(void)
{
#if SDL_VERSION_ATLEAST(2, 0, 16)
    return gamepad != NULL
        && SDL_GameControllerGetType(gamepad) == SDL_CONTROLLER_TYPE_PS5;
#else
    return false;
#endif
}

static void SendTriggerEffects(const Uint8 *right, const Uint8 *left)
{
#if SDL_VERSION_ATLEAST(2, 0, 16)
    Uint8 state[47];

    memset(state, 0, sizeof(state));
    state[0] = 0x04 | 0x08;      // set the right and the left trigger
    memcpy(&state[10], right, DS5_TRIGGER_BYTES);
    memcpy(&state[21], left, DS5_TRIGGER_BYTES);
    trigger_time = SDL_GetTicks();
    if (SDL_GameControllerSendEffect(gamepad, state, sizeof(state)) == 0)
    {
        memcpy(trigger_sent[0], right, DS5_TRIGGER_BYTES);
        memcpy(trigger_sent[1], left, DS5_TRIGGER_BYTES);
        trigger_known = true;
        if (trigger_sends++ == 0)
        {
            printf("I_SetTriggerEffects: first effect sent\n");
        }
    }
    else
    {
        M_StringCopy(trigger_error, SDL_GetError(), sizeof(trigger_error));
        if (trigger_fails++ == 0)
        {
            printf("I_SetTriggerEffects: failed: %s\n", trigger_error);
        }
    }
#endif
}

static const Uint8 trigger_off[DS5_TRIGGER_BYTES] = { 0x05 };

// Turn the effects off and forget what the pad has.
static void ResetTriggerEffects(void)
{
    if (IsDualSense() && trigger_known)
    {
        SendTriggerEffects(trigger_off, trigger_off);
    }
    trigger_known = false;
}

boolean I_HasAdaptiveTriggers(void)
{
    return IsDualSense();
}

void I_SetTriggerEffects(const unsigned char *right, const unsigned char *left)
{
    if (!IsDualSense())
    {
        trigger_known = false;   // a new pad starts from nothing
        return;
    }
    if (!joystick_triggers || right == NULL)
    {
        right = trigger_off;
    }
    if (!joystick_triggers || left == NULL)
    {
        left = trigger_off;
    }
    // Unchanged: sent again now and then, in case a report was lost (as
    // it can be while the pad switches to its extended reports), and at
    // most twice a second after a failure.
    if (SDL_GetTicks() - trigger_time < (trigger_known ? 2000 : 500)
     && (!trigger_known
      || (!memcmp(trigger_sent[0], right, DS5_TRIGGER_BYTES)
       && !memcmp(trigger_sent[1], left, DS5_TRIGGER_BYTES))))
    {
        return;
    }
    SendTriggerEffects(right, left);
}

// Daniel DOOM: what SDL makes of the gamepad, for the console's PAD.

static const char *TypeName(int type)
{
    static const char *const names[] =
    {
        "unknown", "Xbox 360", "Xbox One", "PS3", "PS4", "Switch Pro",
        "virtual", "PS5 (DualSense)", "Amazon Luna", "Google Stadia",
        "NVIDIA Shield", "Joy-Con (L)", "Joy-Con (R)", "Joy-Con pair",
    };

    return type >= 0 && type < (int) arrlen(names) ? names[type] : "other";
}

static void DescribeBindings(void (*print)(const char *fmt, ...));

void I_DescribeGamepad(void (*print)(const char *fmt, ...))
{
    if (gamepad == NULL)
    {
        print("No gamepad open%s.", use_gamepad ? "" : " (gamepad use is off)");
        return;
    }
    print("Pad: %s", SDL_GameControllerName(gamepad));
    DescribeBindings(print);
#if SDL_VERSION_ATLEAST(2, 0, 18)
    print("Type: %s; rumble %s; trigger rumble %s",
          TypeName(SDL_GameControllerGetType(gamepad)),
          SDL_GameControllerHasRumble(gamepad) ? "yes" : "no",
          SDL_GameControllerHasRumbleTriggers(gamepad) ? "yes" : "no");
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
    {
        const char *path = SDL_GameControllerPath(gamepad);
        print("Path: %s", path != NULL ? path : "(none)");
    }
#endif
    if (!IsDualSense())
    {
        print("Adaptive triggers: SDL does not see a DualSense here.");
        print("(Steam Input, DS4Windows or DSX can hide it.)");
    }
    else
    {
        print("Adaptive triggers: %s; %d sent, %d failed%s%s",
              joystick_triggers ? "on" : "off", trigger_sends, trigger_fails,
              trigger_fails ? ": " : "", trigger_fails ? trigger_error : "");
    }
}

// Daniel DOOM: right stick up and down looks (with mouse look on).

// Daniel DOOM: give an action a physical button in a config that already
// has its own layout, only if the action has none and nothing else uses
// that button.

static void AddGamepadButton(int *var, int physical)
{
    int *actions[] =
    {
        &joybfire, &joybuse, &joybstrafe, &joybspeed, &joybstrafeleft,
        &joybstraferight, &joybprevweapon, &joybnextweapon, &joybjump,
        &joybcrouch, &joybmenu, &joybautomap, &joybuseartifact,
        &joybinvleft, &joybinvright, &joybflyup, &joybflydown,
        &joybflycenter,
    };
    boolean used[NUM_VIRTUAL_BUTTONS] = {0};
    int i, free_slot = -1;

    if (*var >= 0)
    {
        return;
    }
    for (i = 0; i < arrlen(actions); ++i)
    {
        if (*actions[i] >= 0 && *actions[i] < NUM_VIRTUAL_BUTTONS)
        {
            used[*actions[i]] = true;
        }
    }
    for (i = 0; i < NUM_VIRTUAL_BUTTONS; ++i)
    {
        if (used[i] && joystick_physical_buttons[i] == physical)
        {
            return;     // the button already does something else
        }
        if (!used[i] && free_slot < 0)
        {
            free_slot = i;
        }
    }
    if (free_slot >= 0)
    {
        *var = free_slot;
        joystick_physical_buttons[free_slot] = physical;
    }
}

void I_AddGamepadJumpCrouch(void)
{
    AddGamepadButton(&joybjump, SDL_CONTROLLER_BUTTON_X);
    AddGamepadButton(&joybcrouch, SDL_CONTROLLER_BUTTON_B);
}

// Daniel DOOM: put an action on a physical button whatever the config
// says: whichever other action had that button loses it.

static int *const pad_actions[] =
{
    &joybfire, &joybuse, &joybstrafe, &joybspeed, &joybstrafeleft,
    &joybstraferight, &joybprevweapon, &joybnextweapon, &joybjump,
    &joybcrouch, &joybmenu, &joybautomap, &joybuseartifact,
    &joybinvleft, &joybinvright, &joybflyup, &joybflydown,
    &joybflycenter,
};

static void ForceGamepadButton(int *var, int physical)
{
    boolean used[NUM_VIRTUAL_BUTTONS] = {0};
    int i, slot = -1;

    for (i = 0; i < arrlen(pad_actions); ++i)
    {
        int *a = pad_actions[i];

        if (a == var || *a < 0 || *a >= NUM_VIRTUAL_BUTTONS)
        {
            continue;
        }
        if (joystick_physical_buttons[*a] == physical)
        {
            *a = -1;            // that action gives the button up
        }
        else
        {
            used[*a] = true;
        }
    }
    if (*var >= 0 && *var < NUM_VIRTUAL_BUTTONS && !used[*var])
    {
        slot = *var;
    }
    for (i = 0; slot < 0 && i < NUM_VIRTUAL_BUTTONS; ++i)
    {
        if (!used[i])
        {
            slot = i;
        }
    }
    if (slot >= 0)
    {
        *var = slot;
        joystick_physical_buttons[slot] = physical;
    }
}

void I_ForceGamepadJumpCrouch(void)
{
    ForceGamepadButton(&joybjump, SDL_CONTROLLER_BUTTON_X);
    ForceGamepadButton(&joybcrouch, SDL_CONTROLLER_BUTTON_B);
}

static const char *PhysicalName(int physical)
{
    static const char *const names[] =
    {
        "A", "B", "X", "Y", "Back", "Guide", "Start", "Left stick",
        "Right stick", "LB", "RB", "D-pad up", "D-pad down",
        "D-pad left", "D-pad right", "Misc", "Paddle 1", "Paddle 2",
        "Paddle 3", "Paddle 4", "Touchpad",
    };

    if (physical == GAMEPAD_BUTTON_TRIGGERLEFT)
    {
        return "LT";
    }
    if (physical == GAMEPAD_BUTTON_TRIGGERRIGHT)
    {
        return "RT";
    }
    if (physical >= 0 && physical < arrlen(names))
    {
        return names[physical];
    }
    return "?";
}

static void DescribeBindings(void (*print)(const char *fmt, ...))
{
    static const struct { int *var; const char *name; } binds[] =
    {
        { &joybfire, "fire" }, { &joybuse, "use" }, { &joybspeed, "run" },
        { &joybjump, "jump" }, { &joybcrouch, "crouch" },
        { &joybprevweapon, "prev weapon" }, { &joybnextweapon, "next weapon" },
        { &joybmenu, "menu" }, { &joybautomap, "map" },
        { &joybstrafe, "strafe" },
    };
    char line[160] = "";
    int i;

    for (i = 0; i < arrlen(binds); ++i)
    {
        int v = *binds[i].var;
        char part[40];

        if (v < 0 || v >= NUM_VIRTUAL_BUTTONS)
        {
            M_snprintf(part, sizeof(part), "%s: -", binds[i].name);
        }
        else
        {
            M_snprintf(part, sizeof(part), "%s: %s", binds[i].name,
                       PhysicalName(joystick_physical_buttons[v]));
        }
        if (strlen(line) + strlen(part) + 3 > 44)
        {
            print("%s", line);
            line[0] = '\0';
        }
        if (line[0])
        {
            M_StringConcat(line, ", ", sizeof(line));
        }
        M_StringConcat(line, part, sizeof(line));
    }
    if (line[0])
    {
        print("%s", line);
    }
}

void I_SetGamepadLookDefaults(void)
{
    if (joystick_look_axis < 0)
    {
        joystick_look_axis = SDL_CONTROLLER_AXIS_RIGHTY;
        joystick_look_invert = 0;
        joystick_look_dead_zone = 15;
    }
}

void I_BindJoystickVariables(void)
{
    int i;

    M_BindIntVariable("use_joystick",          &usejoystick);
    M_BindIntVariable("use_gamepad",           &use_gamepad);
    M_BindIntVariable("gamepad_type",          &gamepad_type);
    M_BindStringVariable("joystick_guid",      &joystick_guid);
    M_BindIntVariable("joystick_index",        &joystick_index);
    M_BindIntVariable("joystick_x_axis",       &joystick_x_axis);
    M_BindIntVariable("joystick_y_axis",       &joystick_y_axis);
    M_BindIntVariable("joystick_strafe_axis",  &joystick_strafe_axis);
    M_BindIntVariable("joystick_x_invert",     &joystick_x_invert);
    M_BindIntVariable("joystick_y_invert",     &joystick_y_invert);
    M_BindIntVariable("joystick_strafe_invert",&joystick_strafe_invert);
    M_BindIntVariable("joystick_look_axis",    &joystick_look_axis);
    M_BindIntVariable("joystick_look_invert",  &joystick_look_invert);
    M_BindIntVariable("joystick_x_dead_zone", &joystick_x_dead_zone);
    M_BindIntVariable("joystick_y_dead_zone", &joystick_y_dead_zone);
    M_BindIntVariable("joystick_strafe_dead_zone", &joystick_strafe_dead_zone);
    M_BindIntVariable("joystick_look_dead_zone", &joystick_look_dead_zone);
    M_BindIntVariable("use_analog", &use_analog);
    M_BindIntVariable("joystick_turn_sensitivity", &joystick_turn_sensitivity);
    M_BindIntVariable("joystick_move_sensitivity", &joystick_move_sensitivity);
    M_BindIntVariable("joystick_look_sensitivity", &joystick_look_sensitivity);
    M_BindIntVariable("joystick_rumble",       &joystick_rumble);
    M_BindIntVariable("joystick_triggers",     &joystick_triggers);

    for (i = 0; i < NUM_VIRTUAL_BUTTONS; ++i)
    {
        char name[32];
        M_snprintf(name, sizeof(name), "joystick_physical_button%i", i);
        M_BindIntVariable(name, &joystick_physical_buttons[i]);
    }
}

