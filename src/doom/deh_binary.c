//
// Copyright(C) 2026 Daniel DOOM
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
//  [Daniel] Binary DeHackEd patches (DeHackEd 1.x to 2.2).
//
//  Before DeHackEd 2.3 wrote text patches, a .deh file was a copy of the
//  tables in DOOM.EXE's data segment: things, frames, ammo, weapons,
//  sounds, sprite names and the whole string area, with the author's
//  edits made in place. No other port reads them. This one compares each
//  table with the game's own and applies only what differs, so a binary
//  patch can sit on top of text patches loaded before it.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doomtype.h"
#include "info.h"
#include "sounds.h"
#include "d_items.h"
#include "deh_defs.h"
#include "deh_main.h"
#include "deh_str.h"
#include "i_system.h"
#include "m_misc.h"

#include "deh_bin_strings.h"

extern actionf_t codeptrs[NUMSTATES];   // deh_ptr.c: the original pointers
extern int maxammo[NUMAMMO];
extern int clipammo[NUMAMMO];

// The layouts DeHackEd wrote. Only the table sizes differ between the
// executables; the string area follows the sprite names to the end.
typedef struct
{
    const char *exe;
    int things, frames, sounds, sprites;
} binlayout_t;

static const binlayout_t layouts[] =
{
    { "1.666", 137, 966, 107, 138 },
    { "1.9",   137, 967, 108, 138 },
};

#define THING_INTS  23
#define FRAME_INTS  7
#define SOUND_INTS  9
#define NUM_VANILLA_FLAGS 0x0fffffff   // MF_ bits the executables had

typedef struct
{
    int off;     // offset into the text area
    int len;     // the slot: up to where the next string starts
    const char *s;
} binstring_t;

// Where this port's tables differ from the executables on purpose
// (Crispy's fullbright and timing fixes). A patch that holds the
// executable's value there changed nothing.
typedef struct
{
    int frame;          // -1: a thing's flags
    int field;          // index into the frame's ints
    int value;          // the executable's value
} binsame_t;

static const binsame_t exe_values[] =
{
    { 36,  1, 0 },      // S_DSGUN2: not fullbright
    { 47,  2, 5 },      // S_DSGUNFLASH1: 5 tics
    { 185, 1, 5 },      // S_POSS_ATK2
    { 419, 1, 5 },      // S_CPOS_ATK4
    { 685, 1, 5 },      // S_CYBER_ATK2
    { 687, 1, 5 },      // S_CYBER_ATK4
    { 689, 1, 5 },      // S_CYBER_ATK6
};

static boolean ExeValue(int frame, int field, int value)
{
    size_t i;

    for (i = 0; i < arrlen(exe_values); ++i)
    {
        if (exe_values[i].frame == frame && exe_values[i].field == field
         && exe_values[i].value == value)
        {
            return true;
        }
    }
    return false;
}

// Pristine copies, taken before any patch loads.
static mobjinfo_t orig_mobjinfo[137];
static state_t orig_states[967];
static weaponinfo_t orig_weapons[NUMWEAPONS];
static int orig_maxammo[NUMAMMO], orig_clipammo[NUMAMMO];
static int orig_sfx_priority[NUMSFX];
static char orig_sfx_name[NUMSFX][9];
static const char *orig_sprnames[138];

static int ReadInt(const byte *p)
{
    return (int) ((unsigned) p[0] | ((unsigned) p[1] << 8)
                  | ((unsigned) p[2] << 16) | ((unsigned) p[3] << 24));
}

// The text area holds C strings, each starting on a 4-byte boundary;
// the bytes between one string's end and the next start are whatever
// the linker left there.
static binstring_t *SplitStrings(const byte *text, int len, int *num)
{
    binstring_t *out = NULL;
    int n = 0, max = 0, i = 0;

    while (i < len)
    {
        int j;

        while (i < len && text[i] == '\0')
        {
            i += 4 - (i & 3);
        }
        if (i >= len)
        {
            break;
        }
        for (j = i; j < len && text[j] != '\0'; ++j);
        if (n == max)
        {
            max = max ? max * 2 : 1024;
            out = I_Realloc(out, max * sizeof(*out));
        }
        out[n].off = i;
        out[n].len = ((j + 4) & ~3) - i;
        out[n].s = (const char *) text + i;
        ++n;
        i = (j + 4) & ~3;
        if (j >= len)
        {
            break;
        }
    }
    *num = n;
    return out;
}

static int Slot(const char *s)
{
    return ((int) strlen(s) + 4) & ~3;
}

