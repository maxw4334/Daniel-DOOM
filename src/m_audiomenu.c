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
//  [Daniel DOOM] The music and audio output menu settings, shared by
//  Doom, Heretic and Hexen.  Each game hands over how it restarts its
//  sound (M_AudioSetHooks).
//

#include <stdlib.h>
#include <string.h>

#include "SDL.h"

#include "doomtype.h"
#include "i_musicsel.h"
#include "i_sound.h"
#include "m_audiomenu.h"
#include "m_misc.h"

static void (*restart_hook)(void);
static int (*music_hook)(int device);

void M_AudioSetHooks(void (*restart)(void), int (*change_music)(int device))
{
    restart_hook = restart;
    music_hook = change_music;
}

static void M_AudioRestart(void)
{
    if (restart_hook != NULL)
    {
        restart_hook();
    }
}

static void M_AudioChangeMusicDevice(int device)
{
    if (music_hook != NULL)
    {
        music_hook(device);
    }
    else
    {
        I_ChangeMusicDevice(device);
    }
}

static void ChangeSettingEnum(int *setting, int choice, int num_values)
{
    if (choice == 1)
    {
        *setting += 1;
    }
    else
    {
        *setting += num_values - 1;
    }

    *setting %= num_values;
}

// [Daniel] Music page: device, SoundFont, MIDI output, reset, OPL chip.

static const int music_devices[] =
{
    SNDDEVICE_SB,
#ifdef HAVE_FLUIDSYNTH
    SNDDEVICE_FSYNTH,
#endif
    SNDDEVICE_GENMIDI,
};

int M_MusicDeviceIndex(void)
{
    for (int i = 0; i < (int) arrlen(music_devices); i++)
    {
        if (music_devices[i] == snd_musicdevice)
        {
            return i;
        }
    }
    return snd_musicdevice == SNDDEVICE_ADLIB ? 0 : -1;
}

const char *M_MusicDeviceName(void)
{
    switch (snd_musicdevice)
    {
        case SNDDEVICE_ADLIB:
        case SNDDEVICE_SB:
            return "OPL Synth";
        case SNDDEVICE_FSYNTH:
            return "SoundFont";
        case SNDDEVICE_GENMIDI:
#ifdef _WIN32
            return "MIDI Out";
#else
            return "System MIDI";
#endif
        case SNDDEVICE_NONE:
            return "Off";
        default:
            return "Other";
    }
}

void M_CrispyToggleMusicDevice(int choice)
{
    int index = M_MusicDeviceIndex();

    if (index < 0)
    {
        index = 0;
    }
    else
    {
        ChangeSettingEnum(&index, choice, arrlen(music_devices));
    }

    M_AudioChangeMusicDevice(music_devices[index]);
}

void M_CrispyToggleSoundFont(int choice)
{
#ifdef HAVE_FLUIDSYNTH
    const int n = I_NumSoundFonts();
    int index = I_CurrentSoundFont(fsynth_sf_path);

    if (n == 0)
    {
        return;
    }

    if (index < 0)
    {
        index = 0;
    }
    else
    {
        ChangeSettingEnum(&index, choice, n);
    }

    fsynth_sf_path = M_StringDuplicate(I_SoundFontPath(index));

    if (snd_musicdevice == SNDDEVICE_FSYNTH)
    {
        M_AudioChangeMusicDevice(SNDDEVICE_FSYNTH);
    }
#endif
}

void M_CrispyToggleSoundFontFx(int choice)
{
#ifdef HAVE_FLUIDSYNTH
    choice = !(fsynth_reverb_active || fsynth_chorus_active);
    fsynth_reverb_active = fsynth_chorus_active = choice;

    if (snd_musicdevice == SNDDEVICE_FSYNTH)
    {
        M_AudioChangeMusicDevice(SNDDEVICE_FSYNTH);
    }
#endif
}

