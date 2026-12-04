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
//    [Daniel] Choices for the in-game music menu: the SoundFonts that
//    FluidSynth can load and, on Windows, the MIDI output devices
//    (a Roland SC-55 or Sound Canvas VA, for instance).
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

#include "doomtype.h"
#include "i_glob.h"
#include "i_musicsel.h"
#include "i_sound.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"

#define MAX_SOUNDFONTS 64
#define MAX_MIDI_OUTS 32

static char *sf_paths[MAX_SOUNDFONTS];
static int num_sf = -1;

static char *midi_outs[MAX_MIDI_OUTS];
static int num_midi_outs = -1;

static boolean HaveSoundFont(const char *path)
{
    for (int i = 0; i < num_sf; i++)
    {
        if (!strcasecmp(sf_paths[i], path))
        {
            return true;
        }
    }
    return false;
}

static void ScanDir(const char *dir)
{
    glob_t *glob;
    const char *path;

    // (No M_FileExists here: on Windows it cannot open a directory.)
    if (dir == NULL)
    {
        return;
    }

    // The Windows build's FluidSynth has no libsndfile, so it cannot
    // decode the Ogg Vorbis samples of .sf3 files.
#ifdef _WIN32
    glob = I_StartMultiGlob(dir, GLOB_FLAG_NOCASE | GLOB_FLAG_SORTED,
                            "*.sf2", NULL);
#else
    glob = I_StartMultiGlob(dir, GLOB_FLAG_NOCASE | GLOB_FLAG_SORTED,
                            "*.sf2", "*.sf3", NULL);
#endif
    if (glob == NULL)
    {
        return;
    }

    while ((path = I_NextGlob(glob)) != NULL && num_sf < MAX_SOUNDFONTS)
    {
        if (!HaveSoundFont(path))
        {
            sf_paths[num_sf++] = M_StringDuplicate(path);
        }
    }

    I_EndGlob(glob);
}

static void ScanSoundFonts(void)
{
    char *dir;

    if (num_sf >= 0)
    {
        return;
    }
    num_sf = 0;

    // Next to the executable first: that is where the package puts the
    // bundled GeneralUser GS, and where people drop their own.
    dir = M_StringJoin(exedir != NULL ? exedir : "", "soundfonts", NULL);
    ScanDir(dir);
    free(dir);

    if (configdir != NULL && *configdir)
    {
        dir = M_StringJoin(configdir, "soundfonts", NULL);
        ScanDir(dir);
        free(dir);
    }

#ifndef _WIN32
    ScanDir("/usr/share/soundfonts");
    ScanDir("/usr/share/sounds/sf2");
    ScanDir("/usr/share/sounds/sf3");
#endif
}

int I_NumSoundFonts(void)
{
    ScanSoundFonts();
    return num_sf;
}

const char *I_SoundFontPath(int i)
{
    ScanSoundFonts();
    return i >= 0 && i < num_sf ? sf_paths[i] : NULL;
}

// The file name without directory or extension, for the menu.

const char *I_SoundFontName(const char *path)
{
    static char name[64];
    const char *base;
    char *dot;

    if (path == NULL || *path == '\0')
    {
        return "None";
    }

    base = M_BaseName(path);
    M_StringCopy(name, base, sizeof(name));
    dot = strrchr(name, '.');
    if (dot != NULL)
    {
        *dot = '\0';
    }
    return name;
}

int I_CurrentSoundFont(const char *path)
{
    ScanSoundFonts();

    for (int i = 0; path != NULL && i < num_sf; i++)
    {
        if (!strcasecmp(sf_paths[i], path))
        {
            return i;
        }
    }
    return -1;
}

// A SoundFont to use when none is configured, or the configured one has
// gone: GeneralUser GS if it is there, otherwise the first one found.

const char *I_DefaultSoundFont(void)
{
    ScanSoundFonts();

    for (int i = 0; i < num_sf; i++)
    {
        if (M_StrCaseStr(M_BaseName(sf_paths[i]), "generaluser") != NULL)
        {
            return sf_paths[i];
        }
    }
    return num_sf > 0 ? sf_paths[0] : NULL;
}

static void ScanMidiOuts(void)
{
    if (num_midi_outs >= 0)
    {
        return;
    }
    num_midi_outs = 0;

#ifdef _WIN32
    {
        const int n = midiOutGetNumDevs();
        MIDIOUTCAPS caps;

        midi_outs[num_midi_outs++] = M_StringDuplicate("Microsoft MIDI Mapper");

        for (int i = 0; i < n && num_midi_outs < MAX_MIDI_OUTS; i++)
        {
            if (midiOutGetDevCaps(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR)
            {
                midi_outs[num_midi_outs++] = M_StringDuplicate(caps.szPname);
            }
        }
    }
#endif
}

int I_NumMidiOuts(void)
{
    ScanMidiOuts();
    return num_midi_outs;
}

const char *I_MidiOutName(int i)
{
    ScanMidiOuts();
    return i >= 0 && i < num_midi_outs ? midi_outs[i] : NULL;
}

int I_CurrentMidiOut(const char *name)
{
    ScanMidiOuts();

    for (int i = 0; name != NULL && i < num_midi_outs; i++)
    {
        if (!strcasecmp(midi_outs[i], name))
        {
            return i;
        }
    }
    return 0;
}
