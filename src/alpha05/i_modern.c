//-----------------------------------------------------------------------------
//
// Daniel DOOM: modern controls for the 0.5 alpha.
//
// Rebindable keys (WASD by default) with mouse turning, and game controllers
// through SDL's GameController API (Xbox/XInput layout first, DualSense
// too).  Everything ends up in the alpha's own per-tic command; what the
// command can't carry (turning and strafing in one tic) rides alongside in
// an extcmd_t that P_PlayerGameThink applies the way the original applies
// a turn and a strafe.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "p_local.h"
#include "i_modern.h"
#include <SDL.h>
#include <math.h>

int moderncontrols = 1;
int bindings[NUMACTIONS][NUMBINDS];
extcmd_t* p_ext;
int gamepad_present;
char gamepad_name[64];
int gamepad_rumble = 1;
int gamepad_invert = 0;
int gamepad_sensitivity = 5;
int gammalevel;
extern float modern_gamma;
static const float gammas[] = { 1.0f, 1.12f, 1.25f, 1.4f, 1.6f, 1.8f, 2.0f };
#define NUMGAMMAS (int)(sizeof(gammas) / sizeof(*gammas))

// F11, as in release Doom: brighter, then back to the original.
void IO_CycleGamma(void)
{
	gammalevel = (gammalevel + 1) % NUMGAMMAS;
	modern_gamma = gammas[gammalevel];
	IO_ModernSaveConfig();
}

extern int autorun;
extern int menuDisplayed;
extern int p_inplay;
extern int m_bindwaiting;

const char* actionnames[NUMACTIONS] =
{
	"MOVE FORWARD", "MOVE BACK", "STRAFE LEFT", "STRAFE RIGHT",
	"TURN LEFT", "TURN RIGHT", "FIRE", "USE / OPEN", "RUN (HOLD)",
	"AUTOMAP", "NEXT WEAPON", "PREVIOUS WEAPON"
};
static const char* actionkeys[NUMACTIONS] =
{
	"forward", "back", "strafeleft", "straferight", "turnleft", "turnright",
	"fire", "use", "run", "automap", "nextweapon", "prevweapon"
};

// Mouse buttons and the wheel share the scan code space, above the keyboard.
#define KEY_TAB_M       0x0F
#define KEY_SPACEBAR_M  0x39
#define MOUSE_LEFT      0xF0
#define MOUSE_RIGHT     0xF1
#define MOUSE_MIDDLE    0xF2
#define MOUSE_WHEELUP   0xF3
#define MOUSE_WHEELDOWN 0xF4
#define MOUSE_X1        0xF5
#define MOUSE_X2        0xF6

static extcmd_t extcmds[NUMPLAYERFRAMES];
static int mouseacc;
static int wheelup, wheeldown;
static SDL_GameController* pad;
static SDL_JoystickID padid = -1;

void IO_DefaultBindings(void)
{
	static const int def[NUMACTIONS][NUMBINDS] =
	{
		{ KEY_W, KEY_UPARROW }, { KEY_S, KEY_DOWNARROW },
		{ KEY_A, 0 }, { KEY_D, 0 },
		{ KEY_LEFTARROW, 0 }, { KEY_RIGHTARROW, 0 },
		{ MOUSE_LEFT, KEY_LCTRL }, { KEY_E, KEY_SPACEBAR_M },
		{ KEY_LSHIFT, 0 }, { KEY_TAB_M, 0 },
		{ MOUSE_WHEELDOWN, 0 }, { MOUSE_WHEELUP, 0 }
	};
	memcpy(bindings, def, sizeof(bindings));
}

const char* IO_KeyName(int sc)
{
	static const char* names[0x59] =
	{
		NULL, "ESC", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "BACKSPACE", "TAB",
		"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "ENTER", "CTRL", "A", "S",
		"D", "F", "G", "H", "J", "K", "L", ";", "'", "`", "SHIFT", "\\", "Z", "X", "C", "V",
		"B", "N", "M", ",", ".", "/", "SHIFT", "PAD *", "ALT", "SPACE", "CAPS LOCK", "F1", "F2", "F3", "F4", "F5",
		"F6", "F7", "F8", "F9", "F10", "NUM LOCK", "SCROLL LOCK", "HOME", "UP", "PAGE UP", "PAD -", "LEFT", "PAD 5", "RIGHT", "PAD +", "END",
		"DOWN", "PAGE DOWN", "INSERT", "DELETE", NULL, NULL, NULL, "F11", "F12"
	};
	static char buf[16];

	switch (sc)
	{
	case 0: return "---";
	case MOUSE_LEFT: return "MOUSE 1";
	case MOUSE_RIGHT: return "MOUSE 2";
	case MOUSE_MIDDLE: return "MOUSE 3";
	case MOUSE_WHEELUP: return "WHEEL UP";
	case MOUSE_WHEELDOWN: return "WHEEL DN";
	case MOUSE_X1: return "MOUSE 4";
	case MOUSE_X2: return "MOUSE 5";
	case 0xB5: return "PAD /";
	}
	if (sc > 0 && sc < 0x59 && names[sc])
		return names[sc];
	snprintf(buf, sizeof(buf), "KEY %02X", sc);
	return buf;
}