static void ReplaceText(const char *orig, const char *patched)
{
    if (strcmp(orig, patched) != 0)
    {
        DEH_AddStringReplacement(orig, patched);
    }
}

// Pair the original strings that are missing from the patch with the
// strings it has in their place, in order, where the space fits.
static int MatchGap(const char **pending, int num_pending,
                    const binstring_t *slots, int num_slots)
{
    int i, j = 0, changed = 0;

    for (i = 0; i < num_pending && j < num_slots; ++i)
    {
        int k;

        for (k = j; k < num_slots; ++k)
        {
            if (slots[k].len == Slot(pending[i]))
            {
                break;
            }
        }
        if (k == num_slots)
        {
            continue;
        }
        ReplaceText(pending[i], slots[k].s);
        ++changed;
        j = k + 1;
    }
    return changed;
}

static int ApplyText(const byte *text, int len)
{
    const int num_ref = arrlen(deh_binary_strings);
    const char **pending = malloc(num_ref * sizeof(*pending));
    binstring_t *slots;
    int num_slots, num_pending = 0, r, j = 0, changed = 0;

    slots = SplitStrings(text, len, &num_slots);

    for (r = 0; r < num_ref; ++r)
    {
        const char *want = deh_binary_strings[r];
        int q, found = -1;

        for (q = j; q < num_slots && q < j + 200; ++q)
        {
            if (!strcmp(slots[q].s, want))
            {
                found = q;
                break;
            }
        }
        if (found < 0)
        {
            pending[num_pending++] = want;
            continue;
        }
        changed += MatchGap(pending, num_pending, slots + j, found - j);
        num_pending = 0;
        j = found + 1;
    }
    changed += MatchGap(pending, num_pending, slots + j, num_slots - j);

    free(pending);
    free(slots);
    return changed;
}

// Map the executable's code addresses back to action functions: in an
// untouched frame the address stands for that frame's original action,
// so each address takes the action most of its frames had.
static void ApplyFrames(const byte *p, int num)
{
    int *addr = malloc(num * sizeof(*addr));
    int *choice = malloc(num * sizeof(*choice));
    int i, j, changed = 0;

    for (i = 0; i < num; ++i)
    {
        addr[i] = ReadInt(p + i * FRAME_INTS * 4 + 12);
    }

    for (i = 0; i < num; ++i)
    {
        const byte *f = p + i * FRAME_INTS * 4;
        state_t *st = &states[i];
        const state_t *o = &orig_states[i];
        int best = -1, best_votes = 0;

        {
            int *field[FRAME_INTS] =
            {
                (int *) &st->sprite, &st->frame, &st->tics, NULL,
                (int *) &st->nextstate, &st->misc1, &st->misc2,
            };
            const int orig[FRAME_INTS] =
            {
                o->sprite, o->frame, o->tics, 0, o->nextstate, o->misc1,
                o->misc2,
            };
            int k;

            for (k = 0; k < FRAME_INTS; ++k)
            {
                const int v = ReadInt(f + k * 4);

                if (field[k] != NULL && v != orig[k] && !ExeValue(i, k, v))
                {
                    *field[k] = v;
                    ++changed;
                }
            }
        }

        // Which original action does this frame's address stand for?
        for (j = 0; j < i && addr[j] != addr[i]; ++j);
        if (j < i)
        {
            best = choice[j];       // decided for this address already
        }
        else
        {
            for (j = 0; j < num; ++j)
            {
                int k, votes = 0;

                if (addr[j] != addr[i])
                {
                    continue;
                }
                for (k = j; k < num; ++k)
                {
                    if (addr[k] == addr[i]
                     && !memcmp(&codeptrs[k], &codeptrs[j], sizeof(actionf_t)))
                    {
                        ++votes;
                    }
                }
                if (votes > best_votes)
                {
                    best_votes = votes;
                    best = j;
                }
            }
        }
        choice[i] = best;
        if (best >= 0
         && memcmp(&codeptrs[best], &codeptrs[i], sizeof(actionf_t)))
        {
            st->action = codeptrs[best];
            ++changed;
        }
    }
    free(addr);
    free(choice);
    if (changed)
    {
        printf("  binary patch: %d frame fields\n", changed);
    }
}

