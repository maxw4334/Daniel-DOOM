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
//  [Daniel DOOM] The graphics settings shared by Doom's, Heretic's and
//  Hexen's menus, so each game offers the same ones and they behave the
//  same way.
//

#include <stdio.h>

#include "doomtype.h"
#include "i_glvideo.h"
#include "i_video.h"
#include "m_gfxmenu.h"
#include "m_misc.h"
#include "i_vkvideo.h"
#include "crispy.h"
#include "i_threads.h"
#include "SDL.h"

extern int gl_render_scale; // i_video.c

static void Step(int *setting, int dir, int num)
{
    *setting = (*setting + (dir == 1 ? 1 : num - 1)) % num;
}

void M_GfxToggleRenderer(int dir)
{
    Step(&vid_hardware, dir, 2);
}

const char *M_GfxRendererName(void)
{
    const boolean hw = vid_hardware != 0;

    if (I_GL_Active() != hw)
    {
        return hw ? "Hardware (on restart)" : "Software (on restart)";
    }
    return hw ? "Hardware" : "Software";
}

static const int render_scales[] = {50, 75, 100, 150, 200};

int M_GfxRenderScaleIndex(void)
{
    int i;

    for (i = (int) arrlen(render_scales) - 1; i > 0; --i)
    {
        if (gl_render_scale >= render_scales[i])
        {
            break;
        }
    }
    return i;
}

void M_GfxToggleRenderScale(int dir)
{
    int index = M_GfxRenderScaleIndex();

    Step(&index, dir, arrlen(render_scales));
    gl_render_scale = render_scales[index];
    I_GL_SetRenderScale(gl_render_scale);
}

const char *M_GfxRenderScaleName(void)
{
    static char name[8];

    M_snprintf(name, sizeof(name), "%d%%", render_scales[M_GfxRenderScaleIndex()]);
    return name;
}

void M_GfxToggleColor(int dir)
{
    Step(&gl_true_color, dir, 2);
}

const char *M_GfxColorName(const char *palette)
{
    return gl_true_color ? "True Color" : palette;
}

void M_GfxToggleFilter(int dir)
{
    Step(&gl_texture_filter, dir, 4);
}

const char *M_GfxFilterName(void)
{
    static const char *const names[] =
        {"Sharp", "Sharp, Mipmapped", "Bilinear", "Trilinear"};

    return names[gl_texture_filter < 0 ? 0 : gl_texture_filter > 3 ? 3
                 : gl_texture_filter];
}

static const int aniso_levels[] = {1, 2, 4, 8, 16};

int M_GfxAnisoIndex(void)
{
    int i;

    for (i = 4; i > 0 && gl_anisotropy < aniso_levels[i]; --i);
    return i;
}

void M_GfxToggleAniso(int dir)
{
    int index = M_GfxAnisoIndex();

    Step(&index, dir, 5);
    gl_anisotropy = aniso_levels[index];
}

const char *M_GfxAnisoName(void)
{
    static const char *const names[] = {"Off", "2x", "4x", "8x", "16x"};

    return names[M_GfxAnisoIndex()];
}

void M_GfxToggleLight(int dir)
{
    Step(&gl_smooth_light, dir, 2);
}

const char *M_GfxLightName(void)
{
    return gl_smooth_light ? "Smooth" : "Banded";
}

void M_GfxTogglePitch(int dir)
{
    Step(&gl_true_pitch, dir, 2);
}

const char *M_GfxPitchName(void)
{
    return gl_true_pitch ? "True 3D" : "Sheared";
}

void M_GfxToggleSky(int dir)
{
    Step(&gl_sky_dome, dir, 2);
}

const char *M_GfxSkyName(void)
{
    return gl_sky_dome ? "Dome" : "Tiled";
}

void M_GfxToggleLift(int dir)
{
    Step(&gl_sprite_lift, dir, 2);
}

const char *M_GfxLiftName(void)
{
    return gl_sprite_lift ? "Lifted" : "Sunk";
}

// Threads drawing the software view: Auto (one per core), then a fixed
// number.  Takes effect on the next frame.
static const int render_threads[] = {0, 1, 2, 3, 4, 6, 8, 12, 16};

void M_GfxToggleRenderThreads(int dir)
{
    const int n = (int) arrlen(render_threads);
    int i;

    for (i = 0; i < n - 1; i++)
    {
        if (render_threads[i] >= crispy->renderthreads)
        {
            break;
        }
    }
    Step(&i, dir, n);
    crispy->renderthreads = render_threads[i];
}

