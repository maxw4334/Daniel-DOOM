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
//   A CD-audio lump starts "PSXCDTRK", then the disc track to play and
//   the one to loop after it (0: the same one), 16-bit each.  The audio
//   is streamed from the disc's own track files, found from its cue
//   sheet (or "(Track N).bin" names) as given with -psx.
//

#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#ifndef DISABLE_SDL2MIXER
#include "SDL_mixer.h"
#endif

#include <sys/stat.h>
#ifdef _WIN32
#include "../win32/win_opendir.h" // the opendir the Windows build links
#else
#include <dirent.h>
#endif

#include "doomtype.h"
#include "i_psxsnd.h"
#include "i_sound.h"
#include "m_misc.h"

// The disc's audio tracks: file, and the byte range of the audio in it.
typedef struct
{
    char *file;
    long start, end;
} cdtrack_t;

#define MAX_CDTRACKS 100
#define CD_FRAME 2352
static cdtrack_t cdtracks[MAX_CDTRACKS];

static long CD_MSF(const char *s)
{
    int m = 0, sec = 0, f = 0;

    if (sscanf(s, "%d:%d:%d", &m, &sec, &f) != 3)
    {
        return -1;
    }
    return ((long) m * 60 * 75 + sec * 75 + f) * CD_FRAME;
}

