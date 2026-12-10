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
//   [Daniel DOOM] PlayStation Doom music: the disc's sequences played
//   with its own samples (i_psxsnd.c), mixed into SDL_mixer's music hook.
//
//   A song lump starts "PSXMUSIC", then the sequence number and the
//   track number (16-bit each), then the track's LCD sample file.  The
//   module (DOOMSND.WMD) comes from the PSXWMD lump.
//

#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#ifndef DISABLE_SDL2MIXER
#include "SDL_mixer.h"
#endif

#include "doomtype.h"
#include "i_psxsnd.h"
#include "i_sound.h"

#ifndef DISABLE_SDL2MIXER

static psxsnd_t *module;
static SDL_mutex *lock;
static boolean hooked, playing, paused;
static const byte *reg_data;
static int reg_len;
static int volume = 127;
static int mixer_freq = 44100;
static int rev_mode, rev_depth;
static int32_t *mixbuf;
static int mixbuf_frames;

void I_PSX_SetModule(const byte *wmd, int len)
{
    if (module == NULL)
    {
        module = PSXSND_Load(wmd, len);
    }
}

void I_PSX_SetReverb(int mode, int depth)
{
    rev_mode = mode;
    rev_depth = depth;
    if (lock != NULL)
    {
        SDL_LockMutex(lock);
        PSXSND_SetReverb(module, mode, depth);
        SDL_UnlockMutex(lock);
    }
}

boolean I_PSX_IsSong(const byte *data, int len)
{
    return len > 12 && !memcmp(data, "PSXMUSIC", 8);
}

static void PSX_Callback(void *udata, Uint8 *stream, int len)
{
    int16_t *out = (int16_t *) stream;
    const int frames = len / 4;
    int i;

    SDL_LockMutex(lock);
    if (!playing || paused || module == NULL)
    {
        memset(stream, 0, len);
        SDL_UnlockMutex(lock);
        return;
    }
    if (frames > mixbuf_frames)
    {
        free(mixbuf);
        mixbuf = malloc(sizeof(int32_t) * 2 * frames);
        mixbuf_frames = frames;
    }
    memset(mixbuf, 0, sizeof(int32_t) * 2 * frames);
    PSXSND_Mix(module, mixbuf, frames, mixer_freq);
    for (i = 0; i < frames * 2; i++)
    {
        int v = mixbuf[i] * volume / 127;

        out[i] = (int16_t) (v < -32768 ? -32768 : v > 32767 ? 32767 : v);
    }
    SDL_UnlockMutex(lock);
}

static boolean I_PSX_InitMusic(void)
{
    if (lock == NULL)
    {
        lock = SDL_CreateMutex();
    }
    return lock != NULL;
}

static void Unhook(void)
{
    if (hooked)
    {
        Mix_HookMusic(NULL, NULL);
        hooked = false;
    }
}

static void I_PSX_ShutdownMusic(void)
{
    Unhook();
    playing = false;
}

static void I_PSX_SetMusicVolume(int vol)
{
    volume = vol < 0 ? 0 : vol > 127 ? 127 : vol;
}

static void I_PSX_PauseSong(void)
{
    paused = true;
}

static void I_PSX_ResumeSong(void)
{
    paused = false;
}

static void *I_PSX_RegisterSong(void *data, int len)
{
    if (!I_PSX_IsSong(data, len))
    {
        return NULL;
    }
    reg_data = data;
    reg_len = len;
    return &reg_data;
}

static void I_PSX_UnRegisterSong(void *handle)
{
}

static void I_PSX_PlaySong(void *handle, boolean looping)
{
    int freq, channels;
    Uint16 format;

    if (handle == NULL || module == NULL || !I_PSX_InitMusic()
     || !Mix_QuerySpec(&freq, &format, &channels))
    {
        return;
    }

    SDL_LockMutex(lock);
    mixer_freq = freq;
    PSXSND_AddLCD(module, reg_data + 12, reg_len - 12);
    PSXSND_SetReverb(module, rev_mode, rev_depth);
    PSXSND_Start(module, reg_data[8] | (reg_data[9] << 8));
    playing = true;
    paused = false;
    SDL_UnlockMutex(lock);

    if (!hooked)
    {
        Mix_HookMusic(PSX_Callback, NULL);
        hooked = true;
    }
}

static void I_PSX_StopSong(void)
{
    Unhook();
    if (lock == NULL)
    {
        return;
    }
    SDL_LockMutex(lock);
    playing = false;
    PSXSND_Stop(module);
    SDL_UnlockMutex(lock);
}

static boolean I_PSX_MusicIsPlaying(void)
{
    return playing;
}

const music_module_t music_psx_module =
{
    NULL,
    0,
    I_PSX_InitMusic,
    I_PSX_ShutdownMusic,
    I_PSX_SetMusicVolume,
    I_PSX_PauseSong,
    I_PSX_ResumeSong,
    I_PSX_RegisterSong,
    I_PSX_UnRegisterSong,
    I_PSX_PlaySong,
    I_PSX_StopSong,
    I_PSX_MusicIsPlaying,
    NULL,
};

#else

void I_PSX_SetModule(const byte *wmd, int len) { }
void I_PSX_SetReverb(int mode, int depth) { }
boolean I_PSX_IsSong(const byte *data, int len) { return false; }

#endif // DISABLE_SDL2MIXER
