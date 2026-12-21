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
//  [Daniel DOOM] Vulkan presenter: the frame goes to the screen through a
//  Vulkan swapchain, in SDR or HDR (HDR10 or scRGB).
//

#ifndef __I_VKVIDEO__
#define __I_VKVIDEO__

#include "SDL.h"
#include "doomtype.h"

// settings (i_video.c binds them)
extern int vid_vulkan;          // present with Vulkan when it is there
extern int vid_hdr;             // 0 off, 1 on (HDR10, else scRGB)
extern int vid_hdr_paperwhite;  // nits for the palette's white
extern int vid_hdr_peak;        // the display's brightest nits
extern int vid_saturation;      // colour strength, percent (100 = as is)
extern int vid_hdr_black;       // tenths of a nit at black (HDR)
extern int vid_hud_brightness;  // percent, the status bar's
// [Daniel DOOM] set by the game each frame: the HDR calibration page it
// shows (0 none), and where its status bar starts (0..1 of the screen
// buffer's height, >1 none); i_glvideo.c gives the hardware frame's
extern int i_vk_calibration;
extern float i_vk_hud_top, i_vk_hud_top_window;

int I_VK_WindowFlags(void);
boolean I_VK_Init(SDL_Window *window, boolean vsync);
void I_VK_Shutdown(void);
boolean I_VK_Active(void);
const char *I_VK_RendererName(void);
const char *I_VK_FailReason(void);

// what the swapchain shows: "SDR", "HDR10" or "scRGB"
const char *I_VK_OutputName(void);
// whether the display offers HDR at all (Windows HDR switched on)
boolean I_VK_HDRAvailable(void);

void I_VK_SetVsync(boolean vsync);
// the swapchain follows vid_hdr and its levels on the next frame
void I_VK_SettingsChanged(void);

// The 8-bit frame (w x h, shown display_h tall) through the palette.
void I_VK_Present(const byte *buffer, int w, int h, int display_h,
                  const SDL_Color *palette);

#endif