static long CD_FileSize(const char *path)
{
    FILE *f = M_fopen(path, "rb");
    long len;

    if (f == NULL)
    {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fclose(f);
    return len;
}

static boolean CD_ReadCue(const char *cue)
{
    FILE *f = M_fopen(cue, "r");
    char line[512], *dir, *file = NULL;
    int track = 0, found = 0, i;
    boolean audio = false;

    if (f == NULL)
    {
        return false;
    }
    dir = M_DirName(cue);
    while (fgets(line, sizeof(line), f) != NULL)
    {
        char *p = line;

        while (*p == ' ' || *p == '\t')
        {
            p++;
        }
        if (!strncasecmp(p, "FILE ", 5))
        {
            char *q = strchr(p, '"'), *e;

            if (q == NULL || (e = strchr(q + 1, '"')) == NULL)
            {
                continue;
            }
            *e = '\0';
            free(file);
            file = M_StringJoin(dir, DIR_SEPARATOR_S, q + 1, NULL);
            if (!M_FileExists(file))
            {
                // the web build stores names with '_' for spaces
                char *u = file + strlen(dir) + 1;

                for (; *u != '\0'; u++)
                {
                    if (*u == ' ')
                    {
                        *u = '_';
                    }
                }
            }
            track = 0;
        }
        else if (!strncasecmp(p, "TRACK ", 6))
        {
            track = atoi(p + 6);
            audio = strstr(p, "AUDIO") != NULL;
        }
        else if (!strncasecmp(p, "INDEX ", 6) && file != NULL && track > 0
              && track < MAX_CDTRACKS)
        {
            int idx = atoi(p + 6);
            char *t = strchr(p + 6, ' ');
            long pos = t != NULL ? CD_MSF(t + 1) : -1;

            if (pos < 0)
            {
                continue;
            }
            // a track ends where the next in the same file begins
            for (i = 1; i < MAX_CDTRACKS; i++)
            {
                if (i != track && cdtracks[i].file != NULL
                 && !strcmp(cdtracks[i].file, file)
                 && cdtracks[i].end < 0 && cdtracks[i].start < pos)
                {
                    cdtracks[i].end = pos;
                }
            }
            if (idx == 1 && audio)
            {
                free(cdtracks[track].file);
                cdtracks[track].file = M_StringDuplicate(file);
                cdtracks[track].start = pos;
                cdtracks[track].end = -1;
                found++;
            }
        }
    }
    fclose(f);
    free(file);
    free(dir);
    for (i = 1; i < MAX_CDTRACKS; i++)
    {
        if (cdtracks[i].file != NULL && cdtracks[i].end < 0)
        {
            cdtracks[i].end = CD_FileSize(cdtracks[i].file);
        }
    }
    return found > 0;
}

void I_PSX_SetCDSource(const char *path)
{
    char *cue = NULL;
    const char *ext;
    int i;

    for (i = 0; i < MAX_CDTRACKS; i++)
    {
        free(cdtracks[i].file);
        cdtracks[i].file = NULL;
    }
    if (path == NULL)
    {
        return;
    }
    // A folder: its cue sheet, or the one in its "disc" folder
    {
        struct stat st;

        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
        {
            static const char *sub[] = { "", "disc" };

            for (i = 0; i < 2 && !I_PSX_CDAvailable(2); i++)
            {
                char *dir = sub[i][0] ? M_StringJoin(path, DIR_SEPARATOR_S, sub[i], NULL)
                                      : M_StringDuplicate(path);
                DIR *d = opendir(dir);
                struct dirent *e;

                while (d != NULL && (e = readdir(d)) != NULL)
                {
                    const char *x = strrchr(e->d_name, '.');

                    if (x != NULL && !strcasecmp(x, ".cue"))
                    {
                        cue = M_StringJoin(dir, DIR_SEPARATOR_S, e->d_name, NULL);
                        CD_ReadCue(cue);
                        free(cue);
                        break;
                    }
                }
                if (d != NULL)
                {
                    closedir(d);
                }
                free(dir);
            }
            return;
        }
    }
    if ((ext = strrchr(path, '.')) == NULL)
    {
        return;
    }
    if (!strcasecmp(ext, ".cue"))
    {
        CD_ReadCue(path);
        return;
    }
    if (strcasecmp(ext, ".bin") && strcasecmp(ext, ".img"))
    {
        return;
    }
    // A cue sheet of the same name comes first.
    cue = M_StringDuplicate(path);
    M_StringCopy(cue + (ext - path), ".cue", 5);
    if (M_FileExists(cue) && CD_ReadCue(cue))
    {
        free(cue);
        return;
    }
    free(cue);

    // "Name (Track 1).bin" (or "Name_(Track_1).bin" as the web build
    // stores it): the cue sheet is "Name.cue"; without it the other
    // tracks are "(Track N).bin", each with two seconds of pregap.
    {
        const char *base = strrchr(path, DIR_SEPARATOR);
        const char *t, *digits, *end;
        char *prefix;

        base = base != NULL ? base + 1 : path;
        t = NULL;
        for (digits = base; (digits = M_StrCaseStr(digits, "track")) != NULL;
             digits += 5)
        {
            t = digits;
        }
        if (t == NULL)
        {
            return;
        }
        digits = t + 5;
        while (*digits == ' ' || *digits == '_')
        {
            digits++;
        }
        for (end = digits; *end >= '0' && *end <= '9'; end++);
        if (end == digits || atoi(digits) != 1)
        {
            return;
        }

        // the cue sheet: the name up to "(Track"
        {
            const char *c = t;

            if (c > base && c[-1] == '(')
            {
                c--;
            }
            while (c > base && (c[-1] == ' ' || c[-1] == '_'))
            {
                c--;
            }
            prefix = M_StringDuplicate(path);
            prefix[c - path] = '\0';
            cue = M_StringJoin(prefix, ".cue", NULL);
            free(prefix);
            if (M_FileExists(cue) && CD_ReadCue(cue))
            {
                free(cue);
                return;
            }
            free(cue);
        }

        prefix = M_StringDuplicate(path);
        prefix[digits - path] = '\0';
        for (i = 2; i < MAX_CDTRACKS; i++)
        {
            char num[8];
            char *file;
            long len;

            M_snprintf(num, sizeof(num), "%d", i);
            file = M_StringJoin(prefix, num, end, NULL);
            len = CD_FileSize(file);
            if (len <= 150 * CD_FRAME)
            {
                free(file);
                M_snprintf(num, sizeof(num), "%02d", i);
                file = M_StringJoin(prefix, num, end, NULL);
                len = CD_FileSize(file);
            }
            if (len <= 150 * CD_FRAME)
            {
                free(file);
                break;
            }
            cdtracks[i].file = file;
            cdtracks[i].start = 150 * CD_FRAME;
            cdtracks[i].end = len;
        }
        free(prefix);
    }
}

boolean I_PSX_CDAvailable(int track)
{
    return track > 0 && track < MAX_CDTRACKS && cdtracks[track].file != NULL
        && cdtracks[track].end > cdtracks[track].start;
}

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

static boolean IsCDSong(const byte *data, int len)
{
    return len >= 12 && !memcmp(data, "PSXCDTRK", 8);
}

boolean I_PSX_IsSong(const byte *data, int len)
{
    return (len > 12 && !memcmp(data, "PSXMUSIC", 8)) || IsCDSong(data, len);
}

// CD audio streaming: 44.1 kHz stereo, read a block at a time.
#define CD_BUFFRAMES 4096
static FILE *cd_file;
static int cd_track, cd_next;
static long cd_frames, cd_buf_first, cd_buf_count;
static uint64_t cd_pos;   // 32.32 fixed point, in disc frames of 4 bytes
static int16_t cd_buf[CD_BUFFRAMES * 2];
static boolean cd_mode;

static boolean CD_Open(int track)
{
    if (cd_file != NULL)
    {
        fclose(cd_file);
        cd_file = NULL;
    }
    if (!I_PSX_CDAvailable(track)
     || (cd_file = M_fopen(cdtracks[track].file, "rb")) == NULL)
    {
        return false;
    }
    cd_track = track;
    cd_frames = (cdtracks[track].end - cdtracks[track].start) / 4;
    cd_pos = 0;
    cd_buf_first = 0;
    cd_buf_count = 0;
    return true;
}

static const int16_t *CD_Frame(long idx)
{
    if (idx >= cd_frames || cd_file == NULL)
    {
        return NULL;
    }
    if (idx < cd_buf_first || idx >= cd_buf_first + cd_buf_count)
    {
        long n = cd_frames - idx;
        int i;

        if (n > CD_BUFFRAMES)
        {
            n = CD_BUFFRAMES;
        }
        if (fseek(cd_file, cdtracks[cd_track].start + idx * 4, SEEK_SET) != 0)
        {
            return NULL;
        }
        n = (long) fread(cd_buf, 4, n, cd_file);
        if (n <= 0)
        {
            return NULL;
        }
        // CD audio is little-endian
        for (i = 0; i < n * 2; i++)
        {
            const byte *b = (const byte *) &cd_buf[i];

            cd_buf[i] = (int16_t) (b[0] | (b[1] << 8));
        }
        cd_buf_first = idx;
        cd_buf_count = n;
    }
    return &cd_buf[(idx - cd_buf_first) * 2];
}

// The next stereo frame at the mixer's rate; false at the track's end.
static boolean CD_Next(int *l, int *r, uint64_t step)
{
    for (;;)
    {
        const long idx = (long) (cd_pos >> 32);
        const int16_t *a = CD_Frame(idx), *b;
        int frac;

        if (a == NULL)
        {
            // the track is over: go on with the one that follows, if any
            if (cd_next == 0 || !CD_Open(cd_next))
            {
                return false;
            }
            continue;
        }
        frac = (int) ((cd_pos >> 16) & 0xffff);
        *l = a[0];
        *r = a[1];
        b = CD_Frame(idx + 1);
        if (b != NULL && frac != 0)
        {
            *l += ((b[0] - *l) * frac) >> 16;
            *r += ((b[1] - *r) * frac) >> 16;
        }
        // CD_Frame(idx + 1) may have refilled the buffer; a is stale now
        cd_pos += step;
        return true;
    }
}

static void PSX_Callback(void *udata, Uint8 *stream, int len)
{
    int16_t *out = (int16_t *) stream;
    const int frames = len / 4;
    int i;

    SDL_LockMutex(lock);
    if (cd_mode && playing && !paused)
    {
        const uint64_t step = ((uint64_t) 44100 << 32) / mixer_freq;

        for (i = 0; i < frames; i++)
        {
            int l, r;

            if (!CD_Next(&l, &r, step))
            {
                playing = false;
                memset(out + i * 2, 0, (frames - i) * 4);
                break;
            }
            l = l * volume / 127;
            r = r * volume / 127;
            out[i * 2] = (int16_t) l;
            out[i * 2 + 1] = (int16_t) r;
        }
        SDL_UnlockMutex(lock);
        return;
    }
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

    if (handle == NULL || !I_PSX_InitMusic()
     || !Mix_QuerySpec(&freq, &format, &channels))
    {
        return;
    }

    if (IsCDSong(reg_data, reg_len))
    {
        const int track = reg_data[8] | (reg_data[9] << 8);
        const int next = reg_data[10] | (reg_data[11] << 8);

        SDL_LockMutex(lock);
        mixer_freq = freq;
        cd_mode = CD_Open(track);
        cd_next = next != 0 ? next : looping ? track : 0;
        playing = cd_mode;
        paused = false;
        SDL_UnlockMutex(lock);
        if (playing && !hooked)
        {
            Mix_HookMusic(PSX_Callback, NULL);
            hooked = true;
        }
        return;
    }
    if (module == NULL)
    {
        return;
    }

    SDL_LockMutex(lock);
    cd_mode = false;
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
    if (cd_mode)
    {
        cd_mode = false;
        if (cd_file != NULL)
        {
            fclose(cd_file);
            cd_file = NULL;
        }
    }
    else
    {
        PSXSND_Stop(module);
    }
    SDL_UnlockMutex(lock);
}

static boolean I_PSX_MusicIsPlaying(void)
{
    return playing;
}

boolean I_PSX_CDPlaying(void)
{
    return cd_mode && playing;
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
boolean I_PSX_CDPlaying(void) { return false; }

#endif // DISABLE_SDL2MIXER