static void ApplyThings(const byte *p, int num)
{
    int i, changed = 0;

    for (i = 0; i < num; ++i)
    {
        mobjinfo_t *m = &mobjinfo[i];
        const mobjinfo_t *o = &orig_mobjinfo[i];
        const byte *t = p + i * THING_INTS * 4;
        int v[THING_INTS], k;
        int *field[THING_INTS] =
        {
            &m->doomednum, &m->spawnstate, &m->spawnhealth, &m->seestate,
            &m->seesound, &m->reactiontime, &m->attacksound, &m->painstate,
            &m->painchance, &m->painsound, &m->meleestate, &m->missilestate,
            &m->deathstate, &m->xdeathstate, &m->deathsound, &m->speed,
            &m->radius, &m->height, &m->mass, &m->damage, &m->activesound,
            &m->flags, &m->raisestate,
        };
        const int orig[THING_INTS] =
        {
            o->doomednum, o->spawnstate, o->spawnhealth, o->seestate,
            o->seesound, o->reactiontime, o->attacksound, o->painstate,
            o->painchance, o->painsound, o->meleestate, o->missilestate,
            o->deathstate, o->xdeathstate, o->deathsound, o->speed,
            o->radius, o->height, o->mass, o->damage, o->activesound,
            o->flags, o->raisestate,
        };

        for (k = 0; k < THING_INTS; ++k)
        {
            v[k] = ReadInt(t + k * 4);
        }
        for (k = 0; k < THING_INTS; ++k)
        {
            if (k == 21)
            {
                // Keep the bits this port added (translucency and such).
                if (v[k] != (orig[k] & NUM_VANILLA_FLAGS)
                 && !ExeValue(-1, i, v[k]))
                {
                    *field[k] = v[k] | (orig[k] & ~NUM_VANILLA_FLAGS);
                    ++changed;
                }
            }
            else if (v[k] != orig[k])
            {
                *field[k] = v[k];
                ++changed;
            }
        }
    }
    if (changed)
    {
        printf("  binary patch: %d thing fields\n", changed);
    }
}

static void ApplyAmmoWeapons(const byte *p)
{
    int i;

    for (i = 0; i < NUMAMMO; ++i)
    {
        if (ReadInt(p + i * 4) != orig_maxammo[i])
        {
            maxammo[i] = ReadInt(p + i * 4);
        }
        if (ReadInt(p + 16 + i * 4) != orig_clipammo[i])
        {
            clipammo[i] = ReadInt(p + 16 + i * 4);
        }
    }
    p += 32;
    for (i = 0; i < 9 && i < NUMWEAPONS; ++i)
    {
        const byte *w = p + i * 24;
        weaponinfo_t *wi = &weaponinfo[i];
        const weaponinfo_t *o = &orig_weapons[i];

        if (ReadInt(w) != (int) o->ammo)       wi->ammo = ReadInt(w);
        if (ReadInt(w + 4) != o->upstate)      wi->upstate = ReadInt(w + 4);
        if (ReadInt(w + 8) != o->downstate)    wi->downstate = ReadInt(w + 8);
        if (ReadInt(w + 12) != o->readystate)  wi->readystate = ReadInt(w + 12);
        if (ReadInt(w + 16) != o->atkstate)    wi->atkstate = ReadInt(w + 16);
        if (ReadInt(w + 20) != o->flashstate)  wi->flashstate = ReadInt(w + 20);
    }
}

// A name pointer into the text area, as the patch left it.
static const char *NameAt(const byte *text, int len, int base, int ptr)
{
    const int off = ptr - base;

    if (off < 0 || off >= len || memchr(text + off, 0, len - off) == NULL)
    {
        return NULL;
    }
    return (const char *) text + off;
}

static void ApplySounds(const byte *p, int num, const byte *text, int len,
                        int base)
{
    int i;

    for (i = 0; i < num && i + 1 < NUMSFX; ++i)
    {
        const byte *s = p + i * SOUND_INTS * 4;
        sfxinfo_t *sfx = &S_sfx[i + 1];
        const char *name = NameAt(text, len, base, ReadInt(s));

        if (ReadInt(s + 8) != orig_sfx_priority[i + 1])
        {
            sfx->priority = ReadInt(s + 8);
        }
        if (name != NULL && strlen(name) <= 8
         && strcasecmp(name, orig_sfx_name[i + 1]) != 0)
        {
            M_StringCopy(sfx->name, name, sizeof(sfx->name));
            printf("  binary patch: sound %d now plays ds%s\n", i + 1, name);
        }
    }
}

static void ApplySprites(const byte *p, int num, const byte *text, int len,
                         int base)
{
    int i;

    for (i = 0; i < num && i < NUMSPRITES; ++i)
    {
        const char *name = NameAt(text, len, base, ReadInt(p + i * 4));

        if (name != NULL && strlen(name) == 4
         && strcasecmp(name, orig_sprnames[i]) != 0)
        {
            sprnames[i] = M_StringDuplicate(name);
            printf("  binary patch: sprite %d now %s\n", i, name);
        }
    }
}