int IO_ActionDown(action_t a)
{
	int i, sc;

	for (i = 0; i < NUMBINDS; i++)
	{
		sc = bindings[a][i];
		if (sc == MOUSE_WHEELUP && wheelup)
			return 1;
		if (sc == MOUSE_WHEELDOWN && wheeldown)
			return 1;
		if (sc > 0 && sc < 256 && keydown[sc])
			return 1;
	}
	return 0;
}

//
// The config file, next to the program
//

static char* ConfigPath(void)
{
	static char path[1024];
	char* base = SDL_GetBasePath();

	snprintf(path, sizeof(path), "%sdaniel-doom-alpha05.cfg", base ? base : "");
	SDL_free(base);
	return path;
}

void IO_ModernSaveConfig(void)
{
	FILE* f = fopen(ConfigPath(), "w");
	int a;

	if (f == NULL)
		return;
	fprintf(f, "# Daniel DOOM, Doom 0.5 alpha: controls (key numbers are DOS scan codes)\n");
	fprintf(f, "controls %s\n", moderncontrols ? "modern" : "classic");
	for (a = 0; a < NUMACTIONS; a++)
		fprintf(f, "bind %s %d %d\n", actionkeys[a], bindings[a][0], bindings[a][1]);
	fprintf(f, "mouse_sensitivity %d\n", mouseSensitivity);
	fprintf(f, "gamepad_sensitivity %d\n", gamepad_sensitivity);
	fprintf(f, "gamepad_rumble %d\n", gamepad_rumble);
	fprintf(f, "gamepad_invert %d\n", gamepad_invert);
	fprintf(f, "autorun %d\n", autorun);
	fprintf(f, "gamma %d\n", gammalevel);
	fclose(f);
}

static void LoadConfig(void)
{
	FILE* f = fopen(ConfigPath(), "r");
	char line[256], word[64], arg[64];
	int a, b1, b2, v;

	if (f == NULL)
		return;
	while (fgets(line, sizeof(line), f))
	{
		if (sscanf(line, "bind %63s %d %d", word, &b1, &b2) == 3)
		{
			for (a = 0; a < NUMACTIONS; a++)
				if (!strcmp(word, actionkeys[a]))
				{
					bindings[a][0] = b1 & 0xFF;
					bindings[a][1] = b2 & 0xFF;
				}
		}
		else if (sscanf(line, "controls %63s", arg) == 1)
			moderncontrols = strcmp(arg, "classic") != 0;
		else if (sscanf(line, "mouse_sensitivity %d", &v) == 1)
			mouseSensitivity = v < 0 ? 0 : v > 9 ? 9 : v;
		else if (sscanf(line, "gamepad_sensitivity %d", &v) == 1)
			gamepad_sensitivity = v < 0 ? 0 : v > 9 ? 9 : v;
		else if (sscanf(line, "gamepad_rumble %d", &v) == 1)
			gamepad_rumble = v != 0;
		else if (sscanf(line, "gamepad_invert %d", &v) == 1)
			gamepad_invert = v != 0;
		else if (sscanf(line, "autorun %d", &v) == 1)
			autorun = v != 0;
		else if (sscanf(line, "gamma %d", &v) == 1 && v >= 0 && v < NUMGAMMAS)
			modern_gamma = gammas[gammalevel = v];
	}
	fclose(f);
}

//
// Controllers
//

static void OpenPad(int index)
{
	const char* name;

	if (pad || !SDL_IsGameController(index))
		return;
	pad = SDL_GameControllerOpen(index);
	if (!pad)
		return;
	padid = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
	name = SDL_GameControllerName(pad);
	snprintf(gamepad_name, sizeof(gamepad_name), "%s", name ? name : "Controller");
	gamepad_present = 1;
	printf("Controller: %s\n", gamepad_name);
}

