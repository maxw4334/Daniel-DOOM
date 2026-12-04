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
//    [Daniel DOOM] Multithreaded software rendering.
//

#ifndef __R_MT__
#define __R_MT__

#include "doomtype.h"

extern int r_threads_active;
extern boolean r_mt_single;

// Around the drawing part of R_RenderPlayerView: Begin starts recording
// the draws (returning false if there is only one thread, when nothing
// changes), End draws what was recorded, on every thread.
boolean R_MT_BeginFrame(void);
void R_MT_EndFrame(void);

#endif
