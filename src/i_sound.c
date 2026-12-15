//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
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
// DESCRIPTION:  none
//

#include <stdio.h>
#include <math.h>
#include <stdlib.h>

#include "config.h"
#include "doomtype.h"

#include "gusconf.h"
#include "i_sound.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_config.h"

#include "SDL.h"

#ifndef DISABLE_SDL2MIXER

#include "SDL_mixer.h"

#endif  // DISABLE_SDL2MIXER


// Sound sample rate to use for digital output (Hz)

int snd_samplerate = 48000;

// [Daniel DOOM] audio output: device name ("" = system default), SDL
// audio driver ("" = SDL's choice), and a settings version for upgrades.
char *snd_outputdevice = "";
char *snd_audiodriver = "";
int snd_settings_version = 0;

// [Daniel DOOM] HRTF: sound effects placed around the head (for
// headphones), from each channel's direction (I_SetSoundDirection).
int snd_hrtf = 0;
snd_direction_t snd_direction[64];

void I_SetSoundDirection(int channel, boolean directional, float azimuth,
                         float elevation)
{
    if (channel >= 0 && channel < 64)
    {
        snd_direction[channel].azimuth = azimuth;
        snd_direction[channel].elevation = elevation;
        snd_direction[channel].directional = directional;
    }
}

// [Daniel DOOM] The same, worked out from where the source is relative
// to the listener (map units) and the way the listener faces (a BAM
// angle), for games whose sound code has no direction of its own.
void I_SetSoundDirectionFrom(int channel, boolean directional, double dx,
                             double dy, double dz, unsigned int viewangle)
{
    double az = 0.0, el = 0.0;

    if (directional)
    {
        const double flat = sqrt(dx * dx + dy * dy);

        az = atan2(dy, dx) * 180.0 / 3.14159265358979
           - (double) viewangle * 360.0 / 4294967296.0;
        // Doom's angles turn anticlockwise: left is positive there,
        // right is positive here.
        az = -az;
        while (az < -180.0)
        {
            az += 360.0;
        }
        while (az > 180.0)
        {
            az -= 360.0;
        }
        el = atan2(dz, flat > 1.0 ? flat : 1.0) * 180.0 / 3.14159265358979;
    }
    I_SetSoundDirection(channel, directional, (float) az, (float) el);
}

// [Daniel DOOM] Windows: unmute this program in the volume mixer if needed
int snd_winfix = 1;

// Maximum number of bytes to dedicate to allocated sound effects.
// (Default: 64MB)

int snd_cachesize = 64 * 1024 * 1024;

// Config variable that controls the sound buffer size.
// We default to 28ms (1000 / 35fps = 1 buffer per tic).

int snd_maxslicetime_ms = 28;

// External command to invoke to play back music.

char *snd_musiccmd = "";

// Whether to vary the pitch of sound effects
// Each game will set the default differently

int snd_pitchshift = -1;

#ifdef HAVE_FLUIDSYNTH
int snd_musicdevice = SNDDEVICE_FSYNTH; // [Daniel] bundled GeneralUser GS
#else
int snd_musicdevice = SNDDEVICE_SB;
#endif
int snd_sfxdevice = SNDDEVICE_SB;

// Low-level sound and music modules we are using
static const sound_module_t *sound_module;

// Daniel DOOM: true when sound effects were wanted but no device opened.
static boolean sfx_init_failed = false;

boolean I_SoundFailed(void)
{
    return sfx_init_failed;
}
static const music_module_t *music_module;

// If true, the music pack module was successfully initialized.
static boolean music_packs_active = false;

// This is either equal to music_module or &music_pack_module,
// depending on whether the current track is substituted.
static const music_module_t *active_music_module;


// DOS-specific options: These are unused but should be maintained
// so that the config file can be shared between chocolate
// doom and doom.exe

static int snd_sbport = 0;
static int snd_sbirq = 0;
static int snd_sbdma = 0;
static int snd_mport = 0;

// Compiled-in sound modules:

static const sound_module_t *sound_modules[] =
{
#ifndef DISABLE_SDL2MIXER
    &sound_sdl_module,
#endif // DISABLE_SDL2MIXER
    &sound_pcsound_module,
    NULL,
};

// Compiled-in music modules:

static const music_module_t *music_modules[] =
{
#ifdef _WIN32
    &music_win_module,
#endif
#ifdef HAVE_FLUIDSYNTH
    &music_fl_module,
#endif // HAVE_FLUIDSYNTH
#ifndef DISABLE_SDL2MIXER
    &music_sdl_module,
#endif // DISABLE_SDL2MIXER
    &music_opl_module,
    NULL,
};