static void ClosePad(void)
{
	if (pad)
		SDL_GameControllerClose(pad);
	pad = NULL;
	padid = -1;
	gamepad_present = 0;
}

// -fakepad (testing): a virtual SDL controller that walks forward, turns,
// fires and presses buttons on its own, to run the controller code without
// a real one.
static SDL_Joystick* fakejoy;
static int fakestep;

static void FakePadAttach(void)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
	SDL_VirtualJoystickDesc d;
	int idx;

	SDL_zero(d);
	d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
	d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
	d.naxes = SDL_CONTROLLER_AXIS_MAX;
	d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
	d.name = "Daniel DOOM test pad";
	idx = SDL_JoystickAttachVirtualEx(&d);
	if (idx >= 0)
		fakejoy = SDL_JoystickOpen(idx);
	printf("fakepad: %s\n", fakejoy ? "attached" : SDL_GetError());
#endif
}

static void FakePadStep(void)
{
	int t, b;

	if (!fakejoy)
		return;
	t = fakestep++;
	if (t % 70 == 0)
		printf("fakepad t=%d ly=%d rt=%d pad=%p inplay=%d ignore=%d menu=%d\n", t,
			pad ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) : -1,
			pad ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) : -1,
			(void*)pad, p_inplay, ignorekeyboard, menuDisplayed);
	SDL_JoystickSetVirtualAxis(fakejoy, SDL_CONTROLLER_AXIS_LEFTY, (t / 70) & 1 ? -32768 : -20000);
	SDL_JoystickSetVirtualAxis(fakejoy, SDL_CONTROLLER_AXIS_LEFTX, (t / 50) & 1 ? 20000 : -20000);
	SDL_JoystickSetVirtualAxis(fakejoy, SDL_CONTROLLER_AXIS_RIGHTX, (t / 90) & 1 ? 32767 : -15000);
	SDL_JoystickSetVirtualAxis(fakejoy, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, (t / 20) & 1 ? 32767 : 0);
	SDL_JoystickSetVirtualAxis(fakejoy, SDL_CONTROLLER_AXIS_TRIGGERLEFT, (t / 33) & 1 ? 32767 : 0);
	for (b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++)
	{
		// Start and Back now and then, everything else often
		int period = b == SDL_CONTROLLER_BUTTON_START ? 1000000 : b == SDL_CONTROLLER_BUTTON_BACK ? 150 : 17 + b * 3;
		SDL_JoystickSetVirtualButton(fakejoy, b, (t % period) < 3);
	}
}

void IO_ModernInit(void)
{
	int i;

	IO_DefaultBindings();
	LoadConfig();
	if (D_CheckParm("classiccontrols"))
		moderncontrols = 0;
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
	if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0)
	{
		if (D_CheckParm("fakepad"))
			FakePadAttach();
		for (i = 0; i < SDL_NumJoysticks() && !pad; i++)
			OpenPad(i);
	}
}

static void Rumble(int low, int high, int ms)
{
	if (pad && gamepad_rumble)
		SDL_GameControllerRumble(pad, (Uint16)low, (Uint16)high, ms);
}

// A key press as if it came from the keyboard (menus read these).
static void InjectKey(int code, int down)
{
	keydown[code] = down;
	if (down)
	{
		lastscan = code;
		lastpress = code;
	}
}

static int MenuMode(void)
{
	return menuDisplayed || !p_inplay;
}

