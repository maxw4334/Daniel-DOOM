//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//   [Daniel DOOM] PlayStation Doom sound: the WESS module (DOOMSND.WMD)
//   sequences played on a software model of the PlayStation's SPU.
//

#ifndef __I_PSXSND__
#define __I_PSXSND__

#include "doomtype.h"

typedef struct psxsnd_s psxsnd_t;

// Parse a WESS module; NULL if it is not one.  The data is copied.
psxsnd_t *PSXSND_Load(const byte *wmd, int len);
void PSXSND_Free(psxsnd_t *s);

// Decode the samples of an LCD file (a sample list, then SPU ADPCM data
// from offset 2048) into the module's patch samples.
void PSXSND_AddLCD(psxsnd_t *s, const byte *lcd, int len);

int PSXSND_NumSequences(psxsnd_t *s);

// Render a sound effect sequence at 44100 Hz, mono, 16-bit; returns a
// malloc'd buffer (NULL if silent) and its length in samples.
int16_t *PSXSND_RenderSfx(psxsnd_t *s, int seq, int *samples);

// Music: start a sequence (stopping any other), then mix stereo frames.
void PSXSND_Start(psxsnd_t *s, int seq);
void PSXSND_Stop(psxsnd_t *s);
boolean PSXSND_Playing(psxsnd_t *s);
// Reverb as the level sets it: an SPU reverb mode (0 off, 1 room,
// 2 studio A, 3 studio B, 4 studio C, 5 hall, 6 space) and its depth.
void PSXSND_SetReverb(psxsnd_t *s, int mode, int depth);
// Adds into out (interleaved stereo) at the given output rate.
void PSXSND_Mix(psxsnd_t *s, int32_t *out, int frames, int rate);

#endif