// Check if a sound device is in the given list of devices

static boolean SndDeviceInList(snddevice_t device, const snddevice_t *list,
                               int len)
{
    int i;

    for (i=0; i<len; ++i)
    {
        if (device == list[i])
        {
            return true;
        }
    }

    return false;
}

// Find and initialize a sound_module_t appropriate for the setting
// in snd_sfxdevice.

static void InitSfxModule(GameMission_t mission)
{
    int i;

    sound_module = NULL;

    for (i=0; sound_modules[i] != NULL; ++i)
    {
        // Is the sfx device in the list of devices supported by
        // this module?

        if (SndDeviceInList(snd_sfxdevice, 
                            sound_modules[i]->sound_devices,
                            sound_modules[i]->num_sound_devices))
        {
            // Initialize the module

            if (sound_modules[i]->Init(mission))
            {
                sound_module = sound_modules[i];
                return;
            }
        }
    }
}

// Initialize music according to snd_musicdevice.

static void InitMusicModule(void)
{
    int i;
    music_module = NULL;

    for (i=0; music_modules[i] != NULL; ++i)
    {
        // Is the music device in the list of devices supported
        // by this module?

        if (SndDeviceInList(snd_musicdevice, 
                            music_modules[i]->sound_devices,
                            music_modules[i]->num_sound_devices))
        {
        #ifdef _WIN32
            // Skip the native Windows MIDI module if using Timidity.

            if (strcmp(timidity_cfg_path, "") &&
                music_modules[i] == &music_win_module)
            {
                continue;
            }
        #endif

            // Initialize the module

            if (music_modules[i]->Init())
            {
                music_module = music_modules[i];

            #ifndef DISABLE_SDL2MIXER
                // [crispy] Always initialize SDL music module.
                if (music_module != &music_sdl_module)
                {
                    music_sdl_module.Init();
                }
            #endif

                return;
            }
        }
    }
}

//
// Initializes sound stuff, including volume
// Sets channels, SFX and music volume,
//  allocates channel buffer, sets S_sfx lookup.
//

void I_InitSound(GameMission_t mission)
{
    boolean nosound, nosfx, nomusic, nomusicpacks;

    //!
    // @vanilla
    //
    // Disable all sound output.
    //

    nosound = M_CheckParm("-nosound") > 0;

    // [Daniel DOOM] settings version 1: 48 kHz instead of CD's 44.1 kHz,
    // the rate Windows runs most cards at; a rate outside what the menu
    // offers is put back to 48 kHz.
    if (snd_settings_version < 1)
    {
        if (snd_samplerate == 44100)
        {
            snd_samplerate = 48000;
        }
        snd_settings_version = 1;
    }
    if (snd_samplerate < 22050 || snd_samplerate > 192000)
    {
        snd_samplerate = 48000;
    }

    //!
    // @vanilla
    //
    // Disable sound effects. 
    //

    nosfx = M_CheckParm("-nosfx") > 0;

    //!
    // @vanilla
    //
    // Disable music.
    //

    nomusic = M_CheckParm("-nomusic") > 0;

    //!
    //
    // Disable substitution music packs.
    //

    nomusicpacks = M_ParmExists("-nomusicpacks");

    // Auto configure the music pack directory.
    M_SetMusicPackDir();

    // Initialize the sound and music subsystems.

    if (!nosound && !screensaver_mode)
    {
        // This is kind of a hack. If native MIDI is enabled, set up
        // the TIMIDITY_CFG environment variable here before SDL_mixer
        // is opened.

        if (!nomusic
         && (snd_musicdevice == SNDDEVICE_GENMIDI
          || snd_musicdevice == SNDDEVICE_GUS))
        {
            I_InitTimidityConfig();
        }

        if (!nosfx)
        {
            InitSfxModule(mission);

            if (sound_module == NULL && snd_sfxdevice != SNDDEVICE_NONE)
            {
                sfx_init_failed = true;
                printf("I_InitSound: no sound effects device could be "
                       "opened (snd_sfxdevice %d)\n", snd_sfxdevice);
            }
        }

        if (!nomusic)
        {
            InitMusicModule();

            // [Daniel] No SoundFont (or MIDI device) to be had: fall back
            // to the OPL synth rather than play nothing.
            if (music_module == NULL && snd_musicdevice != SNDDEVICE_NONE
             && snd_musicdevice != SNDDEVICE_SB)
            {
                fprintf(stderr, "I_InitSound: music device %d failed, "
                        "using OPL\n", snd_musicdevice);
                snd_musicdevice = SNDDEVICE_SB;
                InitMusicModule();
            }

            active_music_module = music_module;

            printf("I_InitSound: music device %d -> %s\n", snd_musicdevice,
                   music_module == NULL ? "none (music is off)" :
                   music_module == &music_opl_module ? "OPL synth" :
#ifdef _WIN32
                   music_module == &music_win_module ? "Windows MIDI" :
#endif
#ifdef HAVE_FLUIDSYNTH
                   music_module == &music_fl_module ? "FluidSynth" :
#endif
                   "SDL_mixer MIDI");
        }

        // We may also have substitute MIDIs we can load.
        if (!nomusicpacks && music_module != NULL)
        {
            music_packs_active = music_pack_module.Init();
        }
    }
    // [crispy] print the SDL audio backend
    {
	const char *driver_name = SDL_GetCurrentAudioDriver();

	fprintf(stderr, "I_InitSound: SDL audio driver is %s\n", driver_name ? driver_name : "none");
    }
}