void IO_ModernEvent(void* e)
{
	SDL_Event* ev = e;
	int down;

	switch (ev->type)
	{
	case SDL_CONTROLLERDEVICEADDED:
		OpenPad(ev->cdevice.which);
		break;
	case SDL_CONTROLLERDEVICEREMOVED:
		if (ev->cdevice.which == padid)
			ClosePad();
		break;
	case SDL_CONTROLLERBUTTONDOWN:
	case SDL_CONTROLLERBUTTONUP:
		if (ev->cbutton.which != padid)
			break;
		down = ev->type == SDL_CONTROLLERBUTTONDOWN;
		switch (ev->cbutton.button)
		{
		case SDL_CONTROLLER_BUTTON_START:
			InjectKey(KEY_ESCAPE, down);
			break;
		case SDL_CONTROLLER_BUTTON_A:
			if (MenuMode())
				InjectKey(KEY_ENTER, down);
			break;
		case SDL_CONTROLLER_BUTTON_B:
			if (MenuMode())
				InjectKey(KEY_ESCAPE, down);
			break;
		case SDL_CONTROLLER_BUTTON_DPAD_UP:
			if (MenuMode())
				InjectKey(KEY_UPARROW, down);
			break;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
			if (MenuMode())
				InjectKey(KEY_DOWNARROW, down);
			break;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
			if (MenuMode())
				InjectKey(KEY_LEFTARROW, down);
			break;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
			if (MenuMode())
				InjectKey(KEY_RIGHTARROW, down);
			break;
		}
		break;
	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEBUTTONUP:
	{
		int code = 0;
		switch (ev->button.button)
		{
		case SDL_BUTTON_LEFT: code = MOUSE_LEFT; break;
		case SDL_BUTTON_RIGHT: code = MOUSE_RIGHT; break;
		case SDL_BUTTON_MIDDLE: code = MOUSE_MIDDLE; break;
		case SDL_BUTTON_X1: code = MOUSE_X1; break;
		case SDL_BUTTON_X2: code = MOUSE_X2; break;
		}
		if (code)
		{
			keydown[code] = ev->type == SDL_MOUSEBUTTONDOWN;
			if (keydown[code])
			{
				lastscan = code;
				if (m_bindwaiting)
					lastpress = code;   // the rebind screen takes it as a key
			}
		}
		break;
	}
	case SDL_MOUSEWHEEL:
		if (ev->wheel.y > 0)
		{
			wheelup = 1;
			lastscan = MOUSE_WHEELUP;
		}
		else if (ev->wheel.y < 0)
		{
			wheeldown = 1;
			lastscan = MOUSE_WHEELDOWN;
		}
		if (m_bindwaiting && ev->wheel.y)
			lastpress = lastscan;
		break;
	case SDL_MOUSEMOTION:
		mouseacc += ev->motion.xrel;
		break;
	}
}

// The left stick in menus: arrow presses, repeating.
static void PadMenuStick(void)
{
	static int held, next;
	int y, dir;

	if (!pad || !MenuMode())
	{
		held = 0;
		return;
	}
	y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
	dir = y < -20000 ? KEY_UPARROW : y > 20000 ? KEY_DOWNARROW : 0;
	if (!dir)
	{
		if (held)
			keydown[held] = 0;
		held = 0;
		return;
	}
	if (dir != held || SDL_GetTicks() >= (Uint32)next)
	{
		InjectKey(dir, 1);
		next = SDL_GetTicks() + (dir != held ? 400 : 120);
		held = dir;
	}
}

static double Axis(SDL_GameControllerAxis a)
{
	return pad ? SDL_GameControllerGetAxis(pad, a) / 32767.0 : 0.0;
}

static int NextWeapon(int dir)
{
	player_t* p = &playerobjs[sd->consoleplayer];
	int w = p->pendingweapon != wp_nochange ? p->pendingweapon : p->readyweapon;
	int i;

	for (i = 0; i < wp_bfg + 1; i++)
	{
		w = (w + dir + wp_bfg + 1) % (wp_bfg + 1);
		if (p->weaponowned[w])
			return w;
	}
	return wp_nochange;
}

static void RumbleFeedback(void)
{
	static int oldhealth = -1, oldammo = -1;
	player_t* p = &playerobjs[sd->consoleplayer];
	int ammo = 0, i;

	if (!p->r)
		return;
	for (i = 0; i < NUMAMMO; i++)
		ammo += p->ammo[i];
	if (oldhealth >= 0 && p->health < oldhealth)
	{
		int s = (oldhealth - p->health) * 0x1800;
		Rumble(s > 0xFFFF ? 0xFFFF : s, 0x4000, 180);
	}
	else if (oldammo >= 0 && ammo < oldammo)
	{
		int strong = p->readyweapon == wp_shotgun || p->readyweapon == wp_missile || p->readyweapon == wp_bfg;
		Rumble(strong ? 0x9000 : 0x3000, strong ? 0xC000 : 0x6000, strong ? 120 : 60);
	}
	oldhealth = p->health;
	oldammo = ammo;
}

extcmd_t* IO_ExtCmd(int frame)
{
	return &extcmds[frame & PLAYERFRAMEMASK];
}

