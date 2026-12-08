//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2008 David Flater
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
//	System interface for sound.
//

#include "config.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "SDL.h"

#ifdef HAVE_LIBSAMPLERATE
#include <samplerate.h>
#endif

#include "deh_str.h"
#include "i_sound.h"
#include "i_winaudio.h"
#include "i_system.h"
#include "i_swap.h"
#include "m_argv.h"
#include "m_misc.h"
#include "w_wad.h"
#include "z_zone.h"

#include "doomtype.h"


// [crispy] values 3 and higher might reproduce DOOM.EXE more accurately,
// but 1 is closer to "use_libsamplerate = 0" which is the default in Choco
// and causes only a short delay at startup
int use_libsamplerate = 1;

// Scale factor used when converting libsamplerate floating point numbers
// to integers. Too high means the sounds can clip; too low means they
// will be too quiet. This is an amount that should avoid clipping most
// of the time: with all the Doom IWAD sound effects, at least. If a PWAD
// is used, clipping might occur.

// [crispy] Get full output from libsamplerate. Our default is to use linear
// interpolation, which means the resampling process will not introduce any new
// clipping. This will also better match vanilla's volume.
float libsamplerate_scale = 1.0f;


#ifndef DISABLE_SDL2MIXER

#include "SDL_mixer.h"


#define LOW_PASS_FILTER
//#define DEBUG_DUMP_WAVS
#define NUM_CHANNELS 16*2 // [crispy] support up to 32 sound channels

typedef struct allocated_sound_s allocated_sound_t;

struct allocated_sound_s
{
    sfxinfo_t *sfxinfo;
    Mix_Chunk chunk;
    int use_count;
    int pitch;
    allocated_sound_t *prev, *next;
};

static boolean sound_initialized = false;

static allocated_sound_t *channels_playing[NUM_CHANNELS];

static int mixer_freq;
static Uint16 mixer_format;
static int mixer_channels;

// Daniel DOOM: sound diagnostics written to the log.  A post-mix hook
// measures what the mixer actually outputs, so a silent game can be told
// apart from a Windows routing problem.

static volatile Uint32 diag_frames_mixed = 0;
static volatile int diag_peak = 0;
static int diag_sounds_started = 0;
static int diag_sounds_failed = 0;
static int diag_last_vol = -1, diag_last_sep = -1;
static Uint32 diag_start_ticks = 0;
static int diag_report = 0;

