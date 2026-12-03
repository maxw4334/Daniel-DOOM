// Daniel DOOM: modern controls for the 0.5 alpha (rebindable keys, mouse
// look, game controllers).
#ifndef __I_MODERN_H__
#define __I_MODERN_H__

// What a 1993 command can't say: turning and strafing in the same tic, and
// turning faster than its +-127.  Only live play fills it in; demos (played
// back or recorded) go through the original command alone.
typedef struct
{
	int turn;       // as framecmd_t xmove without BT_USE, unclamped
	int side;       // as framecmd_t xmove with BT_USE
} extcmd_t;

typedef enum
{
	act_forward, act_back, act_strafeleft, act_straferight,
	act_turnleft, act_turnright, act_fire, act_use, act_run,
	act_automap, act_nextweapon, act_prevweapon,
	NUMACTIONS
} action_t;

#define NUMBINDS 2

extern int moderncontrols;
extern int bindings[NUMACTIONS][NUMBINDS];  // DOS scan codes, 0 = none
extern const char* actionnames[NUMACTIONS];
extern extcmd_t* p_ext;
extern int gamepad_present;
extern char gamepad_name[64];
extern int gamepad_rumble;
extern int gamepad_invert;
extern int gamepad_sensitivity;     // 0..9
extern int mouseSensitivity;        // 0..9 (m_menu.c)

void IO_ModernInit(void);
void IO_ModernSaveConfig(void);
void IO_ModernEvent(void* sdlevent);
// Fills in the console player's command; returns 1 if it did.
int IO_ModernPlayerInput(void* cmd, int frame, int mousedx);
extcmd_t* IO_ExtCmd(int frame);
const char* IO_KeyName(int scancode);
void IO_DefaultBindings(void);
void IO_CycleGamma(void);
int IO_ActionDown(action_t a);

#endif