void I_ShutdownSound(void)
{
    if (sound_module != NULL)
    {
        sound_module->Shutdown();
    }

    if (music_packs_active)
    {
        music_pack_module.Shutdown();
    }

#ifndef DISABLE_SDL2MIXER
    music_sdl_module.Shutdown();

    if (music_module == &music_sdl_module)
    {
        return;
    }
#endif

    if (music_module != NULL)
    {
        music_module->Shutdown();
    }
}

// [Daniel DOOM] Close every sound and music module and the SDL audio
// device, then open them again with the current settings (sample rate,
// output device, buffer, audio API).  The caller stops all sounds and the
// music first and restarts them afterwards.

void I_RestartSound(GameMission_t mission)
{
    I_ShutdownSound();

    // Whatever reference a module kept on the mixer or on SDL audio goes
    // too, so the device really is opened afresh.
#ifndef DISABLE_SDL2MIXER
    while (Mix_QuerySpec(NULL, NULL, NULL))
    {
        Mix_CloseAudio();
    }
#endif
    while (SDL_WasInit(SDL_INIT_AUDIO))
    {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    sound_module = NULL;
    music_module = NULL;
    active_music_module = NULL;
    music_packs_active = false;
    sfx_init_failed = false;

    I_InitSound(mission);
}

int I_GetSfxLumpNum(sfxinfo_t *sfxinfo)
{
    if (sound_module != NULL)
    {
        return sound_module->GetSfxLumpNum(sfxinfo);
    }
    else
    {
        return 0;
    }
}

void I_UpdateSound(void)
{
    if (sound_module != NULL)
    {
        sound_module->Update();
    }

    if (active_music_module != NULL && active_music_module->Poll != NULL)
    {
        active_music_module->Poll();
    }
}

static void CheckVolumeSeparation(int *vol, int *sep)
{
    if (*sep < 0)
    {
        *sep = 0;
    }
    else if (*sep > 254)
    {
        *sep = 254;
    }

    if (*vol < 0)
    {
        *vol = 0;
    }
    else if (*vol > 127)
    {
        *vol = 127;
    }
}

void I_UpdateSoundParams(int channel, int vol, int sep)
{
    if (sound_module != NULL)
    {
        CheckVolumeSeparation(&vol, &sep);
        sound_module->UpdateSoundParams(channel, vol, sep);
    }
}

int I_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep, int pitch)
{
    if (sound_module != NULL)
    {
        CheckVolumeSeparation(&vol, &sep);
        return sound_module->StartSound(sfxinfo, channel, vol, sep, pitch);
    }
    else
    {
        return 0;
    }
}

void I_StopSound(int channel)
{
    if (sound_module != NULL)
    {
        sound_module->StopSound(channel);
    }
}

boolean I_SoundIsPlaying(int channel)
{
    if (sound_module != NULL)
    {
        return sound_module->SoundIsPlaying(channel);
    }
    else
    {
        return false;
    }
}

void I_PrecacheSounds(sfxinfo_t *sounds, int num_sounds)
{
    if (sound_module != NULL && sound_module->CacheSounds != NULL)
    {
        sound_module->CacheSounds(sounds, num_sounds);
    }
}

