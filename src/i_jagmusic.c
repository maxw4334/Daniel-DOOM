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
//   [Daniel DOOM] Atari Jaguar Doom music: the cartridge's songs played
//   with its own sampled instruments, mixed into SDL_mixer's music hook.
//
//   A song (a lump that starts "JAGSONG\0" and then holds the cartridge's
//   M_ lump) has a 36-byte header whose last long is the length of a
//   tick in samples at the Jaguar's mixing rate, then events, each a
//   delay in ticks and a command byte whose low nibble is the channel:
//     1x  instrument, left volume, right volume, 24-bit pitch (16.16)
//     2x  note off
//     4x  left volume, right volume
//     5x  24-bit pitch
//     0x, 3x  nothing
//   An instrument's number has its high bit set for a drum.  The bank
//   (a "JAGINSTR" lump made by the converter) holds the cartridge's
//   instruments: 28-byte big-endian headers (samples, loop start, loop
//   end, 1 = one-shot or 2 = looped, base note, gain) and unsigned 8-bit
//   samples at the mixing rate.
//

#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#ifndef DISABLE_SDL2MIXER
#include "SDL_mixer.h"
#endif

#include "doomtype.h"
#include "i_sound.h"

// The Jaguar mixes at about this rate; a tick and a pitch of 1.0 are
// counted in its samples.
#define JAG_RATE 21867
#define SONG_START 0x24
#define MAXCHAN 16
#define MAXINST 256

typedef struct
{
    const byte *pcm;
    int length, loopstart, loopend;
    boolean looped;
    int gain;           // 128 is unity
} jaginst_t;

static jaginst_t bank[MAXINST];

static const byte *bank_data;

static int BE32(const byte *p)
{
    return (int) (((unsigned) p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]);
}

void I_JAG_SetBank(const byte *data, int len)
{
    const byte *p, *end = data + len;
    int count, i;

    memset(bank, 0, sizeof(bank));
    bank_data = NULL;
    if (len < 10 || memcmp(data, "JAGINSTR", 8))
    {
        return;
    }
    count = data[8] | (data[9] << 8);
    p = data + 10;
    for (i = 0; i < count && p + 5 <= end; i++)
    {
        const int id = p[0];
        const int size = p[1] | (p[2] << 8) | (p[3] << 16) | (p[4] << 24);
        const byte *h = p + 5;
        jaginst_t *in = &bank[id];

        p = h + size;
        if (size < 28 || p > end)
        {
            break;
        }
        in->pcm = h + 28;
        in->length = BE32(h);
        if (in->length > size - 28 || in->length < 1)
        {
            in->length = size - 28;
        }
        in->loopstart = BE32(h + 4);
        in->loopend = BE32(h + 8);
        in->looped = BE32(h + 12) == 2 && in->loopstart >= 0
                  && in->loopend > in->loopstart
                  && in->loopend <= in->length;
        in->gain = BE32(h + 20);
        if (in->gain <= 0)
        {
            in->gain = 128;
        }
    }
    bank_data = data;
}

boolean I_JAG_IsSong(const byte *data, int len)
{
    return len > 8 + SONG_START && !memcmp(data, "JAGSONG", 8);
}

#ifndef DISABLE_SDL2MIXER

typedef struct
{
    const jaginst_t *inst;
    uint64_t pos;       // 32.32 sample position
    uint64_t step;      // per output sample
    int pitch;          // 16.16 at the Jaguar's rate
    int voll, volr;
    int fade;           // samples left of a note-off's fade, or 0
    boolean on;
} jagchan_t;

#define FADE 96

static jagchan_t chans[MAXCHAN];
static SDL_mutex *lock;
static boolean hooked, playing, paused, loop;
static int volume = 127;
static int mixer_freq = 44100;

static const byte *song;
static int songlen;
static int songpos;         // next event
static int countdown;       // ticks before it
static uint64_t tick_len;   // output samples per tick, 32.32
static uint64_t tick_left;

static const byte *reg_data;
static int reg_len;

static void SetPitch(jagchan_t *c, int pitch)
{
    c->pitch = pitch;
    c->step = (((uint64_t) pitch * JAG_RATE) << 16) / (unsigned) mixer_freq;
}

static int ArgCount(int cmd)
{
    switch (cmd >> 4)
    {
        case 1: return 6;
        case 4: return 2;
        case 5: return 3;
        default: return 0;
    }
}

static void Restart(void)
{
    memset(chans, 0, sizeof(chans));
    songpos = SONG_START;
    countdown = song[songpos];
}

// One tick of the sequencer.
static void Tick(void)
{
    int guard = 0;

    while (countdown == 0 && playing)
    {
        const int cmd = song[songpos + 1];
        const int n = ArgCount(cmd);
        const byte *a = song + songpos + 2;
        jagchan_t *c = &chans[cmd & 15];

        if (songpos + 2 + n > songlen)
        {
            break;
        }
        switch (cmd >> 4)
        {
            case 1:
                c->inst = &bank[a[0]];
                c->on = c->inst->pcm != NULL;
                c->pos = 0;
                c->fade = 0;
                c->voll = a[1];
                c->volr = a[2];
                SetPitch(c, (a[3] << 16) | (a[4] << 8) | a[5]);
                break;
            case 2:
                if (c->on && c->fade == 0)
                {
                    c->fade = FADE;
                }
                break;
            case 4:
                c->voll = a[0];
                c->volr = a[1];
                break;
            case 5:
                SetPitch(c, (a[0] << 16) | (a[1] << 8) | a[2]);
                break;
            default:
                break;
        }
        songpos += 2 + n;
        if (songpos + 1 >= songlen)
        {
            if (!loop)
            {
                playing = false;
                break;
            }
            Restart();
            if (++guard > 2)
            {
                break;
            }
            continue;
        }
        countdown = song[songpos];
    }
    if (countdown > 0)
    {
        countdown--;
    }
}

