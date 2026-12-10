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
//   [Daniel DOOM] PlayStation Doom sound: the WESS module (DOOMSND.WMD)
//   sequences played on a software model of the PlayStation's SPU.
//
//   The module format, the sequencer's commands and timing, and how the
//   PlayStation driver turns notes into SPU voices follow PsyDoom by
//   Darragh Coy (GPLv3), https://github.com/BodbDearg/PsyDoom.  The SPU's
//   ADPCM decoding and envelopes follow the hardware as documented in
//   Martin Korth's psx-spx.  Reverb is an approximation.
//

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "i_psxsnd.h"

#define OUT_RATE_SFX 44100
#define NUM_VOICES 24
#define MAX_TRACKS 32
#define LOC_STACK 8
#define TICKS_PER_SEC 120
#define SECTOR 2048

enum
{
    CMD_PATCHCHG = 7, CMD_PATCHMOD, CMD_PITCHMOD, CMD_ZEROMOD, CMD_MODUMOD,
    CMD_VOLUMEMOD, CMD_PANMOD, CMD_PEDALMOD, CMD_REVERBMOD, CMD_CHORUSMOD,
    CMD_NOTEON, CMD_NOTEOFF, CMD_STATUSMARK, CMD_GATEJUMP, CMD_ITERJUMP,
    CMD_RESETGATES, CMD_RESETITERS, CMD_WRITEITERBOX, CMD_SEQTEMPO,
    CMD_SEQGOSUB, CMD_SEQJUMP, CMD_SEQRET, CMD_SEQEND, CMD_TRKTEMPO,
    CMD_TRKGOSUB, CMD_TRKJUMP, CMD_TRKRET, CMD_TRKEND, CMD_NULLEVENT
};

static const byte cmdlen[36] =
{
    0, 0, 0, 0, 0, 0, 0, 3, 2, 3, 2, 2, 2, 2, 2, 2, 2, 3, 2,
    4, 5, 5, 2, 2, 3, 3, 3, 3, 1, 1, 3, 3, 3, 1, 1, 1
};

enum { CLASS_SFX, CLASS_MUSIC, CLASS_DRUMS, CLASS_SFXDRUMS };

typedef struct
{
    int priority, volume, pan, base_note, base_frac, note_min, note_max;
    int step_down, step_up, sample, adsr1, adsr2;
} pvoice_t;

typedef struct
{
    int size;
    int16_t *pcm;       // decoded; NULL until an LCD holds it
    int len, loopstart;
    boolean loops;
} psample_t;

typedef struct
{
    int driver, max_voices, priority, sound_class, reverb, patch, pitch;
    int volume, pan, ppq, qpm, num_labels;
    const byte *labels;
    const byte *cmds;
    int cmdsize;
} ptrack_t;

typedef struct
{
    int ntracks;
    ptrack_t *tracks;
} pseq_t;

typedef struct
{
    boolean active, stopped, off, looped, skip;
    int seq, sound_class, priority, reverb, patch, volume, pan, pitch;
    int ppq, qpm, nvoices;
    uint32_t ppi_frac, delta_frac, delta, abstime, next;
    const ptrack_t *def;
    const byte *cur;
    const byte *stack[LOC_STACK];
    int sp;
} track_t;

enum { ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE, ENV_OFF };

typedef struct
{
    boolean active, release;
    int track, note, volume, priority;
    unsigned age;
    const pvoice_t *pv;
    const psample_t *ps;
    uint64_t pos;       // 32.32 sample position
    int rate;           // SPU pitch: 4096 is the sample's own rate (44100)
    int voll, volr;     // SPU volume, 0x4000 = 1.0
    int env, phase, counter;
    boolean reverb;
} voice_t;

struct psxsnd_s
{
    byte *data;
    int len;
    int npatches, npvoices, nsamples, ndrums;
    int *patch_count, *patch_first;
    pvoice_t *pvoices;
    psample_t *samples;
    int *drum_patch, *drum_note;
    int nseqs;
    pseq_t *seqs;

    track_t tracks[MAX_TRACKS];
    voice_t voices[NUM_VOICES];
    unsigned agecount;
    double tickacc;

    int revmode, revdepth;
    float *revbuf;
    int revlen, revrate;
    int revpos[8], revsize[8];
    float revstore[8];
};

