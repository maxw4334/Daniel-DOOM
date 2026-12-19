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
