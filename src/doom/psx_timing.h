//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//   [Daniel DOOM] PlayStation game speed (see psx_timing.c).
//

#ifndef __PSX_TIMING__
#define __PSX_TIMING__

#include "doomtype.h"
#include "m_fixed.h"

extern int psx_timing;
extern boolean psx_timing_demo;  // a demo is being set up
extern boolean psxworld;
extern boolean psx_worldtick;
extern int psx_worldtics;
extern int psx_world_gametic;

// A clock for the world's own periodic events: Doom tics, or with
// PlayStation speed the world's 15 Hz tics, as the PlayStation counts.
#define WORLDTIC (psxworld ? psx_worldtics : leveltime)

// The PlayStation's tic rate, for the movers' waits
#define MOVERTICRATE (psxworld ? 15 : TICRATE)

void PSX_TimingInit(void);
void PSX_ApplyTiming(boolean allowed);
void PSX_StartLevelTiming(void);
void PSX_TimingTic(void);
fixed_t PSX_WorldFrac(fixed_t fractionaltic);

#endif
