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
//  [Daniel DOOM] The hardware renderer on Vulkan: the qgl* functions
//  recorded into Vulkan command buffers (see i_vkgl.c).
//

#ifndef __I_VKGL__
#define __I_VKGL__

#include "i_glvideo.h"

// After I_VK_Init: point the qgl* functions here.
boolean I_VKGL_Init(void);
void I_VKGL_Shutdown(void);
boolean I_VKGL_Active(void);

// I_GL_Program with the SPIR-V made ahead of time; 0 if there is none.
GLuint I_VKGL_Program(const char *vs, const char *fs, const char **attribs,
                      int numattribs);

// Show the colour of framebuffer fbo in the window (HDR or SDR).
void I_VKGL_SwapBuffers(GLuint fbo);

#endif