// Does the patch hold this layout? The sprite name pointers must climb
// through the text area and the first must point at "TROO".
static boolean TryLayout(const byte *data, int len, const binlayout_t *l,
                         int *sprites_at, int *text_at, int *base)
{
    const int things_at = 30;
    const int frames_at = things_at + l->things * THING_INTS * 4 + 32
                          + 9 * 24;
    const int sounds_at = frames_at + l->frames * FRAME_INTS * 4;
    const int spr = sounds_at + l->sounds * SOUND_INTS * 4;
    const int txt = spr + l->sprites * 4;
    int i, first, troo;

    if (txt + 16 > len
     || ReadInt(data + things_at) != -1                 // player
     || ReadInt(data + frames_at + 8) != -1)            // S_NULL tics
    {
        return false;
    }
    first = ReadInt(data + spr);
    for (i = 1; i < l->sprites; ++i)
    {
        const int d = ReadInt(data + spr + i * 4) - ReadInt(data + spr + i * 4 - 4);

        if (d <= 0 || d > 64)
        {
            return false;
        }
    }
    for (troo = txt; troo + 5 <= len; troo += 4)
    {
        if (!memcmp(data + troo, "TROO", 5))
        {
            break;
        }
    }
    if (troo + 5 > len)
    {
        return false;
    }
    *sprites_at = spr;
    *text_at = txt;
    *base = first - (troo - txt);
    return true;
}

boolean DEH_IsBinaryPatch(const byte *data, int len)
{
    static const char sig[] = "Patch File for DeHackEd v";

    return len > 30 && !memcmp(data, sig, sizeof(sig) - 1)
        && (data[25] == '1'
            || (data[25] == '2' && data[26] == '.' && data[27] < '3'));
}

boolean DEH_LoadBinaryPatch(const byte *data, int len)
{
    const binlayout_t *l = NULL;
    int sprites_at = 0, text_at = 0, base = 0, i, changed;
    const int things_at = 30;
    int frames_at, sounds_at;

    for (i = 0; i < (int) arrlen(layouts); ++i)
    {
        if (TryLayout(data, len, &layouts[i], &sprites_at, &text_at, &base))
        {
            l = &layouts[i];
            break;
        }
    }
    if (l == NULL)
    {
        fprintf(stderr, "  binary DeHackEd patch with a layout this port "
                        "does not know; skipped\n");
        return false;
    }
    printf("  binary DeHackEd patch for Doom %s\n", l->exe);

    frames_at = things_at + l->things * THING_INTS * 4 + 32 + 9 * 24;
    sounds_at = frames_at + l->frames * FRAME_INTS * 4;

    ApplyThings(data + things_at, l->things);
    ApplyAmmoWeapons(data + things_at + l->things * THING_INTS * 4);
    ApplyFrames(data + frames_at, l->frames);
    ApplySounds(data + sounds_at, l->sounds, data + text_at, len - text_at,
                base);
    ApplySprites(data + sprites_at, l->sprites, data + text_at,
                 len - text_at, base);
    changed = ApplyText(data + text_at, len - text_at);
    if (changed)
    {
        printf("  binary patch: %d strings\n", changed);
    }
    return true;
}

static void DEH_BinaryInit(void)
{
    int i;

    memcpy(orig_mobjinfo, mobjinfo, sizeof(orig_mobjinfo));
    memcpy(orig_states, states, sizeof(orig_states));
    memcpy(orig_weapons, weaponinfo, sizeof(orig_weapons));
    memcpy(orig_maxammo, maxammo, sizeof(orig_maxammo));
    memcpy(orig_clipammo, clipammo, sizeof(orig_clipammo));
    for (i = 0; i < NUMSFX; ++i)
    {
        orig_sfx_priority[i] = S_sfx[i].priority;
        M_StringCopy(orig_sfx_name[i], S_sfx[i].name, sizeof(orig_sfx_name[i]));
    }
    for (i = 0; i < 138 && i < NUMSPRITES; ++i)
    {
        orig_sprnames[i] = sprnames[i];
    }
    deh_binary_loader = DEH_LoadBinaryPatch;
    deh_binary_check = DEH_IsBinaryPatch;
}

deh_section_t deh_section_binary =
{
    "(binary)",
    DEH_BinaryInit,
    NULL,
    NULL,
    NULL,
    NULL,
};
