//
// [Daniel DOOM] The music and audio output menu settings, shared by
// Doom, Heretic and Hexen.
//

#ifndef __M_AUDIOMENU__
#define __M_AUDIOMENU__

#include "doomtype.h"

void M_AudioSetHooks(void (*restart)(void), int (*change_music)(int device));

int M_MusicDeviceIndex(void);
const char *M_MusicDeviceName(void);
boolean M_OPL3Enabled(void);
const char *M_MidiResetName(void);
void M_CrispyToggleMusicDevice(int choice);
void M_CrispyToggleSoundFont(int choice);
void M_CrispyToggleSoundFontFx(int choice);
void M_CrispyToggleMidiOut(int choice);
void M_CrispyToggleMidiReset(int choice);
void M_CrispyToggleOPLChip(int choice);
void M_CrispyToggleSampleRate(int choice);
const char *M_SampleRateName(void);
void M_CrispyToggleAudioBuffer(int choice);
const char *M_AudioBufferName(void);
void M_CrispyToggleOutputDevice(int choice);
const char *M_OutputDeviceName(void);
void M_CrispyToggleAudioDriver(int choice);
void M_CrispyToggleHRTF(int choice);
const char *M_AudioDriverName(void);
const char *M_AudioDeviceFormat(void);

#endif
