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
//   [Daniel DOOM] SNES Doom music: the cartridge's own sound driver
//   running on an emulated SPC700, streamed through SDL_mixer's music
//   hook. Songs are lumps that hold "SNESSONG" and the cartridge's song
//   number; the ROM itself is handed over by the SNES converter.
//

#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#ifndef DISABLE_SDL2MIXER
#include "SDL_mixer.h"
#endif

#include "doomtype.h"
#include "i_sound.h"
#include "snes_spc/snes_apu.h"

#define SNES_RATE 32000

static const byte *snes_rom;
static size_t snes_romsize;

void I_SNES_SetRom(const byte *rom, size_t size)
{
    snes_rom = rom;
    snes_romsize = size;
}

boolean I_SNES_IsSong(const byte *data, int len)
{
    return len >= 10 && !memcmp(data, "SNESSONG", 8);
}

#ifndef DISABLE_SDL2MIXER

static snes_apu_t *apu;
static SDL_mutex *lock;
static boolean hooked, playing, paused;
static int volume = 127;
static unsigned song_handle;    // the song a handle stands for

// Resampling from 32 kHz to the mixer's rate, linear between frames.
static int mixer_freq;
static int16_t src[2 * 512];
static int src_len, src_pos;    // frames
static uint32_t frac;           // 16.16 position between src_pos and +1
static uint32_t step;

static void Refill(void)
{
    // keep the last frame so interpolation can reach across the refill
    src[0] = src[2 * (src_len - 1)];
    src[1] = src[2 * (src_len - 1) + 1];
    SAPU_Render(apu, src + 2, 511);
    src_len = 512;
    src_pos = 0;
}

static void SNES_Callback(void *udata, Uint8 *stream, int len)
{
    int16_t *out = (int16_t *) stream;
    int frames = len / 4, i;

    SDL_LockMutex(lock);
    if (apu == NULL || !playing || paused)
    {
        memset(stream, 0, len);
        SDL_UnlockMutex(lock);
        return;
    }
    for (i = 0; i < frames; i++)
    {
        int l, r;

        while (src_pos + 1 >= src_len)
        {
            Refill();
        }
        l = src[2 * src_pos] + (int) (((int64_t) (src[2 * src_pos + 2]
                                       - src[2 * src_pos]) * frac) >> 16);
        r = src[2 * src_pos + 1] + (int) (((int64_t) (src[2 * src_pos + 3]
                                       - src[2 * src_pos + 1]) * frac) >> 16);
        l = l * volume / 127;
        r = r * volume / 127;
        out[2 * i] = (int16_t) (l < -32768 ? -32768 : l > 32767 ? 32767 : l);
        out[2 * i + 1] = (int16_t) (r < -32768 ? -32768 : r > 32767 ? 32767 : r);
        frac += step;
        src_pos += frac >> 16;
        frac &= 0xffff;
    }
    SDL_UnlockMutex(lock);
}

static boolean I_SNES_InitMusic(void)
{
    if (lock == NULL)
    {
        lock = SDL_CreateMutex();
    }
    return lock != NULL;
}

static void I_SNES_ShutdownMusic(void)
{
    if (hooked)
    {
        Mix_HookMusic(NULL, NULL);
        hooked = false;
    }
    if (lock != NULL)
    {
        SDL_LockMutex(lock);
    }
    SAPU_Close(apu);
    apu = NULL;
    playing = false;
    if (lock != NULL)
    {
        SDL_UnlockMutex(lock);
    }
}

static void I_SNES_SetMusicVolume(int vol)
{
    volume = vol < 0 ? 0 : vol > 127 ? 127 : vol;
}

static void I_SNES_PauseSong(void)
{
    paused = true;
}

static void I_SNES_ResumeSong(void)
{
    paused = false;
}

static void *I_SNES_RegisterSong(void *data, int len)
{
    const byte *d = data;

    if (!I_SNES_IsSong(d, len))
    {
        return NULL;
    }
    song_handle = d[8] | (d[9] << 8);
    return &song_handle;
}

static void I_SNES_UnRegisterSong(void *handle)
{
}

static void I_SNES_PlaySong(void *handle, boolean looping)
{
    unsigned song;
    int freq, channels;
    Uint16 format;

    if (handle == NULL || snes_rom == NULL || !I_SNES_InitMusic()
     || !Mix_QuerySpec(&freq, &format, &channels))
    {
        return;
    }
    song = *(unsigned *) handle;

    SDL_LockMutex(lock);
    if (apu == NULL)
    {
        apu = SAPU_Open(snes_rom, snes_romsize);
        if (apu == NULL)
        {
            fprintf(stderr, "SNES music: the cartridge's driver did not "
                            "start.\n");
        }
    }
    playing = apu != NULL && SAPU_PlaySong(apu, song);
    mixer_freq = freq;
    step = (uint32_t) (((uint64_t) SNES_RATE << 16) / freq);
    src_len = 1;
    src_pos = 0;
    src[0] = src[1] = 0;
    frac = 0;
    paused = false;
    SDL_UnlockMutex(lock);

    // Every SNES Doom song loops on the cartridge too.
    (void) looping;

    if (playing && !hooked)
    {
        Mix_HookMusic(SNES_Callback, NULL);
        hooked = true;
    }
}

static void I_SNES_StopSong(void)
{
    if (hooked)
    {
        Mix_HookMusic(NULL, NULL);
        hooked = false;
    }
    if (lock == NULL)
    {
        return;
    }
    SDL_LockMutex(lock);
    if (apu != NULL && playing)
    {
        SAPU_StopSong(apu);
    }
    playing = false;
    SDL_UnlockMutex(lock);
}

static boolean I_SNES_MusicIsPlaying(void)
{
    return playing;
}

const music_module_t music_snes_module =
{
    NULL,
    0,
    I_SNES_InitMusic,
    I_SNES_ShutdownMusic,
    I_SNES_SetMusicVolume,
    I_SNES_PauseSong,
    I_SNES_ResumeSong,
    I_SNES_RegisterSong,
    I_SNES_UnRegisterSong,
    I_SNES_PlaySong,
    I_SNES_StopSong,
    I_SNES_MusicIsPlaying,
    NULL,
};

#endif // DISABLE_SDL2MIXER