static void Jag_Callback(void *udata, Uint8 *stream, int len)
{
    int16_t *out = (int16_t *) stream;
    const int frames = len / 4;
    int i, ch;

    SDL_LockMutex(lock);
    if (song == NULL || !playing || paused)
    {
        memset(stream, 0, len);
        SDL_UnlockMutex(lock);
        return;
    }
    for (i = 0; i < frames; i++)
    {
        int l = 0, r = 0;

        while (tick_left < ((uint64_t) 1 << 32))
        {
            Tick();
            tick_left += tick_len;
        }
        tick_left -= (uint64_t) 1 << 32;

        for (ch = 0; ch < MAXCHAN; ch++)
        {
            jagchan_t *c = &chans[ch];
            const jaginst_t *in = c->inst;
            int idx, s0, s1, s, g;

            if (!c->on)
            {
                continue;
            }
            idx = (int) (c->pos >> 32);
            if (idx >= in->length)
            {
                c->on = false;
                continue;
            }
            s0 = in->pcm[idx] - 128;
            s1 = idx + 1 < in->length ? in->pcm[idx + 1] - 128 : s0;
            if (in->looped && idx + 1 >= in->loopend)
            {
                s1 = in->pcm[in->loopstart] - 128;
            }
            s = s0 * 256 + (int) (((int64_t) (s1 - s0) * (int64_t) (c->pos
                                    & 0xffffffffu)) >> 24);
            g = in->gain;
            if (c->fade > 0)
            {
                g = g * c->fade / FADE;
                if (--c->fade == 0)
                {
                    c->on = false;
                }
            }
            // a full-scale voice at full volume comes out near 8000
            l += (int) (((int64_t) s * c->voll * g) >> 16);
            r += (int) (((int64_t) s * c->volr * g) >> 16);

            c->pos += c->step;
            if (in->looped)
            {
                const uint64_t end = (uint64_t) in->loopend << 32;
                const uint64_t span = (uint64_t) (in->loopend - in->loopstart) << 32;

                while (c->pos >= end)
                {
                    c->pos -= span;
                }
            }
        }
        l = l * volume / 127;
        r = r * volume / 127;
        out[2 * i] = (int16_t) (l < -32768 ? -32768 : l > 32767 ? 32767 : l);
        out[2 * i + 1] = (int16_t) (r < -32768 ? -32768 : r > 32767 ? 32767 : r);
    }
    SDL_UnlockMutex(lock);
}

static boolean I_JAG_InitMusic(void)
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

static void I_JAG_ShutdownMusic(void)
{
    Unhook();
    playing = false;
    song = NULL;
}

static void I_JAG_SetMusicVolume(int vol)
{
    volume = vol < 0 ? 0 : vol > 127 ? 127 : vol;
}

static void I_JAG_PauseSong(void)
{
    paused = true;
}

static void I_JAG_ResumeSong(void)
{
    paused = false;
}

static void *I_JAG_RegisterSong(void *data, int len)
{
    if (!I_JAG_IsSong(data, len))
    {
        return NULL;
    }
    reg_data = data;
    reg_len = len;
    return &reg_data;
}

static void I_JAG_UnRegisterSong(void *handle)
{
}

static void I_JAG_PlaySong(void *handle, boolean looping)
{
    int freq, channels, samples;
    Uint16 format;

    if (handle == NULL || bank_data == NULL || !I_JAG_InitMusic()
     || !Mix_QuerySpec(&freq, &format, &channels))
    {
        return;
    }

    SDL_LockMutex(lock);
    song = reg_data + 8;
    songlen = reg_len - 8;
    samples = BE32(song + SONG_START - 4);
    if (samples <= 0)
    {
        samples = 32;
    }
    mixer_freq = freq;
    tick_len = (((uint64_t) samples * freq) << 32) / JAG_RATE;
    tick_left = 0;
    loop = looping;
    playing = true;
    paused = false;
    Restart();
    SDL_UnlockMutex(lock);

    if (!hooked)
    {
        Mix_HookMusic(Jag_Callback, NULL);
        hooked = true;
    }
}

static void I_JAG_StopSong(void)
{
    Unhook();
    if (lock == NULL)
    {
        return;
    }
    SDL_LockMutex(lock);
    playing = false;
    song = NULL;
    SDL_UnlockMutex(lock);
}

static boolean I_JAG_MusicIsPlaying(void)
{
    return playing;
}

const music_module_t music_jag_module =
{
    NULL,
    0,
    I_JAG_InitMusic,
    I_JAG_ShutdownMusic,
    I_JAG_SetMusicVolume,
    I_JAG_PauseSong,
    I_JAG_ResumeSong,
    I_JAG_RegisterSong,
    I_JAG_UnRegisterSong,
    I_JAG_PlaySong,
    I_JAG_StopSong,
    I_JAG_MusicIsPlaying,
    NULL,
};

#endif // DISABLE_SDL2MIXER
