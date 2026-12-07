//
// Daniel DOOM: PlayStation Doom gameplay specials.
//
// Behaviour follows PsyDoom by Darragh Coy (GPLv3),
// https://github.com/BodbDearg/PsyDoom
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//

#ifndef __PSX_SPEC__
#define __PSX_SPEC__

#include "p_local.h"

// Sector specials 200 (glow to dark), 201 (glow to bright), 202 (rapid
// strobe) and 204 (fast strobe).
void PSX_SpawnSectorLight(sector_t *sector);

// Finds the sectors tagged 666-671 and makes the Hell Knight's death call
// A_BossDeath, as on the PlayStation.
void PSX_InitBossSpecials(void);

void A_BossDeath(mobj_t *mo);

// A_BossDeath on the PlayStation: once every monster of a boss type is
// dead, the sectors with that type's tag move.
void PSX_BossDeath(mobj_t *mo);

// A map thing's blend mode (psx_conv.h): aim and nightmare health.
void PSX_ApplyBlend(mobj_t *mo);

// The animated fire sky: set up after the sky is chosen, then each tic.
void PSX_InitFireSky(void);
void PSX_FireSkyTicker(void);

#endif