static void DiagPostMix(void *udata, Uint8 *stream, int len)
{
    int i, n, peak = diag_peak;
    int bytes_per_frame;

    if (mixer_channels <= 0)
    {
        return;
    }

    if (mixer_format == AUDIO_F32SYS)
    {
        const float *f = (const float *) stream;
        n = len / (int) sizeof(float);
        for (i = 0; i < n; i += 7)
        {
            int v = (int) (f[i] * 32767.0f);
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        bytes_per_frame = (int) sizeof(float) * mixer_channels;
    }
    else if (mixer_format == AUDIO_S32SYS)
    {
        const Sint32 *q = (const Sint32 *) stream;
        n = len / 4;
        for (i = 0; i < n; i += 7)
        {
            int v = q[i] >> 16;
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        bytes_per_frame = 4 * mixer_channels;
    }
    else
    {
        const Sint16 *q = (const Sint16 *) stream;
        n = len / 2;
        for (i = 0; i < n; i += 7)
        {
            int v = q[i];
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        bytes_per_frame = 2 * mixer_channels;
    }

    diag_peak = peak;
    diag_frames_mixed += len / bytes_per_frame;
}

static void DiagLogDevices(void)
{
    char *name = NULL;
    SDL_AudioSpec spec;
    int i, n;

#if SDL_VERSION_ATLEAST(2, 24, 0)
    if (SDL_GetDefaultAudioInfo(&name, &spec, 0) == 0 && name != NULL)
    {
        printf("I_SDL_InitSound: default output device: %s (%d Hz, %d ch)\n",
               name, spec.freq, spec.channels);
        SDL_free(name);
    }
#endif

    n = SDL_GetNumAudioDevices(0);
    printf("I_SDL_InitSound: %d output device(s)\n", n);
    for (i = 0; i < n; ++i)
    {
        printf("    %d: %s\n", i, SDL_GetAudioDeviceName(i, 0));
    }
}

static void DiagReport(void)
{
    static const Uint32 report_ms[] = { 5000, 20000, 60000, 180000 };
    Uint32 now;

    if (diag_report >= (int) (sizeof(report_ms) / sizeof(*report_ms)))
    {
        return;
    }

    now = SDL_GetTicks() - diag_start_ticks;

    if (now < report_ms[diag_report])
    {
        return;
    }

    ++diag_report;

    printf("Sound check at %us: mixer ran %u frames (%.1fs of audio), "
           "output peak %d/32767, %d sounds started, %d failed, "
           "last volume %d sep %d, %d channels playing, music %s\n",
           now / 1000, diag_frames_mixed,
           mixer_freq > 0 ? (double) diag_frames_mixed / mixer_freq : 0.0,
           diag_peak, diag_sounds_started, diag_sounds_failed,
           diag_last_vol, diag_last_sep, Mix_Playing(-1),
           Mix_PlayingMusic() ? "playing (SDL_mixer)" : "not via SDL_mixer");
    diag_peak = 0;

    // [Daniel DOOM] Windows: report a muted or silent volume-mixer entry
    // for this program, and repair it once: snd_winfix clears itself after
    // the first check so a later choice in the volume mixer is respected.
    I_WinAudioCheck(diag_report == 1 && snd_winfix);
    if (diag_report == 1)
    {
        snd_winfix = 0;
    }
}

static boolean use_sfx_prefix;
static boolean (*ExpandSoundData)(sfxinfo_t *sfxinfo,
                                  byte *data,
                                  int samplerate,
                                  int bits,
                                  int length) = NULL;

// Doubly-linked list of allocated sounds.
// When a sound is played, it is moved to the head, so that the oldest
// sounds not used recently are at the tail.

static allocated_sound_t *allocated_sounds_head = NULL;
static allocated_sound_t *allocated_sounds_tail = NULL;
static int allocated_sounds_size = 0;


// Hook a sound into the linked list at the head.

static void AllocatedSoundLink(allocated_sound_t *snd)
{
    snd->prev = NULL;

    snd->next = allocated_sounds_head;
    allocated_sounds_head = snd;

    if (allocated_sounds_tail == NULL)
    {
        allocated_sounds_tail = snd;
    }
    else
    {
        snd->next->prev = snd;
    }
}

// Unlink a sound from the linked list.

static void AllocatedSoundUnlink(allocated_sound_t *snd)
{
    if (snd->prev == NULL)
    {
        allocated_sounds_head = snd->next;
    }
    else
    {
        snd->prev->next = snd->next;
    }

    if (snd->next == NULL)
    {
        allocated_sounds_tail = snd->prev;
    }
    else
    {
        snd->next->prev = snd->prev;
    }
}

static void FreeAllocatedSound(allocated_sound_t *snd)
{
    // Unlink from linked list.

    AllocatedSoundUnlink(snd);

    // Keep track of the amount of allocated sound data:

    allocated_sounds_size -= snd->chunk.alen;

    free(snd);
}

// Search from the tail backwards along the allocated sounds list, find
// and free a sound that is not in use, to free up memory.  Return true
// for success.

static boolean FindAndFreeSound(void)
{
    allocated_sound_t *snd;

    snd = allocated_sounds_tail;

    while (snd != NULL)
    {
        if (snd->use_count == 0)
        {
            FreeAllocatedSound(snd);
            return true;
        }

        snd = snd->prev;
    }

    // No available sounds to free...

    return false;
}

// Enforce SFX cache size limit.  We are just about to allocate "len"
// bytes on the heap for a new sound effect, so free up some space
// so that we keep allocated_sounds_size < snd_cachesize

static void ReserveCacheSpace(size_t len)
{
    if (snd_cachesize <= 0)
    {
        return;
    }

    // Keep freeing sound effects that aren't currently being played,
    // until there is enough space for the new sound.

    while (allocated_sounds_size + len > snd_cachesize)
    {
        // Free a sound.  If there is nothing more to free, stop.

        if (!FindAndFreeSound())
        {
            break;
        }
    }
}

// Allocate a block for a new sound effect.

static allocated_sound_t *AllocateSound(sfxinfo_t *sfxinfo, size_t len)
{
    allocated_sound_t *snd;

    // Keep allocated sounds within the cache size.

    ReserveCacheSpace(len);

    // Allocate the sound structure and data.  The data will immediately
    // follow the structure, which acts as a header.

    do
    {
        snd = malloc(sizeof(allocated_sound_t) + len);

        // Out of memory?  Try to free an old sound, then loop round
        // and try again.

        if (snd == NULL && !FindAndFreeSound())
        {
            return NULL;
        }

    } while (snd == NULL);

    // Skip past the chunk structure for the audio buffer

    snd->chunk.abuf = (byte *) (snd + 1);
    snd->chunk.alen = len;
    snd->chunk.allocated = 1;
    snd->chunk.volume = MIX_MAX_VOLUME;
    snd->pitch = NORM_PITCH;

    snd->sfxinfo = sfxinfo;
    snd->use_count = 0;

    // Keep track of how much memory all these cached sounds are using...

    allocated_sounds_size += len;

    AllocatedSoundLink(snd);

    return snd;
}

// Lock a sound, to indicate that it may not be freed.

static void LockAllocatedSound(allocated_sound_t *snd)
{
    // Increase use count, to stop the sound being freed.

    ++snd->use_count;

    //printf("++ %s: Use count=%i\n", snd->sfxinfo->name, snd->use_count);

    // When we use a sound, re-link it into the list at the head, so
    // that the oldest sounds fall to the end of the list for freeing.

    AllocatedSoundUnlink(snd);
    AllocatedSoundLink(snd);
}

// Unlock a sound to indicate that it may now be freed.

static void UnlockAllocatedSound(allocated_sound_t *snd)
{
    if (snd->use_count <= 0)
    {
        I_Error("Sound effect released more times than it was locked...");
    }

    --snd->use_count;

    //printf("-- %s: Use count=%i\n", snd->sfxinfo->name, snd->use_count);
}

// Search through the list of allocated sounds and return the one that matches
// the supplied sfxinfo entry and pitch level.

static allocated_sound_t * GetAllocatedSoundBySfxInfoAndPitch(sfxinfo_t *sfxinfo, int pitch)
{
    allocated_sound_t * p = allocated_sounds_head;

    while (p != NULL)
    {
        if (p->sfxinfo == sfxinfo && p->pitch == pitch)
        {
            return p;
        }
        p = p->next;
    }

    return NULL;
}

// Allocate a new sound chunk and pitch-shift an existing sound up-or-down
// into it.

static allocated_sound_t * PitchShift(allocated_sound_t *insnd, int pitch)
{
    allocated_sound_t * outsnd;
    Sint16 *inp, *outp;
    Sint16 *srcbuf, *dstbuf;
    Uint32 srclen, dstlen;

    srcbuf = (Sint16 *)insnd->chunk.abuf;
    srclen = insnd->chunk.alen;

    // determine ratio pitch:NORM_PITCH and apply to srclen, then invert.
    // This is an approximation of vanilla behaviour based on measurements
    dstlen = (int)((1 + (1 - (float)pitch / NORM_PITCH)) * srclen);

    // ensure that the new buffer is an even length
    if ((dstlen % 2) == 0)
    {
        dstlen++;
    }

    outsnd = AllocateSound(insnd->sfxinfo, dstlen);

    if (!outsnd)
    {
        return NULL;
    }

    outsnd->pitch = pitch;
    dstbuf = (Sint16 *)outsnd->chunk.abuf;

    // loop over output buffer. find corresponding input cell, copy over
    for (outp = dstbuf; outp < dstbuf + dstlen/2; ++outp)
    {
        inp = srcbuf + (int)((float)(outp - dstbuf) / dstlen * srclen);
        *outp = *inp;
    }

    return outsnd;
}

// When a sound stops, check if it is still playing.  If it is not,
// we can mark the sound data as CACHE to be freed back for other
// means.

static void ReleaseSoundOnChannel(int channel)
{
    allocated_sound_t *snd = channels_playing[channel];

    Mix_HaltChannel(channel);

    if (snd == NULL)
    {
        return;
    }

    channels_playing[channel] = NULL;

    UnlockAllocatedSound(snd);

    // if the sound is a pitch-shift and it's not in use, immediately
    // free it
    if (snd->pitch != NORM_PITCH && snd->use_count <= 0)
    {
        FreeAllocatedSound(snd);
    }
}

#ifdef HAVE_LIBSAMPLERATE

// Returns the conversion mode for libsamplerate to use.

static int SRC_ConversionMode(void)
{
    switch (use_libsamplerate)
    {
        // 0 = disabled

        default:
        case 0:
            return -1;

        // Ascending numbers give higher quality

        case 1:
            return SRC_LINEAR;
        case 2:
            return SRC_ZERO_ORDER_HOLD;
        case 3:
            return SRC_SINC_FASTEST;
        case 4:
            return SRC_SINC_MEDIUM_QUALITY;
        case 5:
            return SRC_SINC_BEST_QUALITY;
    }
}

// libsamplerate-based generic sound expansion function for any sample rate
//   unsigned 8 bits --> signed 16 bits
//   mono --> stereo
//   samplerate --> mixer_freq
// Returns number of clipped samples.
// DWF 2008-02-10 with cleanups by Simon Howard.

static boolean ExpandSoundData_SRC(sfxinfo_t *sfxinfo,
                                   byte *data,
                                   int samplerate,
                                   int bits,
                                   int length)
{
    SRC_DATA src_data;
    float *data_in;
    uint32_t i, abuf_index=0, clipped=0;
//    uint32_t alen;
    int retn;
    int16_t *expanded;
    allocated_sound_t *snd;
    Mix_Chunk *chunk;
    uint32_t samplecount = length / (bits / 8);

    src_data.input_frames = samplecount;
    data_in = malloc(samplecount * sizeof(float));
    src_data.data_in = data_in;
    src_data.src_ratio = (double)mixer_freq / samplerate;

    // We include some extra space here in case of rounding-up.
    src_data.output_frames = src_data.src_ratio * samplecount + (mixer_freq / 4);
    src_data.data_out = malloc(src_data.output_frames * sizeof(float));

    assert(src_data.data_in != NULL && src_data.data_out != NULL);

    // Convert input data to floats
    // [crispy] Handle 16 bit audio data
    if (bits == 16)
    {
        for (i=0; i<samplecount; ++i)
        {
            // Code below uses 32767, so use it here too and trust it to clip.
            data_in[i] = (int16_t)(data[i*2] | (data[i*2+1] << 8)) / 32767.0;
        }
    }
    else
    {
        for (i=0; i<length; ++i)
        {
            // Unclear whether 128 should be interpreted as "zero" or whether a
            // symmetrical range should be assumed.  The following assumes a
            // symmetrical range.
            data_in[i] = data[i] / 127.5 - 1;
        }
    }

    // Do the sound conversion

    retn = src_simple(&src_data, SRC_ConversionMode(), 1);
    assert(retn == 0);

    // Allocate the new chunk.

//    alen = src_data.output_frames_gen * 4;

    snd = AllocateSound(sfxinfo, src_data.output_frames_gen * 4);

    if (snd == NULL)
    {
        return false;
    }

    chunk = &snd->chunk;
    expanded = (int16_t *) chunk->abuf;

    // Convert the result back into 16-bit integers.

    for (i=0; i<src_data.output_frames_gen; ++i)
    {
        // libsamplerate does not limit itself to the -1.0 .. 1.0 range on
        // output, so a multiplier less than INT16_MAX (32767) is required
        // to avoid overflows or clipping.  However, the smaller the
        // multiplier, the quieter the sound effects get, and the more you
        // have to turn down the music to keep it in balance.

        // 22265 is the largest multiplier that can be used to resample all
        // of the Vanilla DOOM sound effects to 48 kHz without clipping
        // using SRC_SINC_BEST_QUALITY.  It is close enough (only slightly
        // too conservative) for SRC_SINC_MEDIUM_QUALITY and
        // SRC_SINC_FASTEST.  PWADs with interestingly different sound
        // effects or target rates other than 48 kHz might still result in
        // clipping--I don't know if there's a limit to it.

        // As the number of clipped samples increases, the signal is
        // gradually overtaken by noise, with the loudest parts going first.
        // However, a moderate amount of clipping is often tolerated in the
        // quest for the loudest possible sound overall.  The results of
        // using INT16_MAX as the multiplier are not all that bad, but
        // artifacts are noticeable during the loudest parts.

        float cvtval_f =
            src_data.data_out[i] * libsamplerate_scale * INT16_MAX;
        int32_t cvtval_i = cvtval_f + (cvtval_f < 0 ? -0.5 : 0.5);

        // Asymmetrical sound worries me, so we won't use -32768.
        if (cvtval_i < -INT16_MAX)
        {
            cvtval_i = -INT16_MAX;
            ++clipped;
        }
        else if (cvtval_i > INT16_MAX)
        {
            cvtval_i = INT16_MAX;
            ++clipped;
        }

        // Left and right channels

        expanded[abuf_index++] = cvtval_i;
        expanded[abuf_index++] = cvtval_i;
    }

    free(data_in);
    free(src_data.data_out);

    if (clipped > 0)
    {
        fprintf(stderr, "Sound '%s': clipped %u samples (%0.2f %%)\n", 
                        sfxinfo->name, clipped,
                        400.0 * clipped / chunk->alen);
    }

    return true;
}

#endif

static boolean ConvertibleRatio(int freq1, int freq2)
{
    int ratio;

    if (freq1 > freq2)
    {
        return ConvertibleRatio(freq2, freq1);
    }
    else if ((freq2 % freq1) != 0)
    {
        // Not in a direct ratio

        return false;
    }
    else
    {
        // Check the ratio is a power of 2

        ratio = freq2 / freq1;

        while ((ratio & 1) == 0)
        {
            ratio = ratio >> 1;
        }

        return ratio == 1;
    }
}

#ifdef DEBUG_DUMP_WAVS

// Debug code to dump resampled sound effects to WAV files for analysis.

static void WriteWAV(char *filename, byte *data,
                     uint32_t length, int samplerate)
{
    FILE *wav;
    unsigned int i;
    unsigned short s;

    wav = M_fopen(filename, "wb");

    // Header

    fwrite("RIFF", 1, 4, wav);
    i = LONG(36 + samplerate);
    fwrite(&i, 4, 1, wav);
    fwrite("WAVE", 1, 4, wav);

    // Subchunk 1

    fwrite("fmt ", 1, 4, wav);
    i = LONG(16);
    fwrite(&i, 4, 1, wav);           // Length
    s = SHORT(1);
    fwrite(&s, 2, 1, wav);           // Format (PCM)
    s = SHORT(2);
    fwrite(&s, 2, 1, wav);           // Channels (2=stereo)
    i = LONG(samplerate);
    fwrite(&i, 4, 1, wav);           // Sample rate
    i = LONG(samplerate * 2 * 2);
    fwrite(&i, 4, 1, wav);           // Byte rate (samplerate * stereo * 16 bit)
    s = SHORT(2 * 2);
    fwrite(&s, 2, 1, wav);           // Block align (stereo * 16 bit)
    s = SHORT(16);
    fwrite(&s, 2, 1, wav);           // Bits per sample (16 bit)

    // Data subchunk

    fwrite("data", 1, 4, wav);
    i = LONG(length);
    fwrite(&i, 4, 1, wav);           // Data length
    fwrite(data, 1, length, wav);    // Data

    fclose(wav);
}

#endif

// Generic sound expansion function for any sample rate.
// Returns number of clipped samples (always 0).

static boolean ExpandSoundData_SDL(sfxinfo_t *sfxinfo,
                                   byte *data,
                                   int samplerate,
                                   int bits,
                                   int length)
{
    SDL_AudioCVT convertor;
    allocated_sound_t *snd;
    Mix_Chunk *chunk;
    uint32_t expanded_length;
    uint32_t samplecount = length / (bits / 8);

    // Calculate the length of the expanded version of the sample.

    expanded_length = (uint32_t) ((((uint64_t) samplecount) * mixer_freq) / samplerate);

    // Double up twice: 8 -> 16 bit and mono -> stereo

    expanded_length *= 4;

    // Allocate a chunk in which to expand the sound

    snd = AllocateSound(sfxinfo, expanded_length);

    if (snd == NULL)
    {
        return false;
    }

    chunk = &snd->chunk;

    // If we can, use the standard / optimized SDL conversion routines.

    if (samplerate <= mixer_freq
     && ConvertibleRatio(samplerate, mixer_freq)
     && SDL_BuildAudioCVT(&convertor,
                          bits == 16 ? AUDIO_S16 : AUDIO_U8, 1, samplerate,
                          mixer_format, mixer_channels, mixer_freq))
    {
        convertor.len = length;
        convertor.buf = malloc(convertor.len * convertor.len_mult);
        assert(convertor.buf != NULL);
        memcpy(convertor.buf, data, length);

        SDL_ConvertAudio(&convertor);

        memcpy(chunk->abuf, convertor.buf, chunk->alen);
        free(convertor.buf);
    }
    else
    {
        Sint16 *expanded = (Sint16 *) chunk->abuf;
        int expanded_length;
        int expand_ratio;
        int i;

        // Generic expansion if conversion does not work:
        //
        // SDL's audio conversion only works for rate conversions that are
        // powers of 2; if the two formats are not in a direct power of 2
        // ratio, do this naive conversion instead.

        // number of samples in the converted sound

        expanded_length = ((uint64_t) samplecount * mixer_freq) / samplerate;
        expand_ratio = (samplecount << 8) / expanded_length;

        for (i=0; i<expanded_length; ++i)
        {
            Sint16 sample;
            int src;

            src = (i * expand_ratio) >> 8;

            // [crispy] Handle 16 bit audio data
            if (bits == 16)
            {
                sample = data[src * 2] | (data[src * 2 + 1] << 8);
            }
            else
            {
                sample = data[src] | (data[src] << 8);
                sample -= 32768;
            }

            // expand mono->stereo

            expanded[i * 2] = expanded[i * 2 + 1] = sample;
        }

#ifdef LOW_PASS_FILTER
        // Perform a low-pass filter on the upscaled sound to filter
        // out high-frequency noise from the conversion process.

        {
            float rc, dt, alpha;

            // Low-pass filter for cutoff frequency f:
            //
            // For sampling rate r, dt = 1 / r
            // rc = 1 / 2*pi*f
            // alpha = dt / (rc + dt)

            // Filter to the half sample rate of the original sound effect
            // (maximum frequency, by nyquist)

            dt = 1.0f / mixer_freq;
            rc = 1.0f / (3.14f * samplerate);
            alpha = dt / (rc + dt);

            // Both channels are processed in parallel, hence [i-2]:

            for (i=2; i<expanded_length * 2; ++i)
            {
                expanded[i] = (Sint16) (alpha * expanded[i]
                                      + (1 - alpha) * expanded[i-2]);
            }
        }
#endif /* #ifdef LOW_PASS_FILTER */
    }

    return true;
}

// Load and convert a sound effect
// Returns true if successful

static boolean CacheSFX(sfxinfo_t *sfxinfo)
{
    int lumpnum;
    unsigned int lumplen;
    int samplerate;
    unsigned int bits;
    unsigned int length;
    byte *data;

    // need to load the sound

    lumpnum = sfxinfo->lumpnum;
    data = W_CacheLumpNum(lumpnum, PU_STATIC);
    lumplen = W_LumpLength(lumpnum);

    // [crispy] Check if this is a valid RIFF wav file
    if (lumplen > 44 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WAVEfmt ", 8) == 0)
    {
        // Valid RIFF wav file
        int check;

        // Make sure this is a PCM format file
        // "fmt " chunk size must == 16
        check = data[16] | (data[17] << 8) | (data[18] << 16) | (data[19] << 24);
        if (check != 16)
            return false;

        // Format must == 1 (PCM)
        check = data[20] | (data[21] << 8);
        if (check != 1)
            return false;

        // FIXME: can't handle stereo wavs
        // Number of channels must == 1
        check = data[22] | (data[23] << 8);
        if (check != 1)
            return false;

        samplerate = data[24] | (data[25] << 8) | (data[26] << 16) | (data[27] << 24);
        length = data[40] | (data[41] << 8) | (data[42] << 16) | (data[43] << 24);

        if (length > lumplen - 44)
            length = lumplen - 44;

        bits = data[34] | (data[35] << 8);

        // Reject non 8 or 16 bit
        if (bits != 16 && bits != 8)
            return false;

        data += 44 - 8;
    }
    // Check the header, and ensure this is a valid sound
    else if (lumplen >= 8 && data[0] == 0x03 && data[1] == 00)
    {
        // Valid DOOM sound

        // 16 bit sample rate field, 32 bit length field
        samplerate = (data[3] << 8) | data[2];
        length = (data[7] << 24) | (data[6] << 16) | (data[5] << 8) | data[4];

        // If the header specifies that the length of the sound is greater than
        // the length of the lump itself, this is an invalid sound lump

        // We also discard sound lumps that are less than 49 samples long,
        // as this is how DMX behaves - although the actual cut-off length
        // seems to vary slightly depending on the sample rate.  This needs
        // further investigation to better understand the correct
        // behavior.

        if (length > lumplen - 8 || length <= 48)
        {
            return false;
        }

        // All Doom sounds are 8-bit
        bits = 8;

        // The DMX sound library seems to skip the first 16 and last 16
        // bytes of the lump - reason unknown.

        data += 16;
        length -= 32;
    }
    else
    {
        // Invalid sound
        return false;
    }

    // Sample rate conversion

    if (!ExpandSoundData(sfxinfo, data + 8, samplerate, bits, length))
    {
        return false;
    }

#ifdef DEBUG_DUMP_WAVS
    {
        char filename[16];
        allocated_sound_t * snd;

        M_snprintf(filename, sizeof(filename), "%s.wav",
                   DEH_String(sfxinfo->name));
        snd = GetAllocatedSoundBySfxInfoAndPitch(sfxinfo, NORM_PITCH);
        WriteWAV(filename, snd->chunk.abuf, snd->chunk.alen,mixer_freq);
    }
#endif

    // don't need the original lump any more
  
    W_ReleaseLumpNum(lumpnum);

    return true;
}

static void GetSfxLumpName(sfxinfo_t *sfx, char *buf, size_t buf_len)
{
    // Linked sfx lumps? Get the lump number for the sound linked to.

    if (sfx->link != NULL)
    {
        sfx = sfx->link;
    }

    // Doom adds a DS* prefix to sound lumps; Heretic and Hexen don't
    // do this.

    if (use_sfx_prefix)
    {
        M_snprintf(buf, buf_len, "ds%s", DEH_String(sfx->name));
    }
    else
    {
        M_StringCopy(buf, DEH_String(sfx->name), buf_len);
    }
}

// Preload all the sound effects - stops nasty ingame freezes

static void I_SDL_PrecacheSounds(sfxinfo_t *sounds, int num_sounds)
{
    char namebuf[9];
    int i;

    printf("I_SDL_PrecacheSounds: Precaching all sound effects..");

    for (i=0; i<num_sounds; ++i)
    {
        if ((i % 6) == 0)
        {
            printf(".");
            fflush(stdout);
        }

        GetSfxLumpName(&sounds[i], namebuf, sizeof(namebuf));

        sounds[i].lumpnum = W_CheckNumForNameWithData(namebuf);

        if (sounds[i].lumpnum != -1)
        {
            CacheSFX(&sounds[i]);
        }
    }

    printf("\n");
}

// Load a SFX chunk into memory and ensure that it is locked.

static boolean LockSound(sfxinfo_t *sfxinfo)
{
    // If the sound isn't loaded, load it now
    if (GetAllocatedSoundBySfxInfoAndPitch(sfxinfo, NORM_PITCH) == NULL)
    {
        if (!CacheSFX(sfxinfo))
        {
            return false;
        }
    }

    LockAllocatedSound(GetAllocatedSoundBySfxInfoAndPitch(sfxinfo, NORM_PITCH));

    return true;
}

//
// Retrieve the raw data lump index
//  for a given SFX name.
//

static int I_SDL_GetSfxLumpNum(sfxinfo_t *sfx)
{
    char namebuf[9];

    GetSfxLumpName(sfx, namebuf, sizeof(namebuf));

     // [crispy] make missing sounds non-fatal
    return W_CheckNumForNameWithData(namebuf);
}

// [Daniel DOOM] HRTF: a spherical-head model (C. P. Brown and R. O.
// Duda, "A structural model for binaural sound synthesis", IEEE Trans.
// Speech and Audio Processing 6(5), 1998) run on each sound effect's
// channel: per ear, the delay round the head, the head's shadow (a
// one-pole/one-zero filter) and the pinna's echoes, which tell front from
// back and up from down.  No measured HRIR set, so nothing to license.

#define HRTF_BUF 1024
#define HRTF_ECHOES 5

typedef struct
{
    float buf[HRTF_BUF];
    int pos;
    boolean fresh;
    float delay[2], echo[2][HRTF_ECHOES];   // in samples, as last used
    float x1[2], y1[2];                     // head-shadow filter state
} hrtf_t;

static hrtf_t hrtf_state[NUM_CHANNELS];

static const float pinna_rho[HRTF_ECHOES] = { 0.5f, -1.0f, 0.5f, -0.25f, 0.25f };
static const float pinna_a[HRTF_ECHOES] = { 1, 5, 5, 5, 5 };
static const float pinna_b[HRTF_ECHOES] = { 2, 4, 7, 11, 13 };
static const float pinna_d[HRTF_ECHOES] = { 1, 0.5f, 0.5f, 0.5f, 0.5f };

#define HEAD_RADIUS 0.0875f
#define SPEED_OF_SOUND 343.0f
#define PI_F 3.14159265f

// For ear E (0 left, 1 right): its delay and echo delays in samples, and
// its head-shadow filter coefficients.
static void HrtfEar(int ear, float az, float el, float *delay,
                    float *echo, float *b0, float *b1, float *a1)
{
    const float rad = PI_F / 180.0f;
    const float fs = (float) mixer_freq;
    // direction: x to the right, y ahead, z up
    const float x = sinf(az * rad) * cosf(el * rad);
    // angle between the source and this ear's axis
    const float theta = acosf(ear ? x : -x);
    const float alpha = 1.05f + 0.95f * cosf(theta * (180.0f / 150.0f));
    const float beta = 2.0f * SPEED_OF_SOUND / HEAD_RADIUS;
    const float k = 2.0f * fs;
    const float a0 = k + beta;
    // the ear's azimuth, from straight ahead, mirrored for the left
    const float earaz = (ear ? az : -az) * rad;
    const float elc = el < -45.0f ? -45.0f : el;
    float t;
    int i;

    t = theta < PI_F / 2 ? -cosf(theta) : theta - PI_F / 2;
    *delay = (HEAD_RADIUS / SPEED_OF_SOUND) * (1.0f + t) * fs;
    for (i = 0; i < HRTF_ECHOES; i++)
    {
        const float tau = pinna_a[i] * cosf(earaz / 2.0f)
                        * sinf(pinna_d[i] * (90.0f - elc) * rad)
                        + pinna_b[i];

        // the paper's delays are samples at 44.1 kHz
        echo[i] = fabsf(tau) * fs / 44100.0f;
    }
    *b0 = (alpha * k + beta) / a0;
    *b1 = (beta - alpha * k) / a0;
    *a1 = (beta - k) / a0;
}

static float HrtfTap(const hrtf_t *h, float back)
{
    const float at = (float) h->pos - back;
    const int i = (int) floorf(at);
    const float f = at - (float) i;
    const float s0 = h->buf[i & (HRTF_BUF - 1)];
    const float s1 = h->buf[(i + 1) & (HRTF_BUF - 1)];

    return s0 + (s1 - s0) * f;
}

static void HrtfEffect(int chan, void *stream, int len, void *udata)
{
    hrtf_t *const h = udata;
    Sint16 *const q = stream;
    const int frames = len / (2 * (int) sizeof(Sint16));
    float delay[2], echo[2][HRTF_ECHOES], b0[2], b1[2], a1[2];
    int n, ear, i;

    if (!snd_hrtf || !snd_direction[chan].directional || mixer_channels != 2
     || mixer_format != AUDIO_S16SYS || frames <= 0)
    {
        h->fresh = true;
        return;
    }
    for (ear = 0; ear < 2; ear++)
    {
        HrtfEar(ear, snd_direction[chan].azimuth, snd_direction[chan].elevation,
                &delay[ear], echo[ear], &b0[ear], &b1[ear], &a1[ear]);
    }
    if (h->fresh)
    {
        memset(h->buf, 0, sizeof(h->buf));
        memset(h->x1, 0, sizeof(h->x1));
        memset(h->y1, 0, sizeof(h->y1));
        memcpy(h->delay, delay, sizeof(delay));
        memcpy(h->echo, echo, sizeof(echo));
        h->fresh = false;
    }
    for (n = 0; n < frames; n++)
    {
        // move the delays smoothly over the block (no clicks)
        const float t = (float) (n + 1) / (float) frames;

        h->buf[h->pos & (HRTF_BUF - 1)] = 0.5f * ((float) q[2 * n] + (float) q[2 * n + 1]);
        for (ear = 0; ear < 2; ear++)
        {
            const float d = h->delay[ear] + (delay[ear] - h->delay[ear]) * t;
            float s = HrtfTap(h, d), y;

            for (i = 0; i < HRTF_ECHOES; i++)
            {
                const float e = h->echo[ear][i] + (echo[ear][i] - h->echo[ear][i]) * t;

                // the echoes at half the paper's strength: the full set
                // colours the sound a lot through game headphones
                s += 0.5f * pinna_rho[i] * HrtfTap(h, d + e);
            }
            y = b0[ear] * s + b1[ear] * h->x1[ear] - a1[ear] * h->y1[ear];
            h->x1[ear] = s;
            h->y1[ear] = y;
            // about as loud as plain panning (the shadow filter lifts the
            // highs up to 2x on the near ear)
            y *= 0.85f;
            q[2 * n + ear] = (Sint16) (y > 32767.0f ? 32767 : y < -32768.0f ? -32768 : (int) y);
        }
        h->pos = (h->pos + 1) & (HRTF_BUF - 1);
    }
    memcpy(h->delay, delay, sizeof(delay));
    memcpy(h->echo, echo, sizeof(echo));
}

static void I_SDL_UpdateSoundParams(int handle, int vol, int sep)
{
    int left, right;

    if (!sound_initialized || handle < 0 || handle >= NUM_CHANNELS)
    {
        return;
    }

    // HRTF places the sound itself: the panning is only its volume
    if (snd_hrtf && snd_direction[handle].directional)
    {
        sep = 127;
    }

    left = ((254 - sep) * vol) / 127;
    right = ((sep) * vol) / 127;

    if (left < 0) left = 0;
    else if ( left > 255) left = 255;
    if (right < 0) right = 0;
    else if (right > 255) right = 255;

    Mix_SetPanning(handle, left, right);
}

//
// Starting a sound means adding it
//  to the current list of active sounds
//  in the internal channels.
// As the SFX info struct contains
//  e.g. a pointer to the raw data,
//  it is ignored.
// As our sound handling does not handle
//  priority, it is ignored.
// Pitching (that is, increased speed of playback)
//  is set, but currently not used by mixing.
//

static int I_SDL_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep, int pitch)
{
    allocated_sound_t *snd;

    if (!sound_initialized || channel < 0 || channel >= NUM_CHANNELS)
    {
        return -1;
    }

    // Release a sound effect if there is already one playing
    // on this channel

    ReleaseSoundOnChannel(channel);

    // Get the sound data

    if (!LockSound(sfxinfo))
    {
        return -1;
    }

    snd = GetAllocatedSoundBySfxInfoAndPitch(sfxinfo, pitch);

    if (snd == NULL)
    {
        allocated_sound_t *newsnd;
        // fetch the base sound effect, un-pitch-shifted
        snd = GetAllocatedSoundBySfxInfoAndPitch(sfxinfo, NORM_PITCH);

        if (snd == NULL)
        {
            return -1;
        }

        if (snd_pitchshift)
        {
            newsnd = PitchShift(snd, pitch);

            if (newsnd)
            {
                LockAllocatedSound(newsnd);
                UnlockAllocatedSound(snd);
                snd = newsnd;
            }
        }
    }
    else
    {
        LockAllocatedSound(snd);
    }

    // play sound

    if (Mix_PlayChannel(channel, &snd->chunk, 0) < 0)
    {
        if (diag_sounds_failed++ < 3)
        {
            printf("I_SDL_StartSound: %s\n", Mix_GetError());
        }
    }
    else
    {
        ++diag_sounds_started;
    }
    diag_last_vol = vol;
    diag_last_sep = sep;

    channels_playing[channel] = snd;

    // HRTF (effects end with the sound, so it is registered every time)
    hrtf_state[channel].fresh = true;
    Mix_RegisterEffect(channel, HrtfEffect, NULL, &hrtf_state[channel]);

    // set separation, etc.

    I_SDL_UpdateSoundParams(channel, vol, sep);

    return channel;
}

static void I_SDL_StopSound(int handle)
{
    if (!sound_initialized || handle < 0 || handle >= NUM_CHANNELS)
    {
        return;
    }

    // Sound data is no longer needed; release the
    // sound data being used for this channel

    ReleaseSoundOnChannel(handle);
}


static boolean I_SDL_SoundIsPlaying(int handle)
{
    if (!sound_initialized || handle < 0 || handle >= NUM_CHANNELS)
    {
        return false;
    }

    return Mix_Playing(handle);
}

//
// Periodically called to update the sound system
//

static void I_SDL_UpdateSound(void)
{
    int i;

    DiagReport();

    // Check all channels to see if a sound has finished

    for (i=0; i<NUM_CHANNELS; ++i)
    {
        if (channels_playing[i] && !I_SDL_SoundIsPlaying(i))
        {
            // Sound has finished playing on this channel,
            // but sound data has not been released to cache

            ReleaseSoundOnChannel(i);
        }
    }
}

static void I_SDL_ShutdownSound(void)
{
    if (!sound_initialized)
    {
        return;
    }

    // Daniel DOOM: the cached sounds are converted to this mixer's rate;
    // drop them so a restart at another rate converts them again.
    Mix_HaltChannel(-1);
    {
        int i;

        for (i = 0; i < NUM_CHANNELS; ++i)
        {
            channels_playing[i] = NULL;
        }
    }
    while (allocated_sounds_head != NULL)
    {
        FreeAllocatedSound(allocated_sounds_head);
    }

    Mix_CloseAudio();
    SDL_QuitSubSystem(SDL_INIT_AUDIO);

    sound_initialized = false;
}

// Calculate slice size, based on snd_maxslicetime_ms.
// The result must be a power of two.

static int GetSliceSize(void)
{
    int limit;
    int n;

    limit = (snd_samplerate * snd_maxslicetime_ms) / 1000;

    // Try all powers of two, not exceeding the limit.

    for (n=0;; ++n)
    {
        // 2^n <= limit < 2^n+1 ?

        if ((1 << (n + 1)) > limit)
        {
            return (1 << n);
        }
    }

    // Should never happen?

    return 1024;
}

// Daniel DOOM: open SDL_mixer at exactly snd_samplerate on the chosen
// output device.  No frequency change is allowed: the device runs at
// whatever rate and sample format Windows has set it to (48 kHz/24-bit,
// 96 kHz/32-bit float...) and SDL converts to it, so sound effects, the
// music synths and the mixer always agree on one rate.  A named device
// that has gone away falls back to the system default.

boolean I_OpenMixer(int chunksize)
{
    const char *device = snd_outputdevice != NULL && *snd_outputdevice
                       ? snd_outputdevice : NULL;

    if (Mix_OpenAudioDevice(snd_samplerate, AUDIO_S16SYS, 2, chunksize,
                            device, 0) == 0)
    {
        return true;
    }
    if (device != NULL)
    {
        fprintf(stderr, "I_OpenMixer: output device \"%s\": %s; "
                "using the system default\n", device, Mix_GetError());
        if (Mix_OpenAudioDevice(snd_samplerate, AUDIO_S16SYS, 2, chunksize,
                                NULL, 0) == 0)
        {
            return true;
        }
    }
    return false;
}

// Daniel DOOM: open the mixer on SDL's preferred audio driver, and if that
// fails try each other driver SDL was built with (on Windows: WASAPI, then
// DirectSound, then waveOut), logging what happened.

static boolean OpenMixerOnDriver(const char *driver)
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0)
    {
        fprintf(stderr, "I_SDL_InitSound: audio driver %s: %s\n",
                driver != NULL ? driver : "(default)", SDL_GetError());
        return false;
    }

    if (!I_OpenMixer(GetSliceSize()))
    {
        fprintf(stderr, "I_SDL_InitSound: SDL_mixer on %s: %s\n",
                SDL_GetCurrentAudioDriver() != NULL
                    ? SDL_GetCurrentAudioDriver() : "(none)",
                Mix_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }

    return true;
}

static boolean OpenMixer(void)
{
    int i, n, p;

    //!
    // @arg <driver>
    //
    // Daniel DOOM: use this SDL audio driver first (on Windows: wasapi,
    // directsound or winmm).
    //
    p = M_CheckParmWithArgs("-audiodriver", 1);
    if (p > 0)
    {
        SDL_SetHintWithPriority(SDL_HINT_AUDIODRIVER, myargv[p + 1],
                                SDL_HINT_OVERRIDE);
        printf("I_SDL_InitSound: -audiodriver %s\n", myargv[p + 1]);
    }

    else if (snd_audiodriver != NULL && *snd_audiodriver)
    {
        SDL_SetHintWithPriority(SDL_HINT_AUDIODRIVER, snd_audiodriver,
                                SDL_HINT_OVERRIDE);
    }
    else
    {
        SDL_ResetHint(SDL_HINT_AUDIODRIVER);
    }

    if (OpenMixerOnDriver(NULL))
    {
        return true;
    }

    n = SDL_GetNumAudioDrivers();
    for (i = 0; i < n; i++)
    {
        const char *driver = SDL_GetAudioDriver(i);

        if (!strcmp(driver, "dummy") || !strcmp(driver, "disk"))
        {
            continue;
        }
        // OVERRIDE so this also beats an SDL_AUDIODRIVER variable.
        SDL_SetHintWithPriority(SDL_HINT_AUDIODRIVER, driver,
                                SDL_HINT_OVERRIDE);
        if (OpenMixerOnDriver(driver))
        {
            return true;
        }
    }

    fprintf(stderr, "I_SDL_InitSound: no audio driver worked; "
                    "sound effects are off.\n");
    return false;
}

static boolean I_SDL_InitSound(GameMission_t mission)
{
    int i;

    use_sfx_prefix = (mission == doom || mission == strife);

    // No sounds yet
    for (i=0; i<NUM_CHANNELS; ++i)
    {
        channels_playing[i] = NULL;
    }

    if (!OpenMixer())
    {
        return false;
    }

    ExpandSoundData = ExpandSoundData_SDL;

    Mix_QuerySpec(&mixer_freq, &mixer_format, &mixer_channels);
    printf("I_SDL_InitSound: %s, %i Hz, %i channels, SDL_mixer %i.%i.%i\n",
           SDL_GetCurrentAudioDriver(), mixer_freq, mixer_channels,
           Mix_Linked_Version()->major, Mix_Linked_Version()->minor,
           Mix_Linked_Version()->patch);
    {
        SDL_version v;

        SDL_GetVersion(&v);
        printf("I_SDL_InitSound: mixer format 0x%x, SDL %d.%d.%d\n",
               mixer_format, v.major, v.minor, v.patch);
    }
    DiagLogDevices();
    printf("I_SDL_InitSound: output %s, buffer %d samples\n",
           snd_outputdevice != NULL && *snd_outputdevice ? snd_outputdevice
                                                         : "system default",
           GetSliceSize());
    diag_start_ticks = SDL_GetTicks();
    Mix_SetPostMix(DiagPostMix, NULL);

#ifdef HAVE_LIBSAMPLERATE
    if (use_libsamplerate != 0)
    {
        if (SRC_ConversionMode() < 0)
        {
            I_Error("I_SDL_InitSound: Invalid value for use_libsamplerate: %i",
                    use_libsamplerate);
        }

        ExpandSoundData = ExpandSoundData_SRC;
    }
#else
    if (use_libsamplerate != 0)
    {
        fprintf(stderr, "I_SDL_InitSound: use_libsamplerate=%i, but "
                        "libsamplerate support not compiled in.\n",
                        use_libsamplerate);
    }
#endif

    Mix_AllocateChannels(NUM_CHANNELS);

    SDL_PauseAudio(0);

    sound_initialized = true;

    return true;
}

static const snddevice_t sound_sdl_devices[] =
{
    SNDDEVICE_SB,
    SNDDEVICE_PAS,
    SNDDEVICE_GUS,
    SNDDEVICE_WAVEBLASTER,
    SNDDEVICE_SOUNDCANVAS,
    SNDDEVICE_AWE32,
};

const sound_module_t sound_sdl_module =
{
    sound_sdl_devices,
    arrlen(sound_sdl_devices),
    I_SDL_InitSound,
    I_SDL_ShutdownSound,
    I_SDL_GetSfxLumpNum,
    I_SDL_UpdateSound,
    I_SDL_UpdateSoundParams,
    I_SDL_StartSound,
    I_SDL_StopSound,
    I_SDL_SoundIsPlaying,
    I_SDL_PrecacheSounds,
};


#endif // DISABLE_SDL2MIXER
