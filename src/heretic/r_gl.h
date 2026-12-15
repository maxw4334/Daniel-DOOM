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
//   Hardware (OpenGL) 3D view.  Draws the same world as the software
//   renderer, with the game's own COLORMAP lighting done per pixel, at
//   the window's native resolution.
//

#ifndef __R_GL__
#define __R_GL__

#include "doomdef.h"
#include "v_patch.h"

// True when the hardware renderer draws the 3D view.
boolean R_GL_Active(void);

// The view pitch, in radians, up > 0 (set by R_SetupFrame).
extern double r_gl_pitch;

// Without true pitch: the software renderer's shear, in NDC units.
extern double r_gl_shear;

// Draw the 3D view for this frame.  Called from R_RenderPlayerView after
// R_SetupFrame.
void R_GL_RenderView(player_t *player);

// A new level was loaded: rebuild the floor and ceiling polygons.
void R_GL_LevelLoaded(void);

// Draw a patch into an index+alpha (2 bytes per texel) image of w x h,
// with its top-left corner at x, y.
void R_GL_DrawPatchInto(const patch_t *patch, int x, int y,
                        byte *out, int w, int h);

// Build wall texture texnum into an index+alpha image of
// texturewidth x textureheight (r_data.c).
void R_GL_CompositeTexture(int texnum, byte *out);
void R_GL_CompositeTextureRows(int texnum, byte *out, int h);
int R_GL_TextureFullHeight(int texnum);

void R_GL_UpdateTexture(int texnum, const byte *pixels);

#endif
