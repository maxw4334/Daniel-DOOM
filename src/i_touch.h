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
//    [Daniel DOOM] On-screen touch controls (Android).
//

#ifndef __I_TOUCH__
#define __I_TOUCH__

#include "SDL.h"

// Set by the game (2 and 3: a LAN game's waiting room, with BACK alone or
// with OK): true while menus, title, intermission or finale are
// up (the overlay shows menu buttons), and true on screens a tap moves on
// from.
extern int (*I_Touch_MenuMode) (void);
extern int (*I_Touch_StartScreen) (void);
// True while text is typed (the console): a tap brings the keyboard back.
extern int (*I_Touch_Typing) (void);

// A tap in a menu that is on none of the buttons, 0 to 1 across the window;
// the game picks the row there and returns true, and OK is pressed.
extern int (*I_Touch_MenuTap) (float x, float y);

// Whether dragging looks up and down (config "touch_look", off: phones
// play like the original, with the view level and autoaim).
extern int touch_look;

// True while the touch controls are the input in use, and then also when
// they do not look up and down.
int I_Touch_Visible(void);
// On a touch screen, in use just now or not.
int I_Touch_Enabled(void);
int I_Touch_LookOff(void);

// For touch controls drawn outside the engine (the web page): called on
// each touch input, so the rules above apply until another input is used.
void I_Touch_External(void);

// Called once the renderer exists.
void I_Touch_Init(SDL_Renderer *renderer);
// [Daniel DOOM] Or, with Vulkan (no SDL renderer), once the window exists:
// I_Touch_Draw then keeps the overlay as triangles in window pixels, and
// the presenter draws them (I_Touch_Vertices).
void I_Touch_InitWindow(SDL_Window *window);

typedef struct
{
    float x, y;
    unsigned char r, g, b, a;
} i_touch_vertex_t;

int I_Touch_Vertices(const i_touch_vertex_t **v);

// Every SDL event goes past this first; true if it was the overlay's.
int I_Touch_Event(const SDL_Event *ev);

// Once a tic, after the other input: posts the stick's movement.
void I_Touch_Tic(void);

// Draws the overlay over the finished frame, before it is presented.
void I_Touch_Draw(void);

#endif