const char *M_GfxRenderThreadsName(void)
{
    static char name[24];

    if (!I_ThreadsAvailable())
    {
        return "1 (no threads here)";
    }
    if (crispy->renderthreads <= 0)
    {
        M_snprintf(name, sizeof(name), "Auto (%d)", SDL_GetCPUCount());
    }
    else
    {
        M_snprintf(name, sizeof(name), "%d", crispy->renderthreads);
    }
    return name;
}

// --- the display: Vulkan and HDR -------------------------------------------

// Vulkan (with HDR) for either renderer: the hardware renderer runs on it
// (else OpenGL), the software renderer's frames go through it (else SDL's
// own renderer).  Takes effect on restart.
void M_GfxToggleVulkan(int dir)
{
    Step(&vid_vulkan, dir, 2);
}

const char *M_GfxVulkanName(void)
{
    const boolean want = vid_vulkan != 0;

    if (I_GL_Active())
    {
        if (I_GL_UsingVulkan() != want)
        {
            return want ? "Vulkan (on restart)" : "OpenGL (on restart)";
        }
        return want ? "Vulkan" : "OpenGL";
    }
    if (I_VK_Active() != want)
    {
        return want ? "Vulkan (on restart)" : "SDL (on restart)";
    }
    return want ? "Vulkan" : "SDL";
}

void M_GfxToggleHDR(int dir)
{
    Step(&vid_hdr, dir, 2);
    I_VK_SettingsChanged();
}

const char *M_GfxHDRName(void)
{
    return vid_hdr ? "On" : "Off";
}

// What the display gets now.
const char *M_GfxDisplayName(void)
{
    if (!I_VK_Active())
    {
        return "SDR (HDR needs Vulkan)";
    }
    if (vid_hdr && !I_VK_HDRAvailable())
    {
        return "SDR (Windows HDR is off)";
    }
    return I_VK_OutputName();
}

static const int paper_whites[] = {80, 100, 120, 160, 200, 250, 300, 400, 500};

static void StepList(int *value, const int *list, int n, int dir)
{
    int i;

    for (i = 0; i < n - 1 && list[i] < *value; i++);
    Step(&i, dir, n);
    *value = list[i];
}

void M_GfxTogglePaperWhite(int dir)
{
    StepList(&vid_hdr_paperwhite, paper_whites, arrlen(paper_whites), dir);
    I_VK_SettingsChanged();
}

const char *M_GfxPaperWhiteName(void)
{
    static char name[16];

    M_snprintf(name, sizeof(name), "%d nits", vid_hdr_paperwhite);
    return name;
}

// 100-nit steps from 300 to 4000
void M_GfxTogglePeak(int dir)
{
    int v = (vid_hdr_peak + 50) / 100 * 100;

    v += dir == 1 ? 100 : -100;
    if (v > 4000) v = 300;
    if (v < 300) v = 4000;
    vid_hdr_peak = v;
    I_VK_SettingsChanged();
}

const char *M_GfxPeakName(void)
{
    static char name[16];

    M_snprintf(name, sizeof(name), "%d nits", vid_hdr_peak);
    return name;
}

// colour strength, to make up for HDR's duller look (or to taste)
void M_GfxToggleSaturation(int dir)
{
    int v = (vid_saturation + 2) / 5 * 5;

    v += dir == 1 ? 5 : -5;
    if (v > 200) v = 50;
    if (v < 50) v = 200;
    vid_saturation = v;
}

const char *M_GfxSaturationName(void)
{
    static char name[16];

    M_snprintf(name, sizeof(name), "%d%%", vid_saturation);
    return name;
}

// [Daniel DOOM] black level: nits at the palette's black, in HDR
void M_GfxToggleBlack(int dir)
{
    vid_hdr_black += dir == 1 ? 1 : -1;
    if (vid_hdr_black > 50) vid_hdr_black = 0;
    if (vid_hdr_black < 0) vid_hdr_black = 50;
}

const char *M_GfxBlackName(void)
{
    static char name[16];

    M_snprintf(name, sizeof(name), "%d.%d nits", vid_hdr_black / 10,
               vid_hdr_black % 10);
    return name;
}

// the status bar's brightness, against the game's
void M_GfxToggleHud(int dir)
{
    vid_hud_brightness += dir == 1 ? 5 : -5;
    if (vid_hud_brightness > 100) vid_hud_brightness = 30;
    if (vid_hud_brightness < 30) vid_hud_brightness = 100;
}

const char *M_GfxHudName(void)
{
    static char name[16];

    M_snprintf(name, sizeof(name), "%d%%", vid_hud_brightness);
    return name;
}