void M_CrispyToggleMidiOut(int choice)
{
#ifdef _WIN32
    const int n = I_NumMidiOuts();
    int index = I_CurrentMidiOut(winmm_midi_device);

    if (n == 0)
    {
        return;
    }

    ChangeSettingEnum(&index, choice, n);
    winmm_midi_device = M_StringDuplicate(I_MidiOutName(index));

    if (snd_musicdevice == SNDDEVICE_GENMIDI)
    {
        M_AudioChangeMusicDevice(SNDDEVICE_GENMIDI);
    }
#endif
}

static const char *const midireset_names[] =
{
    "None", "GM", "GS (SC-55)", "XG",
};

const char *M_MidiResetName(void)
{
#ifdef _WIN32
    if (winmm_reset_type >= 0 && winmm_reset_type < (int) arrlen(midireset_names))
    {
        return midireset_names[winmm_reset_type];
    }
#endif
    return midireset_names[0];
}

void M_CrispyToggleMidiReset(int choice)
{
#ifdef _WIN32
    ChangeSettingEnum(&winmm_reset_type, choice, arrlen(midireset_names));

    if (snd_musicdevice == SNDDEVICE_GENMIDI)
    {
        M_AudioChangeMusicDevice(SNDDEVICE_GENMIDI);
    }
#endif
}

boolean M_OPL3Enabled(void)
{
    return snd_dmxoption != NULL && strstr(snd_dmxoption, "-opl3") != NULL;
}

void M_CrispyToggleOPLChip(int choice)
{
    const boolean reverse = snd_dmxoption != NULL
                         && strstr(snd_dmxoption, "-reverse") != NULL;
    const boolean opl3 = !M_OPL3Enabled();

    snd_dmxoption = M_StringDuplicate(opl3 ? (reverse ? "-opl3 -reverse" : "-opl3")
                                           : (reverse ? "-reverse" : ""));

    if (snd_musicdevice == SNDDEVICE_SB || snd_musicdevice == SNDDEVICE_ADLIB)
    {
        M_AudioChangeMusicDevice(snd_musicdevice);
    }
}


// [Daniel DOOM] Audio output page.  Every change reopens the audio device
// at once (S_RestartAudio) and carries on with the same song.

static const int audio_rates[] = {44100, 48000, 88200, 96000};
static const int audio_buffers_ms[] = {10, 20, 28, 45, 90};

static int NearestIndex(const int *list, int n, int value)
{
    int i, best = 0;

    for (i = 1; i < n; i++)
    {
        if (abs(list[i] - value) < abs(list[best] - value))
        {
            best = i;
        }
    }
    return best;
}

void M_CrispyToggleSampleRate(int choice)
{
    int index = NearestIndex(audio_rates, arrlen(audio_rates), snd_samplerate);

    ChangeSettingEnum(&index, choice, arrlen(audio_rates));
    snd_samplerate = audio_rates[index];
    M_AudioRestart();
}

const char *M_SampleRateName(void)
{
    static char name[24];

    M_snprintf(name, sizeof(name), "%d.%d kHz", snd_samplerate / 1000,
               (snd_samplerate % 1000) / 100);
    return name;
}

void M_CrispyToggleAudioBuffer(int choice)
{
    int index = NearestIndex(audio_buffers_ms, arrlen(audio_buffers_ms),
                             snd_maxslicetime_ms);

    ChangeSettingEnum(&index, choice, arrlen(audio_buffers_ms));
    snd_maxslicetime_ms = audio_buffers_ms[index];
    M_AudioRestart();
}

// The mixer's buffer is the largest power of two that fits in
// snd_maxslicetime_ms (as GetSliceSize in i_sdlsound.c works it out).

const char *M_AudioBufferName(void)
{
    static char name[32];
    const int limit = snd_samplerate * snd_maxslicetime_ms / 1000;
    int slice = 256;

    while (slice * 2 <= limit && slice < 8192)
    {
        slice *= 2;
    }
    M_snprintf(name, sizeof(name), "%d ms (%d samples)",
               (slice * 1000 + snd_samplerate / 2) / snd_samplerate, slice);
    return name;
}

// 0 is the system default, then SDL's playback devices in its order.