int IO_ModernPlayerInput(void* cmdp, int frame, int unused)
{
	framecmd_t* cmd = cmdp;
	extcmd_t* ext = IO_ExtCmd(frame);
	static int nextwasdown, prevwasdown, padnext, padprev, padback;
	int speed, forward = 0, side = 0, turn = 0, i;
	weapontype_t newweapon = wp_nochange;
	double lx, ly, rx, mag, sens;
	int running;

	if (!moderncontrols)
		return 0;

	FakePadStep();
	PadMenuStick();
	RumbleFeedback();

	ext->turn = ext->side = 0;
	cmd->buttons = wp_nochange << BT_WEAPONSHIFT;
	cmd->xmove = cmd->ymove = 0;

	// View (Back) toggles the automap, so it has to work while the automap
	// is up, and the automap ignores everything else.
	if (pad)
	{
		int back = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK);
		if (back && !padback && !MenuMode())
			lastpress = automapup || !bindings[act_automap][0] ? KEY_TAB_M : bindings[act_automap][0];
		padback = back;
	}

	if (ignorekeyboard)
	{
		mouseacc = 0;
		wheelup = wheeldown = 0;
		return 1;
	}

	running = IO_ActionDown(act_run) ? !autorun : autorun;
	speed = running ? 80 : 40;

	if (IO_ActionDown(act_forward))
		forward += speed;
	if (IO_ActionDown(act_back))
		forward -= speed;
	if (IO_ActionDown(act_straferight))
		side += speed;
	if (IO_ActionDown(act_strafeleft))
		side -= speed;
	if (IO_ActionDown(act_turnright))
		turn += speed;
	if (IO_ActionDown(act_turnleft))
		turn -= speed;

	// Mouse: the original's 256/300 per count, 0.25x..2.5x by sensitivity
	{
		static int rem;
		int total = mouseacc * 256 * (mouseSensitivity + 1) + rem;
		turn += total / (300 * 4);
		rem = total % (300 * 4);
		mouseacc = 0;
	}

	cmd->buttons = 0;
	if (IO_ActionDown(act_fire))
		cmd->buttons |= BT_ATTACK;
	if (IO_ActionDown(act_use))
		cmd->buttons |= BT_USE;

	// Controller: sticks with a round dead zone, triggers and shoulders
	if (pad)
	{
		lx = Axis(SDL_CONTROLLER_AXIS_LEFTX);
		ly = Axis(SDL_CONTROLLER_AXIS_LEFTY);
		mag = sqrt(lx * lx + ly * ly);
		if (mag > 0.18)
		{
			double k = (mag > 1.0 ? 1.0 : (mag - 0.18) / 0.82) / mag;
			forward += (int)(-ly * k * 80);
			side += (int)(lx * k * 80);
		}
		rx = Axis(SDL_CONTROLLER_AXIS_RIGHTX);
		if (fabs(rx) > 0.15)
		{
			double t = (fabs(rx) - 0.15) / 0.85;
			sens = 0.4 + gamepad_sensitivity * 0.2;
			t = t * t * 100 * sens;     // full right stick: about 300 degrees a second at 5
			turn += (int)(rx < 0 ? -t : t) * (gamepad_invert ? -1 : 1);
		}
		if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 12000)
			cmd->buttons |= BT_ATTACK;
		if (!MenuMode() && (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A)
			|| SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X)
			|| SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 12000))
			cmd->buttons |= BT_USE;
		if (!MenuMode())
		{
			int n = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)
				|| SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_Y)
				|| SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
			int p = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)
				|| SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
			if (n && !padnext)
				newweapon = NextWeapon(1);
			if (p && !padprev)
				newweapon = NextWeapon(-1);
			padnext = n;
			padprev = p;
		}
	}

	// Weapons: the number keys, as the original, then next/previous
	for (i = 0; i < 8; i++)
		if (keydown[KEY_1 + i])
			newweapon = i;
	if (IO_ActionDown(act_nextweapon) && !nextwasdown)
		newweapon = NextWeapon(1);
	if (IO_ActionDown(act_prevweapon) && !prevwasdown)
		newweapon = NextWeapon(-1);
	nextwasdown = IO_ActionDown(act_nextweapon);
	prevwasdown = IO_ActionDown(act_prevweapon);
	wheelup = wheeldown = 0;
	cmd->buttons |= newweapon << BT_WEAPONSHIFT;

	if (forward > 127)
		forward = 127;
	if (forward < -128)
		forward = -128;
	if (side > 127)
		side = 127;
	if (side < -128)
		side = -128;

	// The command alone (what a demo would keep): forward, and the turn.
	cmd->ymove = forward;
	cmd->xmove = turn > 127 ? 127 : turn < -128 ? -128 : turn;
	ext->turn = turn;
	ext->side = side;
	return 1;
}