void I_InitMusic(void)
{
}

// [Daniel] Switch the music device while the game runs. The caller
// stops the current song first and restarts it afterwards. Falls back
// to the OPL synth if the requested device cannot be opened (e.g. no
// SoundFont was found). Returns the device actually in use.

int I_ChangeMusicDevice(int device)
{
    if (music_module != NULL
#ifndef DISABLE_SDL2MIXER
     && music_module != &music_sdl_module
#endif
       )
    {
        music_module->Shutdown();
    }

    snd_musicdevice = device;
    InitMusicModule();

    if (music_module == NULL && device != SNDDEVICE_SB)
    {
        fprintf(stderr, "I_ChangeMusicDevice: device %d failed, using OPL\n",
                device);
        snd_musicdevice = SNDDEVICE_SB;
        InitMusicModule();
    }

    active_music_module = music_module;
    return snd_musicdevice;
}

// [Daniel] Which of the menu's music devices this build can use.

boolean I_MusicDeviceAvailable(int device)
{
    for (int i = 0; music_modules[i] != NULL; ++i)
    {
        if (SndDeviceInList(device, music_modules[i]->sound_devices,
                            music_modules[i]->num_sound_devices))
        {
            return true;
        }
    }
    return false;
}

void I_ShutdownMusic(void)
{

}

static int snd_musicvolume_snes = 127;

void I_SetMusicVolume(int volume)
{
#ifndef DISABLE_SDL2MIXER
    snd_musicvolume_snes = volume;
    music_snes_module.SetMusicVolume(volume);
    music_jag_module.SetMusicVolume(volume);
    music_psx_module.SetMusicVolume(volume);
#endif
    if (music_module != NULL)
    {
        music_module->SetMusicVolume(volume);

#ifndef DISABLE_SDL2MIXER
        // [crispy] always broadcast volume changes to SDL. This also covers
        // the musicpack module.
        if (music_module != &music_sdl_module)
        {
            music_sdl_module.SetMusicVolume(volume);
        }
#endif
    }
}

void I_PauseSong(void)
{
    if (active_music_module != NULL)
    {
        active_music_module->PauseMusic();
    }
}

void I_ResumeSong(void)
{
    if (active_music_module != NULL)
    {
        active_music_module->ResumeMusic();
    }
}

// Determine whether memory block is a .mid file

boolean IsMid(byte *mem, int len)
{
    return len > 4 && !memcmp(mem, "MThd", 4);
}

// Determine whether memory block is a .mus file

boolean IsMus(byte *mem, int len)
{
    return len > 4 && !memcmp(mem, "MUS\x1a", 4);
}

void *I_RegisterSong(void *data, int len)
{
#ifndef DISABLE_SDL2MIXER
    // [Daniel DOOM] A SNES Doom song: the cartridge's driver plays it.
    if (I_SNES_IsSong(data, len))
    {
        active_music_module = &music_snes_module;
        music_snes_module.SetMusicVolume(snd_musicvolume_snes);
        return music_snes_module.RegisterSong(data, len);
    }
    // [Daniel DOOM] A Jaguar Doom song, played with the cartridge's
    // instruments.
    if (I_JAG_IsSong(data, len))
    {
        active_music_module = &music_jag_module;
        music_jag_module.SetMusicVolume(snd_musicvolume_snes);
        return music_jag_module.RegisterSong(data, len);
    }
    // [Daniel DOOM] A PlayStation Doom song, played with the disc's
    // sequencer data and samples.
    if (I_PSX_IsSong(data, len))
    {
        active_music_module = &music_psx_module;
        music_psx_module.SetMusicVolume(snd_musicvolume_snes);
        return music_psx_module.RegisterSong(data, len);
    }
#endif

    // If the music pack module is active, check to see if there is a
    // valid substitution for this track. If there is, we set the
    // active_music_module pointer to the music pack module for the
    // duration of this particular track.
    if (music_packs_active)
    {
        void *handle;

        handle = music_pack_module.RegisterSong(data, len);
        if (handle != NULL)
        {
            active_music_module = &music_pack_module;
            return handle;
        }
    }


    if (!IsMid(data, len) && !IsMus(data, len))
    {
#ifndef DISABLE_SDL2MIXER
        active_music_module = &music_sdl_module;
        return active_music_module->RegisterSong(data, len);
#else
        return NULL;
#endif
    }

    // No substitution for this track, so use the main module.
    active_music_module = music_module;
    if (active_music_module != NULL)
    {
        return active_music_module->RegisterSong(data, len);
    }
    else
    {
        return NULL;
    }
}