static int OutputDeviceIndex(int n)
{
    int i;

    if (snd_outputdevice == NULL || !*snd_outputdevice)
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        const char *name = SDL_GetAudioDeviceName(i, 0);

        if (name != NULL && !strcmp(name, snd_outputdevice))
        {
            return i + 1;
        }
    }
    return 0;
}

void M_CrispyToggleOutputDevice(int choice)
{
    const int n = SDL_WasInit(SDL_INIT_AUDIO) ? SDL_GetNumAudioDevices(0) : 0;
    int index;

    if (n <= 0)
    {
        return;
    }
    index = OutputDeviceIndex(n);
    ChangeSettingEnum(&index, choice, n + 1);
    snd_outputdevice = index == 0 ? ""
                     : M_StringDuplicate(SDL_GetAudioDeviceName(index - 1, 0));
    M_AudioRestart();
}

const char *M_OutputDeviceName(void)
{
    static char name[24];

    if (snd_outputdevice == NULL || !*snd_outputdevice)
    {
        return "System default";
    }
    M_StringCopy(name, snd_outputdevice, sizeof(name));
    return name;
}

// 0 is SDL's own choice, then the drivers SDL was built with (on Windows:
// wasapi, directsound, winmm), leaving out the silent ones.

static int UsableAudioDrivers(const char **list, int max)
{
    const int n = SDL_GetNumAudioDrivers();
    int i, count = 0;

    for (i = 0; i < n && count < max; i++)
    {
        const char *driver = SDL_GetAudioDriver(i);

        if (strcmp(driver, "dummy") && strcmp(driver, "disk"))
        {
            list[count++] = driver;
        }
    }
    return count;
}

void M_CrispyToggleAudioDriver(int choice)
{
    const char *drivers[16];
    const int n = UsableAudioDrivers(drivers, arrlen(drivers));
    int i, index = 0;

    for (i = 0; i < n; i++)
    {
        if (snd_audiodriver != NULL && !strcasecmp(drivers[i], snd_audiodriver))
        {
            index = i + 1;
        }
    }
    ChangeSettingEnum(&index, choice, n + 1);
    snd_audiodriver = index == 0 ? "" : M_StringDuplicate(drivers[index - 1]);
    M_AudioRestart();
}

// HRTF positional sound for headphones: takes effect with the next
// update of each sound, nothing to restart.
void M_CrispyToggleHRTF(int choice)
{
    ChangeSettingEnum(&snd_hrtf, choice, 2);
}

const char *M_AudioDriverName(void)
{
    static char name[40];
    const char *current = SDL_GetCurrentAudioDriver();

    if (snd_audiodriver != NULL && *snd_audiodriver)
    {
        if (current != NULL && strcasecmp(current, snd_audiodriver))
        {
            // The chosen one would not open; say which one did.
            M_snprintf(name, sizeof(name), "%s (using %s)",
                       snd_audiodriver, current);
            return name;
        }
        return snd_audiodriver;
    }
    M_snprintf(name, sizeof(name), "Automatic (%s)",
               current != NULL ? current : "none");
    return name;
}

// What the sound card itself runs at, as Windows has it set: the game's
// mix is converted to this on the way out.

const char *M_AudioDeviceFormat(void)
{
    static char name[40];
    SDL_AudioSpec spec;
    int ok = -1;

    if (!SDL_WasInit(SDL_INIT_AUDIO))
    {
        return "Sound is off";
    }
    if (snd_outputdevice != NULL && *snd_outputdevice)
    {
        const int n = SDL_GetNumAudioDevices(0);
        const int index = OutputDeviceIndex(n);

        if (index > 0)
        {
            ok = SDL_GetAudioDeviceSpec(index - 1, 0, &spec);
        }
    }
    else
    {
        char *devname = NULL;

        ok = SDL_GetDefaultAudioInfo(&devname, &spec, 0);
        SDL_free(devname);
    }
    if (ok != 0 || spec.freq <= 0)
    {
        return "Unknown";
    }
    M_snprintf(name, sizeof(name), "%d.%d kHz, %d ch%s", spec.freq / 1000,
               (spec.freq % 1000) / 100, spec.channels,
               spec.freq == snd_samplerate ? "" : ", converted");
    return name;
}
