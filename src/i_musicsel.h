//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//    [Daniel] SoundFont and MIDI output lists for the music menu.
//

#ifndef __I_MUSICSEL__
#define __I_MUSICSEL__

int I_NumSoundFonts(void);
const char *I_SoundFontPath(int i);
const char *I_SoundFontName(const char *path);
int I_CurrentSoundFont(const char *path);
const char *I_DefaultSoundFont(void);

int I_NumMidiOuts(void);
const char *I_MidiOutName(int i);
int I_CurrentMidiOut(const char *name);

#endif