void I_UnRegisterSong(void *handle)
{
    if (active_music_module != NULL)
    {
        active_music_module->UnRegisterSong(handle);
    }
}

void I_PlaySong(void *handle, boolean looping)
{
    if (active_music_module != NULL)
    {
        active_music_module->PlaySong(handle, looping);
    }
}

void I_StopSong(void)
{
    if (active_music_module != NULL)
    {
        active_music_module->StopSong();
    }
}

boolean I_MusicIsPlaying(void)
{
    if (active_music_module != NULL)
    {
        return active_music_module->MusicIsPlaying();
    }
    else
    {
        return false;
    }
}

void I_BindSoundVariables(void)
{
    M_BindIntVariable("snd_musicdevice",         &snd_musicdevice);
    M_BindIntVariable("snd_sfxdevice",           &snd_sfxdevice);
    M_BindIntVariable("snd_sbport",              &snd_sbport);
    M_BindIntVariable("snd_sbirq",               &snd_sbirq);
    M_BindIntVariable("snd_sbdma",               &snd_sbdma);
    M_BindIntVariable("snd_mport",               &snd_mport);
    M_BindIntVariable("snd_maxslicetime_ms",     &snd_maxslicetime_ms);
    M_BindStringVariable("snd_musiccmd",         &snd_musiccmd);
    M_BindStringVariable("snd_dmxoption",        &snd_dmxoption);
    M_BindIntVariable("snd_samplerate",          &snd_samplerate);
    M_BindStringVariable("snd_outputdevice",     &snd_outputdevice);
    M_BindStringVariable("snd_audiodriver",      &snd_audiodriver);
    M_BindIntVariable("snd_settings_version",    &snd_settings_version);
    M_BindIntVariable("snd_hrtf",                &snd_hrtf);
    M_BindIntVariable("snd_winfix",              &snd_winfix);
    M_BindIntVariable("snd_cachesize",           &snd_cachesize);
    M_BindIntVariable("opl_io_port",             &opl_io_port);
    M_BindIntVariable("snd_pitchshift",          &snd_pitchshift);

    M_BindStringVariable("music_pack_path",      &music_pack_path);
    M_BindStringVariable("timidity_cfg_path",    &timidity_cfg_path);
    M_BindStringVariable("gus_patch_path",       &gus_patch_path);
    M_BindIntVariable("gus_ram_kb",              &gus_ram_kb);
#ifdef _WIN32
    M_BindStringVariable("winmm_midi_device",    &winmm_midi_device);
    M_BindIntVariable("winmm_complevel",         &winmm_complevel);
    M_BindIntVariable("winmm_reset_type",        &winmm_reset_type);
    M_BindIntVariable("winmm_reset_delay",       &winmm_reset_delay);
#endif

#ifdef HAVE_FLUIDSYNTH
    M_BindIntVariable("fsynth_chorus_active",       &fsynth_chorus_active);
    M_BindFloatVariable("fsynth_chorus_depth",      &fsynth_chorus_depth);
    M_BindFloatVariable("fsynth_chorus_level",      &fsynth_chorus_level);
    M_BindIntVariable("fsynth_chorus_nr",           &fsynth_chorus_nr);
    M_BindFloatVariable("fsynth_chorus_speed",      &fsynth_chorus_speed);
    M_BindStringVariable("fsynth_midibankselect",   &fsynth_midibankselect);
    M_BindIntVariable("fsynth_polyphony",           &fsynth_polyphony);
    M_BindIntVariable("fsynth_reverb_active",       &fsynth_reverb_active);
    M_BindFloatVariable("fsynth_reverb_damp",       &fsynth_reverb_damp);
    M_BindFloatVariable("fsynth_reverb_level",      &fsynth_reverb_level);
    M_BindFloatVariable("fsynth_reverb_roomsize",   &fsynth_reverb_roomsize);
    M_BindFloatVariable("fsynth_reverb_width",      &fsynth_reverb_width);
    M_BindFloatVariable("fsynth_gain",              &fsynth_gain);
    M_BindStringVariable("fsynth_sf_path",          &fsynth_sf_path);
#endif // HAVE_FLUIDSYNTH

    M_BindIntVariable("use_libsamplerate",       &use_libsamplerate);
    M_BindFloatVariable("libsamplerate_scale",   &libsamplerate_scale);
}