static int RD16(const byte *p) { return p[0] | (p[1] << 8); }
static int32_t RD32(const byte *p)
{
    return (int32_t) ((uint32_t) p[0] | ((uint32_t) p[1] << 8)
                    | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24));
}

// --- Module ---------------------------------------------------------------

psxsnd_t *PSXSND_Load(const byte *wmd, int len)
{
    psxsnd_t *s;
    const byte *p, *end;
    int ngroups, g, i, t;

    if (len < 16 || memcmp(wmd, "SPSX", 4) || RD32(wmd + 4) != 1)
    {
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    s->data = malloc(len);
    memcpy(s->data, wmd, len);
    s->len = len;
    p = s->data;
    end = p + len;

    s->nseqs = RD16(p + 8);
    ngroups = p[10];
    p += 16;

    for (g = 0; g < ngroups; g++)
    {
        int flags, driver, np, psz, nv, vsz, ns, ssz, nd, dsz, extra;

        if (p + 28 > end)
        {
            goto bad;
        }
        flags = RD32(p);
        driver = p[4];
        np = RD16(p + 8);  psz = RD16(p + 10);
        nv = RD16(p + 12); vsz = RD16(p + 14);
        ns = RD16(p + 16); ssz = RD16(p + 18);
        nd = RD16(p + 20); dsz = RD16(p + 22);
        extra = RD32(p + 24);
        p += 28;
        if (driver == 1 && s->pvoices == NULL)     // the PlayStation driver
        {
            const byte *q = p;

            if (flags & 1)
            {
                s->npatches = np;
                s->patch_count = calloc(np + 1, sizeof(int));
                s->patch_first = calloc(np + 1, sizeof(int));
                for (i = 0; i < np; i++)
                {
                    s->patch_count[i] = RD16(q + i * psz);
                    s->patch_first[i] = RD16(q + i * psz + 2);
                }
                q += np * psz;
            }
            if (flags & 2)
            {
                s->npvoices = nv;
                s->pvoices = calloc(nv + 1, sizeof(pvoice_t));
                for (i = 0; i < nv; i++)
                {
                    const byte *v = q + i * vsz;
                    pvoice_t *pv = &s->pvoices[i];

                    pv->priority = v[0];
                    pv->volume = v[2];
                    pv->pan = v[3];
                    pv->base_note = v[4];
                    pv->base_frac = v[5];
                    pv->note_min = v[6];
                    pv->note_max = v[7];
                    pv->step_down = v[8];
                    pv->step_up = v[9];
                    pv->sample = RD16(v + 10);
                    pv->adsr1 = RD16(v + 12);
                    pv->adsr2 = RD16(v + 14);
                }
                q += nv * vsz;
            }
            if (flags & 4)
            {
                s->nsamples = ns;
                s->samples = calloc(ns + 1, sizeof(psample_t));
                for (i = 0; i < ns; i++)
                {
                    s->samples[i].size = RD32(q + i * ssz + 4);
                }
                q += ns * ssz;
            }
            if (flags & 8)
            {
                s->ndrums = nd;
                s->drum_patch = calloc(nd + 1, sizeof(int));
                s->drum_note = calloc(nd + 1, sizeof(int));
                for (i = 0; i < nd; i++)
                {
                    s->drum_patch[i] = RD16(q + i * dsz);
                    s->drum_note[i] = RD16(q + i * dsz + 2);
                }
            }
        }
        // The file holds every part whatever the flags say.
        p += np * psz + nv * vsz + ns * ssz + nd * dsz + extra;
    }
    if (s->pvoices == NULL || s->patch_count == NULL || s->samples == NULL)
    {
        goto bad;
    }

    s->seqs = calloc(s->nseqs, sizeof(pseq_t));
    for (i = 0; i < s->nseqs; i++)
    {
        pseq_t *sq = &s->seqs[i];
        int n;

        if (p + 4 > end)
        {
            goto bad;
        }
        n = RD16(p);
        p += 4;
        sq->tracks = calloc(n ? n : 1, sizeof(ptrack_t));
        for (t = 0; t < n; t++)
        {
            ptrack_t *tr;

            if (p + 24 > end)
            {
                goto bad;
            }
            tr = &sq->tracks[sq->ntracks];
            tr->driver = p[0];
            tr->max_voices = p[1];
            tr->priority = p[2];
            tr->sound_class = p[4];
            tr->reverb = p[5];
            tr->patch = RD16(p + 6);
            tr->pitch = (int16_t) RD16(p + 8);
            tr->volume = p[10];
            tr->pan = p[11];
            tr->ppq = RD16(p + 14);
            tr->qpm = RD16(p + 16);
            tr->num_labels = RD16(p + 18);
            tr->cmdsize = RD32(p + 20);
            p += 24;
            tr->labels = p;
            p += tr->num_labels * 4;
            tr->cmds = p;
            p += tr->cmdsize;
            if (p > end)
            {
                goto bad;
            }
            // Tracks for the PlayStation driver or for any driver.
            if (tr->driver == 1 || tr->driver == 50)
            {
                sq->ntracks++;
            }
        }
    }
    return s;

bad:
    PSXSND_Free(s);
    return NULL;
}

void PSXSND_Free(psxsnd_t *s)
{
    int i;

    if (s == NULL)
    {
        return;
    }
    if (s->samples)
    {
        for (i = 0; i < s->nsamples; i++)
        {
            free(s->samples[i].pcm);
        }
    }
    if (s->seqs)
    {
        for (i = 0; i < s->nseqs; i++)
        {
            free(s->seqs[i].tracks);
        }
    }
    free(s->seqs);
    free(s->samples);
    free(s->pvoices);
    free(s->patch_count);
    free(s->patch_first);
    free(s->drum_patch);
    free(s->drum_note);
    free(s->revbuf);
    free(s->data);
    free(s);
}

int PSXSND_NumSequences(psxsnd_t *s)
{
    return s ? s->nseqs : 0;
}

// --- SPU ADPCM --------------------------------------------------------------

static void DecodeSample(psample_t *ps, const byte *src, int size)
{
    static const int f0[5] = { 0, 60, 115, 98, 122 };
    static const int f1[5] = { 0, 0, -52, -55, -60 };
    int blocks = size / 16, b, i, old = 0, older = 0, n = 0;

    free(ps->pcm);
    ps->pcm = malloc(sizeof(int16_t) * (blocks * 28 + 1));
    ps->loopstart = 0;
    ps->loops = false;
    for (b = 0; b < blocks; b++)
    {
        const byte *blk = src + b * 16;
        int shift = blk[0] & 15, filter = (blk[0] >> 4) & 7, flags = blk[1];

        if (shift > 12)
        {
            shift = 9;
        }
        if (filter > 4)
        {
            filter = 4;
        }
        if (flags & 4)
        {
            ps->loopstart = n;
        }
        for (i = 0; i < 28; i++)
        {
            int nib = (blk[2 + i / 2] >> ((i & 1) * 4)) & 15;
            int smp = (int16_t) (nib << 12) >> shift;

            smp += (old * f0[filter] + older * f1[filter] + 32) >> 6;
            smp = smp < -32768 ? -32768 : smp > 32767 ? 32767 : smp;
            ps->pcm[n++] = (int16_t) smp;
            older = old;
            old = smp;
        }
        if (flags & 1)
        {
            ps->loops = (flags & 2) != 0;
            break;
        }
    }
    ps->len = n;
    if (ps->loopstart >= n)
    {
        ps->loopstart = 0;
    }
}

void PSXSND_AddLCD(psxsnd_t *s, const byte *lcd, int len)
{
    int count, i, pos = SECTOR;

    if (s == NULL || len < SECTOR)
    {
        return;
    }
    count = RD16(lcd);
    for (i = 0; i < count && 2 + 2 * (i + 1) <= SECTOR; i++)
    {
        int idx = RD16(lcd + 2 + 2 * i), size;

        if (idx >= s->nsamples)
        {
            break;
        }
        size = s->samples[idx].size;
        if (pos + size > len)
        {
            break;
        }
        DecodeSample(&s->samples[idx], lcd + pos, size);
        pos += size;
    }
}

// --- Voices -----------------------------------------------------------------

static int Note2Rate(int center, int centerfrac, int note, int notefrac)
{
    int unwrapped = notefrac + centerfrac;
    int frac = (unwrapped >> 3) & 15;
    int n = note - center + unwrapped / 128;
    int octave = n < 0 ? (n - 11) / 12 : n / 12;
    int idx = (n - octave * 12) * 16 + frac;
    int rate = (int) (4096.0 * pow(2.0, idx / 192.0));

    rate = octave > 0 ? rate << octave : octave < 0 ? rate >> -octave : rate;
    return rate > 0x3fff ? 0x3fff : rate;
}

static int VoiceRate(const track_t *t, const voice_t *v)
{
    int note = v->note, fine = 0;

    if (t->pitch > 0)
    {
        unsigned f = 32u + t->pitch * v->pv->step_up;

        note += f >> 13;
        fine = ((f & 0x1fff) >> 6) & 0x7f;
    }
    else if (t->pitch < 0)
    {
        unsigned f = 32u - t->pitch * v->pv->step_down;

        note -= (f >> 13) + 1;
        fine = (128 - ((f & 0x1fff) >> 6)) & 0x7f;
    }
    return Note2Rate(v->pv->base_note, v->pv->base_frac, note, fine);
}

static void VoiceVolume(const track_t *t, voice_t *v)
{
    int pan = t->pan + v->pv->pan - 64;
    unsigned vol;

    pan = pan < 0 ? 0 : pan > 127 ? 127 : pan;
    vol = (unsigned) v->volume * v->pv->volume * t->volume * 127u;
    vol >>= 21;
    v->voll = vol * (128 - pan);
    v->volr = vol * (pan + 1);
}

static void FreeVoice(psxsnd_t *s, voice_t *v)
{
    track_t *t = &s->tracks[v->track];

    v->active = false;
    if (t->nvoices > 0 && --t->nvoices == 0 && t->off)
    {
        t->active = false;
    }
}

static void ReleaseVoice(voice_t *v)
{
    if (!v->release)
    {
        v->release = true;
        v->phase = ENV_RELEASE;
        v->counter = 0;
    }
}

static void VoiceOn(psxsnd_t *s, int ti, const pvoice_t *pv,
                    const psample_t *ps, int note, int vol)
{
    track_t *t = &s->tracks[ti];
    voice_t *v = NULL, *steal = NULL;
    int i;

    for (i = 0; i < NUM_VOICES; i++)
    {
        voice_t *c = &s->voices[i];

        if (!c->active)
        {
            v = c;
            break;
        }
        if (c->priority > t->priority)
        {
            continue;
        }
        // Prefer the lowest priority, then a released voice, then the oldest.
        if (steal == NULL || c->priority < steal->priority
         || (c->priority == steal->priority
             && ((c->release && !steal->release)
                 || (c->release == steal->release && c->age < steal->age))))
        {
            steal = c;
        }
    }
    if (v == NULL)
    {
        if (steal == NULL)
        {
            return;
        }
        FreeVoice(s, steal);
        v = steal;
    }
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->track = ti;
    v->note = note;
    v->volume = vol;
    v->priority = t->priority;
    v->age = ++s->agecount;
    v->pv = pv;
    v->ps = ps;
    v->reverb = t->reverb != 0;
    v->phase = ENV_ATTACK;
    v->rate = VoiceRate(t, v);
    VoiceVolume(t, v);
    t->nvoices++;
}

// One step of the SPU envelope (psx-spx "SPU ADSR").
static void EnvStep(voice_t *v)
{
    int adsr1 = v->pv->adsr1, adsr2 = v->pv->adsr2;
    int shift, step, cycles, expo, decrease;

    switch (v->phase)
    {
        case ENV_ATTACK:
            expo = adsr1 >> 15;
            decrease = 0;
            shift = (adsr1 >> 10) & 31;
            step = 7 - ((adsr1 >> 8) & 3);
            break;
        case ENV_DECAY:
            expo = 1;
            decrease = 1;
            shift = (adsr1 >> 4) & 15;
            step = -8;
            break;
        case ENV_SUSTAIN:
            expo = adsr2 >> 15;
            decrease = (adsr2 >> 14) & 1;
            shift = (adsr2 >> 8) & 31;
            step = decrease ? -8 + ((adsr2 >> 6) & 3) : 7 - ((adsr2 >> 6) & 3);
            break;
        case ENV_RELEASE:
            expo = (adsr2 >> 5) & 1;
            decrease = 1;
            shift = adsr2 & 31;
            step = -8;
            break;
        default:
            return;
    }

    if (v->counter > 0)
    {
        v->counter--;
        return;
    }
    cycles = 1 << (shift > 11 ? shift - 11 : 0);
    step <<= (shift < 11 ? 11 - shift : 0);
    if (expo && !decrease && v->env > 0x6000)
    {
        cycles *= 4;
    }
    if (expo && decrease)
    {
        step = step * v->env >> 15;
    }
    v->counter = cycles - 1;
    v->env += step;
    if (v->env > 0x7fff)
    {
        v->env = 0x7fff;
    }
    if (v->env < 0)
    {
        v->env = 0;
    }

    switch (v->phase)
    {
        case ENV_ATTACK:
            if (v->env >= 0x7fff)
            {
                v->phase = ENV_DECAY;
                v->counter = 0;
            }
            break;
        case ENV_DECAY:
            if (v->env <= ((adsr1 & 15) + 1) * 0x800)
            {
                v->phase = ENV_SUSTAIN;
                v->counter = 0;
            }
            break;
        case ENV_RELEASE:
            if (v->env == 0)
            {
                v->phase = ENV_OFF;
            }
            break;
    }
}

// --- Sequencer --------------------------------------------------------------

static uint32_t PartsPerTick(int ppq, int qpm)
{
    uint32_t perint = (((uint32_t) qpm << 16) + TICKS_PER_SEC * 30 + 30)
                    / (TICKS_PER_SEC * 60);

    return perint * ppq;
}

static const byte *ReadVLQ(const byte *p, uint32_t *out)
{
    uint32_t val = *p++;

    if (val & 0x80)
    {
        byte c;

        val &= 0x7f;
        do
        {
            c = *p++;
            val = (val << 7) + (c & 0x7f);
        } while (c & 0x80);
    }
    *out = val;
    return p;
}

static void TrackOff(psxsnd_t *s, int ti)
{
    track_t *t = &s->tracks[ti];
    int i;

    for (i = 0; i < NUM_VOICES; i++)
    {
        if (s->voices[i].active && s->voices[i].track == ti)
        {
            ReleaseVoice(&s->voices[i]);
        }
    }
    if (t->nvoices == 0)
    {
        t->active = false;
    }
    else
    {
        t->off = true;
        t->stopped = true;
    }
}

static void NoteOn(psxsnd_t *s, int ti)
{
    track_t *t = &s->tracks[ti];
    int patch, note, vol = t->cur[2], i;

    if (t->sound_class == CLASS_DRUMS)
    {
        int d = t->cur[1];

        if (d >= s->ndrums)
        {
            return;
        }
        patch = s->drum_patch[d];
        note = s->drum_note[d];
    }
    else
    {
        patch = t->patch;
        note = t->cur[1];
    }
    if (patch >= s->npatches)
    {
        return;
    }
    for (i = 0; i < s->patch_count[patch]; i++)
    {
        int vi = s->patch_first[patch] + i;
        const pvoice_t *pv;
        const psample_t *ps;

        if (vi >= s->npvoices)
        {
            break;
        }
        pv = &s->pvoices[vi];
        if (pv->sample >= s->nsamples)
        {
            continue;
        }
        ps = &s->samples[pv->sample];
        if (ps->pcm == NULL || ps->len == 0)
        {
            continue;
        }
        if (note >= pv->note_min && note <= pv->note_max)
        {
            VoiceOn(s, ti, pv, ps, note, vol);
        }
    }
}

static void Command(psxsnd_t *s, int ti, int cmd)
{
    track_t *t = &s->tracks[ti];
    const byte *c = t->cur;
    int i;

    switch (cmd)
    {
        case CMD_PATCHCHG:
            t->patch = RD16(c + 1);
            break;
        case CMD_PITCHMOD:
            t->pitch = (int16_t) RD16(c + 1);
            for (i = 0; i < NUM_VOICES; i++)
            {
                voice_t *v = &s->voices[i];

                if (v->active && v->track == ti)
                {
                    v->rate = VoiceRate(t, v);
                }
            }
            break;
        // The PlayStation driver sets these for the voices to come; it
        // does not change voices already sounding.
        case CMD_VOLUMEMOD:
            t->volume = c[1];
            break;
        case CMD_PANMOD:
            t->pan = c[1];
            break;
        case CMD_NOTEON:
            NoteOn(s, ti);
            break;
        case CMD_NOTEOFF:
            for (i = 0; i < NUM_VOICES; i++)
            {
                voice_t *v = &s->voices[i];

                if (v->active && !v->release && v->track == ti && v->note == c[1])
                {
                    ReleaseVoice(v);
                }
            }
            break;
        case CMD_TRKTEMPO:
            t->qpm = RD16(c + 1);
            t->ppi_frac = PartsPerTick(t->ppq, t->qpm);
            break;
        case CMD_SEQTEMPO:
            for (i = 0; i < MAX_TRACKS; i++)
            {
                track_t *o = &s->tracks[i];

                if (o->active && o->seq == t->seq)
                {
                    o->qpm = RD16(c + 1);
                    o->ppi_frac = PartsPerTick(o->ppq, o->qpm);
                }
            }
            break;
        case CMD_TRKGOSUB:
        case CMD_TRKJUMP:
        {
            int label = (int16_t) RD16(c + 1);

            if (label >= 0 && label < t->def->num_labels)
            {
                if (cmd == CMD_TRKGOSUB && t->sp < LOC_STACK)
                {
                    t->stack[t->sp++] = c + cmdlen[cmd];
                }
                t->cur = t->def->cmds + RD32(t->def->labels + 4 * label);
                t->next = 0;
                t->skip = true;
            }
            break;
        }
        case CMD_TRKRET:
            if (t->sp > 0)
            {
                t->cur = t->stack[--t->sp];
                t->cur = ReadVLQ(t->cur, &t->next);
                t->skip = true;
            }
            break;
        case CMD_TRKEND:
            if (t->looped && t->abstime >= 16)
            {
                t->cur = ReadVLQ(t->def->cmds, &t->next);
                t->skip = true;
            }
            else
            {
                TrackOff(s, ti);
            }
            break;
        case CMD_SEQEND:
            for (i = 0; i < MAX_TRACKS; i++)
            {
                if (s->tracks[i].active && s->tracks[i].seq == t->seq)
                {
                    TrackOff(s, i);
                }
            }
            break;
        default:
            break;
    }
}

static void SeqTick(psxsnd_t *s)
{
    int ti;

    for (ti = 0; ti < MAX_TRACKS; ti++)
    {
        track_t *t = &s->tracks[ti];

        if (!t->active || t->stopped)
        {
            continue;
        }
        t->delta_frac += t->ppi_frac;
        t->abstime += t->delta_frac >> 16;
        t->delta += t->delta_frac >> 16;
        t->delta_frac &= 0xffff;

        while (t->active && !t->stopped && t->delta >= t->next)
        {
            int cmd = t->cur[0];

            if (t->cur < t->def->cmds || t->cur >= t->def->cmds + t->def->cmdsize)
            {
                TrackOff(s, ti);
                break;
            }
            t->delta -= t->next;
            if (cmd >= CMD_PATCHCHG && cmd <= CMD_NOTEOFF)
            {
                Command(s, ti, cmd);
                t->cur = ReadVLQ(t->cur + cmdlen[cmd], &t->next);
            }
            else if (cmd >= CMD_STATUSMARK && cmd <= CMD_NULLEVENT)
            {
                Command(s, ti, cmd);
                if (t->active && !t->skip)
                {
                    t->cur = ReadVLQ(t->cur + cmdlen[cmd], &t->next);
                }
                else
                {
                    t->skip = false;
                }
            }
            else
            {
                TrackOff(s, ti);
            }
        }
    }
}

static void StartSeq(psxsnd_t *s, int seq, int volume, int pan)
{
    const pseq_t *sq;
    int i, ti = 0;

    if (seq < 0 || seq >= s->nseqs)
    {
        return;
    }
    sq = &s->seqs[seq];
    for (i = 0; i < sq->ntracks; i++)
    {
        const ptrack_t *d = &sq->tracks[i];
        track_t *t;

        while (ti < MAX_TRACKS && s->tracks[ti].active)
        {
            ti++;
        }
        if (ti >= MAX_TRACKS)
        {
            return;
        }
        t = &s->tracks[ti];
        memset(t, 0, sizeof(*t));
        t->active = true;
        t->seq = seq;
        t->def = d;
        t->sound_class = d->sound_class;
        t->priority = d->priority;
        t->reverb = d->reverb;
        t->patch = d->patch;
        t->pitch = d->pitch;
        t->volume = volume >= 0 ? volume : d->volume;
        t->pan = pan >= 0 ? pan : d->pan;
        t->ppq = d->ppq;
        t->qpm = d->qpm;
        t->ppi_frac = PartsPerTick(t->ppq, t->qpm);
        t->cur = ReadVLQ(d->cmds, &t->next);
    }
}

// --- Mixing -----------------------------------------------------------------

static void ReverbInit(psxsnd_t *s, int rate)
{
    // Four combs and two all-passes per side, sized for the mode's room.
    static const float base[8] = { 0.0297f, 0.0371f, 0.0411f, 0.0437f,
                                   0.0050f, 0.0017f, 0.0313f, 0.0389f };
    static const float room[7] = { 0, 1.0f, 1.4f, 1.8f, 2.2f, 3.0f, 4.2f };
    float scale = room[s->revmode < 0 || s->revmode > 6 ? 0 : s->revmode];
    int i, total = 0;

    for (i = 0; i < 8; i++)
    {
        s->revsize[i] = (int) (base[i] * (i == 4 || i == 5 ? 1.0f : scale) * rate) + 1;
        total += s->revsize[i];
    }
    free(s->revbuf);
    s->revbuf = calloc(total, sizeof(float));
    s->revlen = total;
    s->revrate = rate;
    total = 0;
    for (i = 0; i < 8; i++)
    {
        s->revpos[i] = 0;
        s->revstore[i] = 0;
        total += s->revsize[i];
    }
}

static float *RevLine(psxsnd_t *s, int i)
{
    int off = 0, k;

    for (k = 0; k < i; k++)
    {
        off += s->revsize[k];
    }
    return s->revbuf + off;
}

static void Reverb(psxsnd_t *s, float in, float *outl, float *outr)
{
    static const int combs[4] = { 0, 1, 2, 3 };
    float acc = 0, feedback = s->revmode >= 5 ? 0.84f : 0.78f;
    float x;
    int k;

    for (k = 0; k < 4; k++)
    {
        float *line = RevLine(s, combs[k]);
        int p = s->revpos[combs[k]];
        float y = line[p];

        s->revstore[k] = y * 0.7f + s->revstore[k] * 0.3f;    // damping
        line[p] = in + s->revstore[k] * feedback;
        s->revpos[combs[k]] = (p + 1) % s->revsize[combs[k]];
        acc += y;
    }
    x = acc * 0.25f;
    for (k = 4; k < 6; k++)
    {
        float *line = RevLine(s, k);
        int p = s->revpos[k];
        float y = line[p];

        line[p] = x + y * 0.5f;
        x = y - x * 0.5f;
        s->revpos[k] = (p + 1) % s->revsize[k];
    }
    // Two short delays spread the result between the sides.
    {
        float *ll = RevLine(s, 6), *lr = RevLine(s, 7);
        int pl = s->revpos[6], pr = s->revpos[7];

        *outl = ll[pl];
        *outr = lr[pr];
        ll[pl] = x;
        lr[pr] = x;
        s->revpos[6] = (pl + 1) % s->revsize[6];
        s->revpos[7] = (pr + 1) % s->revsize[7];
    }
}

void PSXSND_SetReverb(psxsnd_t *s, int mode, int depth)
{
    if (s == NULL)
    {
        return;
    }
    s->revmode = mode;
    s->revdepth = depth;
    s->revrate = 0;     // rebuilt at the next mix
}

static void MixFrames(psxsnd_t *s, int32_t *out, int frames, int rate)
{
    const double ratio = 44100.0 / rate;
    int f, i;
    boolean reverb = s->revmode > 0 && s->revdepth > 0;
    float wet = s->revdepth / 32767.0f;

    if (reverb && (s->revrate != rate || s->revbuf == NULL))
    {
        ReverbInit(s, rate);
    }

    for (f = 0; f < frames; f++)
    {
        float l = 0, r = 0, rin = 0;

        s->tickacc += (double) TICKS_PER_SEC / rate;
        while (s->tickacc >= 1.0)
        {
            s->tickacc -= 1.0;
            SeqTick(s);
        }

        for (i = 0; i < NUM_VOICES; i++)
        {
            voice_t *v = &s->voices[i];
            const psample_t *ps;
            int idx;
            float smp, a, b, frac, amp;
            uint64_t step;

            if (!v->active)
            {
                continue;
            }
            ps = v->ps;
            idx = (int) (v->pos >> 32);
            if (idx >= ps->len)
            {
                if (!ps->loops)
                {
                    FreeVoice(s, v);
                    continue;
                }
                v->pos -= (uint64_t) (ps->len - ps->loopstart) << 32;
                idx = (int) (v->pos >> 32);
            }
            a = ps->pcm[idx];
            b = idx + 1 < ps->len ? ps->pcm[idx + 1]
              : ps->loops ? ps->pcm[ps->loopstart] : 0;
            frac = (float) (v->pos & 0xffffffffu) / 4294967296.0f;
            smp = a + (b - a) * frac;

            // The SPU runs its envelopes at 44100 Hz.
            {
                double t = ratio;

                while (t > 0.5)
                {
                    EnvStep(v);
                    t -= 1.0;
                }
            }
            if (v->phase == ENV_OFF)
            {
                FreeVoice(s, v);
                continue;
            }
            amp = smp * v->env / 32768.0f;
            l += amp * v->voll / 16384.0f;
            r += amp * v->volr / 16384.0f;
            if (v->reverb)
            {
                rin += amp * (v->voll + v->volr) / 32768.0f;
            }
            step = (uint64_t) ((double) v->rate / 4096.0 * ratio * 4294967296.0);
            v->pos += step;
        }

        if (reverb)
        {
            float rl, rr;

            Reverb(s, rin * 0.5f, &rl, &rr);
            l += rl * wet;
            r += rr * wet;
        }
        out[2 * f] += (int32_t) l;
        out[2 * f + 1] += (int32_t) r;
    }
}

static boolean AnyActive(psxsnd_t *s)
{
    int i;

    for (i = 0; i < MAX_TRACKS; i++)
    {
        if (s->tracks[i].active)
        {
            return true;
        }
    }
    for (i = 0; i < NUM_VOICES; i++)
    {
        if (s->voices[i].active)
        {
            return true;
        }
    }
    return false;
}

void PSXSND_Stop(psxsnd_t *s)
{
    if (s == NULL)
    {
        return;
    }
    memset(s->tracks, 0, sizeof(s->tracks));
    memset(s->voices, 0, sizeof(s->voices));
    s->tickacc = 0;
}

void PSXSND_Start(psxsnd_t *s, int seq)
{
    if (s == NULL)
    {
        return;
    }
    PSXSND_Stop(s);
    StartSeq(s, seq, -1, -1);
}

boolean PSXSND_Playing(psxsnd_t *s)
{
    return s != NULL && AnyActive(s);
}

void PSXSND_Mix(psxsnd_t *s, int32_t *out, int frames, int rate)
{
    if (s != NULL && rate > 0)
    {
        MixFrames(s, out, frames, rate);
    }
}

int16_t *PSXSND_RenderSfx(psxsnd_t *s, int seq, int *samples)
{
    enum { CHUNK = 441, MAXLEN = OUT_RATE_SFX * 8 };
    int32_t buf[CHUNK * 2];
    int16_t *pcm = malloc(sizeof(int16_t) * MAXLEN);
    int n = 0, i, last = 0;
    int revmode = s->revmode;

    s->revmode = 0;
    PSXSND_Stop(s);
    StartSeq(s, seq, 127, 64);
    while (n < MAXLEN && AnyActive(s))
    {
        memset(buf, 0, sizeof(buf));
        MixFrames(s, buf, CHUNK, OUT_RATE_SFX);
        for (i = 0; i < CHUNK && n < MAXLEN; i++)
        {
            int v = (buf[2 * i] + buf[2 * i + 1]) / 2;

            v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
            pcm[n] = (int16_t) v;
            if (v > 64 || v < -64)
            {
                last = n + 1;
            }
            n++;
        }
    }
    PSXSND_Stop(s);
    s->revmode = revmode;
    if (last == 0)
    {
        free(pcm);
        *samples = 0;
        return NULL;
    }
    *samples = last;
    return pcm;
}
