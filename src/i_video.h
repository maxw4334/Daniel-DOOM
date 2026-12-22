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
//	System specific interface stuff.
//


#ifndef __I_VIDEO__
#define __I_VIDEO__

#include "doomtype.h"
#include "i_truecolor.h"
#include "m_fixed.h" // [crispy] fixed_t
#include "crispy.h"

// Screen width and height.

#define ORIGWIDTH  320 // [crispy]
#define ORIGHEIGHT 200 // [crispy]

// [Daniel DOOM] Doom renders any number of lines (crispy->resolution),
// up to MAXHEIGHT; Heretic, Hexen and Strife still use the crispy->hires
// shift (0 = 320x200 ... MAXHIRES = 2560x1600).
// [Daniel DOOM] FPS counter: frame times (ms) and refresh rate (Hz)
extern float i_frame_ms, i_frame_ms_max, i_frame_cpu_ms;
extern int i_refresh_hz;

#define MAXHIRES  3
#define MAXHEIGHT 2160
#define MAXWIDTH  (ORIGWIDTH * MAXHEIGHT / ORIGHEIGHT * 2) // [crispy] room for 21:9

// Scale a 320x200 coordinate to the render buffer, and back: HIRES and
// LORES for y, HIRESX and LORESX for x. They differ only with square
// pixels, when 200 lines span the height that 240 square ones would.
#define HIRES(v) ((v) * SCREENHEIGHT / ORIGHEIGHT)
#define LORES(v) ((v) * ORIGHEIGHT / SCREENHEIGHT)
#define HIRESX(v) ((v) * NONWIDEWIDTH / ORIGWIDTH)
#define LORESX(v) ((v) * ORIGWIDTH / NONWIDEWIDTH)

// [Daniel DOOM] Square pixels: the buffer is shown as it is, not 20%
// taller, so a 3840x2160 screen gets 2160 rendered lines.
extern int SQUAREPIXELS;
#define ASPECTHEIGHT(h) (SQUAREPIXELS ? (h) : 6 * (h) / 5)

extern int SCREENWIDTH;
extern int SCREENHEIGHT;
extern int NONWIDEWIDTH; // [crispy] non-widescreen SCREENWIDTH
extern int WIDESCREENDELTA; // [crispy] horizontal widescreen offset
// [Daniel DOOM] A place in the window (0 to 1) on the 320x200 screen.
void I_WindowToScreen (float wx, float wy, int *x, int *y);
void I_GetScreenDimensions (void); // [crispy] re-calculate WIDESCREENDELTA
void I_ToggleVsync (void); // [crispy] calls native SDL vsync toggle

// Screen height used when aspect_ratio_correct=true.

#define ORIGHEIGHT_4_3 240 // [crispy]
#define MAXHEIGHT_4_3 (MAXHEIGHT * ORIGHEIGHT_4_3 / ORIGHEIGHT) // [crispy]

extern int SCREENHEIGHT_4_3;

typedef boolean (*grabmouse_callback_t)(void);

// Called by D_DoomMain,
// determines the hardware configuration
// and sets up the video mode
void I_InitGraphics (void);

void I_GraphicsCheckCommandLine(void);

void I_ShutdownGraphics(void);

// Takes full 8 bit values.
#ifndef CRISPY_TRUECOLOR
void I_SetPalette (byte* palette);
int I_GetPaletteIndex(int r, int g, int b);
#else
void I_SetPalette (int palette);
extern const pixel_t I_MapRGB (const uint8_t r, const uint8_t g, const uint8_t b);
#endif

extern byte gamma2table[18][256];
void I_SetGammaTable (void);

extern fixed_t fractionaltic;

void I_UpdateNoBlit (void);
void I_FinishUpdate (void);

void I_ReadScreen (pixel_t* scr);

void I_BeginRead (void);

void I_SetWindowTitle(const char *title);

// [Daniel DOOM] the renderer in use, as the title bar shows it
void I_SetRendererLabel(const char *label);
const char *I_RendererLabel(void);
boolean I_WantedHardware(void);   // asked for, by setting or -hardware
extern int vid_hardware;

void I_CheckIsScreensaver(void);
void I_SetGrabMouseCallback(grabmouse_callback_t func);

void I_DisplayFPSDots(boolean dots_on);
void I_BindVideoVariables(void);

void I_InitWindowTitle(void);
void I_RegisterWindowIcon(const unsigned int *icon, int width, int height);
void I_InitWindowIcon(void);

// Called before processing any tics in a frame (just after displaying a frame).
// Time consuming syncronous operations are performed here (joystick reading).

void I_StartFrame (void);

// Called before processing each tic in a frame.
// Quick syncronous operations are performed here.

void I_StartTic (void);

void I_UpdateFracTic (void); // [crispy]
void I_StartDisplay (void); // [crispy]

// Enable the loading disk image displayed when reading from disk.

void I_EnableLoadingDisk(int xoffs, int yoffs);

extern char *video_driver;
extern boolean screenvisible;

extern int vanilla_keyboard_mapping;
extern boolean screensaver_mode;
extern int usegamma;

// [Daniel DOOM] the last palette passed to I_SetPalette (before gamma),
// and the gamma table in use
extern byte i_raw_palette[768];
const byte *I_GammaTable(void);
extern pixel_t *I_VideoBuffer;

extern int screen_width;
extern int screen_height;
extern int fullscreen;
extern int fullscreen_exclusive; // [Daniel DOOM]
int I_GetDisplayMode(void); // [Daniel DOOM] 0 windowed, 1 fullscreen, 2 exclusive
void I_SetDisplayMode(int mode);
extern int aspect_ratio_correct;
extern int integer_scaling;
extern int smooth_pixel_scaling;
extern int vga_porch_flash;
extern int force_software_renderer;

extern int png_screenshots;

extern char *window_position;
void I_GetWindowPosition(int *x, int *y, int w, int h);

// Joystic/gamepad hysteresis
extern unsigned int joywait;

extern int usemouse;


#endif