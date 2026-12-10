//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2015-2018 Fabian Greffrath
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
//	[crispy] Crispness menu
//

#include "crispy.h"
#include "doomstat.h"
#include "i_input.h" // [crispy] start/stop text input
#include "m_menu.h" // [crispy] M_SetDefaultDifficulty()
#include "p_local.h" // [crispy] thinkercap
#include "psx_conv.h" // [Daniel DOOM] psxmode
#include "s_sound.h"
#include "r_defs.h" // [crispy] laserpatch
#include "r_sky.h" // [crispy] R_InitSkyMap()

#include "m_crispy.h"
#include "i_touch.h" // [Daniel DOOM] touch_look
#include "m_controls.h" // [Daniel DOOM] alwaysrun
#include "i_glvideo.h" // [Daniel DOOM] hardware renderer
#include "i_joystick.h" // [Daniel DOOM] rumble
#include "i_musicsel.h" // [Daniel] music menu
#include "i_sound.h"
#include "m_misc.h"
#include "i_threads.h" // [Daniel DOOM] render threads
#include "SDL.h"

multiitem_t multiitem_bobfactor[NUM_BOBFACTORS] =
{
    {BOBFACTOR_FULL, "full"},
    {BOBFACTOR_75, "75%"},
    {BOBFACTOR_OFF, "off"},
};

multiitem_t multiitem_brightmaps[NUM_BRIGHTMAPS] =
{
    {BRIGHTMAPS_OFF, "none"},
    {BRIGHTMAPS_TEXTURES, "walls"},
    {BRIGHTMAPS_SPRITES, "items"},
    {BRIGHTMAPS_BOTH, "both"},
};

multiitem_t multiitem_coloredblood[NUM_COLOREDBLOOD] =
{
    {COLOREDBLOOD_OFF, "off"},
    {COLOREDBLOOD_BLOOD, "blood"},
    {COLOREDBLOOD_ALL, "all"}
};

multiitem_t multiitem_centerweapon[NUM_CENTERWEAPON] =
{
    {CENTERWEAPON_OFF, "off"},
    {CENTERWEAPON_CENTER, "centered"},
    {CENTERWEAPON_BOB, "bobbing"},
};

multiitem_t multiitem_coloredhud[NUM_COLOREDHUD] =
{
    {COLOREDHUD_OFF, "off"},
    {COLOREDHUD_BAR, "status bar"},
    {COLOREDHUD_TEXT, "hud texts"},
    {COLOREDHUD_BOTH, "both"},
};

multiitem_t multiitem_crosshair[NUM_CROSSHAIRS] =
{
    {CROSSHAIR_OFF, "off"},
    {CROSSHAIR_STATIC, "static"},
    {CROSSHAIR_PROJECTED, "projected"},
};

multiitem_t multiitem_crosshairtype[] =
{
    {-1, "none"},
    {0, "cross"},
    {1, "chevron"},
    {2, "dot"},
};

multiitem_t multiitem_freeaim[NUM_FREEAIMS] =
{
    {FREEAIM_AUTO, "autoaim"},
    {FREEAIM_DIRECT, "direct"},
    {FREEAIM_BOTH, "both"},
};

multiitem_t multiitem_demotimer[NUM_DEMOTIMERS] =
{
    {DEMOTIMER_OFF, "off"},
    {DEMOTIMER_RECORD, "recording"},
    {DEMOTIMER_PLAYBACK, "playback"},
    {DEMOTIMER_BOTH, "both"},
};

multiitem_t multiitem_demotimerdir[] =
{
    {0, "none"},
    {1, "forward"},
    {2, "backward"},
};

multiitem_t multiitem_freelook[NUM_FREELOOKS] =
{
    {FREELOOK_OFF, "off"},
    {FREELOOK_SPRING, "spring"},
    {FREELOOK_LOCK, "lock"},
};

multiitem_t multiitem_jump[NUM_JUMPS] =
{
    {JUMP_OFF, "off"},
    {JUMP_LOW, "low"},
    {JUMP_HIGH, "high"},
};

multiitem_t multiitem_secretmessage[NUM_SECRETMESSAGE] =
{
    {SECRETMESSAGE_OFF, "off"},
    {SECRETMESSAGE_ON, "on"},
    {SECRETMESSAGE_COUNT, "count"},
};

multiitem_t multiitem_difficulties[NUM_SKILLS] =
{
    {SKILL_HMP, "HMP"},
    {SKILL_UV, "UV"},
    {SKILL_NIGHTMARE, "NIGHTMARE"},
    {SKILL_ITYTD, "ITYTD"},
    {SKILL_HNTR, "HNTR"},
};

multiitem_t multiitem_statsformat[NUM_STATSFORMATS] =
{
    {STATSFORMAT_RATIO, "ratio"},
    {STATSFORMAT_REMAINING, "remaining"},
    {STATSFORMAT_PERCENT, "percent"},
    {STATSFORMAT_BOOLEAN, "boolean"},
};

multiitem_t multiitem_translucency[NUM_TRANSLUCENCY] =
{
    {TRANSLUCENCY_OFF, "off"},
    {TRANSLUCENCY_MISSILE, "projectiles"},
    {TRANSLUCENCY_ITEM, "items"},
    {TRANSLUCENCY_BOTH, "both"},
};

multiitem_t multiitem_sndchannels[4] =
{
    {8, "8"},
    {16, "16"},
    {32, "32"},
};

multiitem_t multiitem_widgets[NUM_WIDGETS] =
{
    {WIDGETS_OFF, "never"},
    {WIDGETS_AUTOMAP, "in Automap"},
    {WIDGETS_ALWAYS, "always"},
    {WIDGETS_STBAR, "status bar"},
};

// [Daniel DOOM] rendering resolution: lines rendered (crispy->resolution)
// and whether pixels are square (crispy->squarepixels). Doom's pixels are
// 20% taller than wide, so 900 of them fill 1080 lines on screen; the
// square ones fill a screen line for line.
#define SQUARE 0x10000
multiitem_t multiitem_resolution[NUM_RESOLUTIONS] =
{
    {200, "200 (Original)"},
    {400, "400"},
    {600, "600 (720p)"},
    {800, "800"},
    {900, "900 (1080p)"},
    {1080 | SQUARE, "1080p Square"},
    {1200, "1200 (1440p)"},
    {1440 | SQUARE, "1440p Square"},
    {1600, "1600 (1920p)"},
    {1800, "1800 (4K)"},
    {2160 | SQUARE, "4K Square"},
};

// The menu entry for the current resolution (or the nearest one below
// it, for a value set by hand in the config).
int M_ResolutionIndex(void)
{
    const int want = crispy->resolution | (crispy->squarepixels ? SQUARE : 0);
    int i;

    for (i = 0; i < NUM_RESOLUTIONS; i++)
    {
        if (multiitem_resolution[i].value == want)
        {
            return i;
        }
    }
    for (i = NUM_RESOLUTIONS - 1; i > 0; i--)
    {
        if (crispy->resolution >= (multiitem_resolution[i].value & ~SQUARE))
        {
            break;
        }
    }
    return i;
}

multiitem_t multiitem_widescreen[NUM_RATIOS] =
{
    {RATIO_ORIG, "Original"},
    {RATIO_MATCH_SCREEN, "Match screen"},
    {RATIO_16_10, "16:10"},
    {RATIO_16_9, "16:9"},
    {RATIO_21_9, "21:9"},
};

extern void AM_LevelInit (boolean reinit);
extern void EnableLoadingDisk (void);
extern void P_SegLengths (boolean contrast_only);
extern void R_InitLightTables (void);
extern void I_ReInitGraphics (int reinit);

static int hookchoice;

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

void M_CrispyToggleAutomapstats(int choice)
{
    ChangeSettingEnum(&crispy->automapstats, choice, NUM_WIDGETS);
}

void M_CrispyToggleBobfactor(int choice)
{
    ChangeSettingEnum(&crispy->bobfactor, choice, NUM_BOBFACTORS);
}

void M_CrispyToggleBrightmaps(int choice)
{
    ChangeSettingEnum(&crispy->brightmaps, choice, NUM_BRIGHTMAPS);
}

void M_CrispyToggleCenterweapon(int choice)
{
    ChangeSettingEnum(&crispy->centerweapon, choice, NUM_CENTERWEAPON);
}

void M_CrispyToggleColoredblood(int choice)
{
    thinker_t *th;

    if (gameversion == exe_chex)
    {
	return;
    }

    ChangeSettingEnum(&crispy->coloredblood, choice, NUM_COLOREDBLOOD);

    // [crispy] switch NOBLOOD flag for Lost Souls
    for (th = thinkercap.next; th && th != &thinkercap; th = th->next)
    {
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	{
		mobj_t *mobj = (mobj_t *)th;

		if (mobj->type == MT_SKULL)
		{
			if (crispy->coloredblood == COLOREDBLOOD_ALL)
			{
				mobj->flags |= MF_NOBLOOD;
			}
			else
			{
				mobj->flags &= ~MF_NOBLOOD;
			}
		}
	}
    }
}

void M_CrispyToggleColoredhud(int choice)
{
    ChangeSettingEnum(&crispy->coloredhud, choice, NUM_COLOREDHUD);
}

void M_CrispyToggleCrosshair(int choice)
{
    ChangeSettingEnum(&crispy->crosshair, choice, NUM_CROSSHAIRS);
}

void M_CrispyToggleCrosshairHealth(int choice)
{
    choice = 0;
    crispy->crosshairhealth = !crispy->crosshairhealth;
}

void M_CrispyToggleCrosshairTarget(int choice)
{
    choice = 0;
    crispy->crosshairtarget = !crispy->crosshairtarget;
}

void M_CrispyToggleCrosshairtype(int choice)
{
    if (!crispy->crosshair)
    {
	return;
    }

    ChangeSettingEnum(&crispy->crosshairtype, choice, NUM_CROSSHAIRTYPES);
}

void M_CrispyToggleDemoBar(int choice)
{
    choice = 0;
    crispy->demobar = !crispy->demobar;
}

void M_CrispyToggleDemoTimer(int choice)
{
    ChangeSettingEnum(&crispy->demotimer, choice, NUM_DEMOTIMERS);
}

void M_CrispyToggleDemoTimerDir(int choice)
{
    if (!(crispy->demotimer & DEMOTIMER_PLAYBACK))
    {
	return;
    }

    choice = 0;
    crispy->demotimerdir = !crispy->demotimerdir;
}

void M_CrispyToggleDemoUseTimer(int choice)
{
    choice = 0;
    crispy->btusetimer = !crispy->btusetimer;
}

void M_CrispyToggleExtAutomap(int choice)
{
    choice = 0;
    crispy->extautomap = !crispy->extautomap;
}

void M_CrispyToggleFlipcorpses(int choice)
{
    if (gameversion == exe_chex)
    {
	return;
    }

    choice = 0;
    crispy->flipcorpses = !crispy->flipcorpses;
}

void M_CrispyToggleFreeaim(int choice)
{
    if (!crispy->singleplayer)
    {
	return;
    }

    ChangeSettingEnum(&crispy->freeaim, choice, NUM_FREEAIMS);

    // [crispy] update the "critical" struct
    CheckCrispySingleplayer(!demorecording && !demoplayback && !netgame);
}

static void M_CrispyToggleSkyHook (void)
{
    players[consoleplayer].lookdir = 0;
    R_InitSkyMap();
}

void M_CrispyToggleFpsLimit(int choice)
{
    if (!crispy->uncapped)
    {
        return;
    }

    if (choice == 0)
    {
        crispy->fpslimit--;
    }
    else if (choice == 1)
    {
        if (crispy->fpslimit < TICRATE)
        {
            crispy->fpslimit = TICRATE;
        }
        else
        {
            crispy->fpslimit++;
        }
    }
    else if (choice == 2)
    {
        if (numeric_enter)
        {
            crispy->fpslimit = numeric_entry;
            numeric_enter = false;
            I_StopTextInput();
        }
        else
        {
            numeric_enter = true;
            I_StartTextInput(0, 0, 0, 0);
            return;
        }
    }

    if (crispy->fpslimit < TICRATE)
    {
        crispy->fpslimit = 0;
    }
    else if (crispy->fpslimit > CRISPY_FPSLIMIT_MAX)
    {
        crispy->fpslimit = CRISPY_FPSLIMIT_MAX;
    }
}

void M_CrispyToggleFreelook(int choice)
{
    ChangeSettingEnum(&crispy->freelook, choice, NUM_FREELOOKS);
    crispy->post_rendering_hook = M_CrispyToggleSkyHook;
}

void M_CrispyToggleFullsounds(int choice)
{
    int i;

    choice = 0;
    crispy->soundfull = !crispy->soundfull;

    // [crispy] weapon sound sources
    for (i = 0; i < MAXPLAYERS; i++)
    {
	if (playeringame[i])
	{
	    players[i].so = Crispy_PlayerSO(i);
	}
    }
}

static void M_CrispyToggleHiresHook (void)
{
    // [Daniel DOOM] cycle through every resolution, not just on/off
    int i = M_ResolutionIndex();

    ChangeSettingEnum(&i, hookchoice, NUM_RESOLUTIONS);
    crispy->resolution = multiitem_resolution[i].value & ~SQUARE;
    crispy->squarepixels = (multiitem_resolution[i].value & SQUARE) != 0;

    // [crispy] re-initialize framebuffers, textures and renderer
    I_ReInitGraphics(REINIT_FRAMEBUFFERS | REINIT_TEXTURES | REINIT_ASPECTRATIO);
    // [crispy] re-calculate framebuffer coordinates
    R_ExecuteSetViewSize();
    // [crispy] re-draw bezel
    R_FillBackScreen();
    // [crispy] re-calculate disk icon coordinates
    EnableLoadingDisk();
    // [crispy] re-calculate automap coordinates
    AM_LevelInit(true);
}

void M_CrispyToggleHires(int choice)
{
    hookchoice = choice;

    crispy->post_rendering_hook = M_CrispyToggleHiresHook;
}

// [Daniel DOOM] hardware renderer
multiitem_t multiitem_renderer[2] =
{
    {0, "Software"},
    {1, "Hardware"},
};

multiitem_t multiitem_renderscale[NUM_RENDERSCALES] =
{
    {50, "50%"},
    {75, "75%"},
    {100, "100%"},
    {150, "150%"},
    {200, "200%"},
};

int M_RenderScaleIndex(void)
{
    int i;

    for (i = NUM_RENDERSCALES - 1; i > 0; --i)
    {
        if (gl_render_scale >= multiitem_renderscale[i].value)
        {
            break;
        }
    }
    return i;
}

// Takes effect the next time the game starts (the window has to be
// created for OpenGL).
void M_CrispyToggleRenderer(int choice)
{
    ChangeSettingEnum(&vid_hardware, choice, 2);
}

void M_CrispyToggleRenderScale(int choice)
{
    int index = M_RenderScaleIndex();

    ChangeSettingEnum(&index, choice, NUM_RENDERSCALES);
    gl_render_scale = multiitem_renderscale[index].value;
    I_GL_SetRenderScale(gl_render_scale);
}

// [Daniel DOOM] hardware renderer look: each part on its own
multiitem_t multiitem_glcolor[2] = {{0, "Doom Palette"}, {1, "True Color"}};
multiitem_t multiitem_glfilter[4] =
{
    {0, "Sharp"}, {1, "Sharp, Mipmapped"}, {2, "Bilinear"}, {3, "Trilinear"},
};
multiitem_t multiitem_glaniso[5] =
{
    {1, "Off"}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"},
};
multiitem_t multiitem_gllight[2] = {{0, "Banded"}, {1, "Smooth"}};
multiitem_t multiitem_glpitch[2] = {{0, "Sheared"}, {1, "True 3D"}};
multiitem_t multiitem_glsky[2] = {{0, "Tiled"}, {1, "Dome"}};
multiitem_t multiitem_gllift[2] = {{0, "Sunk"}, {1, "Lifted"}};

int M_GLAnisoIndex(void)
{
    int i;

    for (i = 4; i > 0 && gl_anisotropy < multiitem_glaniso[i].value; --i);
    return i;
}

void M_CrispyToggleGLColor(int choice)
{
    ChangeSettingEnum(&gl_true_color, choice, 2);
}

void M_CrispyToggleGLFilter(int choice)
{
    ChangeSettingEnum(&gl_texture_filter, choice, 4);
}

void M_CrispyToggleGLAniso(int choice)
{
    int index = M_GLAnisoIndex();

    ChangeSettingEnum(&index, choice, 5);
    gl_anisotropy = multiitem_glaniso[index].value;
}

void M_CrispyToggleGLLight(int choice)
{
    ChangeSettingEnum(&gl_smooth_light, choice, 2);
}

void M_CrispyToggleGLPitch(int choice)
{
    ChangeSettingEnum(&gl_true_pitch, choice, 2);
}

void M_CrispyToggleGLSky(int choice)
{
    ChangeSettingEnum(&gl_sky_dome, choice, 2);
}

void M_CrispyToggleGLSpriteLift(int choice)
{
    ChangeSettingEnum(&gl_sprite_lift, choice, 2);
}

// [Daniel DOOM] gamepad haptic feedback strength
multiitem_t multiitem_rumble[4] =
{
    {0, "Off"},
    {1, "Low"},
    {2, "Medium"},
    {3, "Full"},
};

// [Daniel DOOM]
void M_CrispyToggleShowFPS(int choice)
{
    choice = 0;
    crispy->showfps = !crispy->showfps;
}

void M_CrispyToggleTouchLook(int choice)
{
    choice = 0;
    touch_look = !touch_look;
}

void M_CrispyToggleRumble(int choice)
{
    ChangeSettingEnum(&joystick_rumble, choice, 4);
    if (joystick_rumble)
    {
        I_Rumble(0.6f, 0.6f, 200);  // let the player feel the new strength
    }
    else
    {
        I_StopRumble();
    }
}

// [Daniel DOOM] DualSense adaptive triggers (off at once; on from the
// next frame in a level)
void M_CrispyToggleTriggers(int choice)
{
    choice = 0;
    joystick_triggers = !joystick_triggers;
    if (!joystick_triggers)
    {
        I_SetTriggerEffects(NULL, NULL);
    }
}

// [Daniel DOOM] random pitch variation of sound effects, as in Doom 1.1
// and 1.2 (uses the menu random numbers, so demos stay in sync)
void M_CrispyTogglePitchShift(int choice)
{
    choice = 0;
    snd_pitchshift = !snd_pitchshift;
}

// [Daniel DOOM]
void M_CrispyToggleAlwaysRun(int choice)
{
    choice = 0;
    alwaysrun = !alwaysrun;
}

void M_CrispyToggleJumping(int choice)
{
    if (!crispy->singleplayer)
    {
	return;
    }

    ChangeSettingEnum(&crispy->jump, choice, NUM_JUMPS);

    // [crispy] update the "critical" struct
    CheckCrispySingleplayer(!demorecording && !demoplayback && !netgame);
}

void M_CrispyToggleLeveltime(int choice)
{
    ChangeSettingEnum(&crispy->leveltime, choice, NUM_WIDGETS - 1);
}

void M_CrispyToggleMouseLook(int choice)
{
    choice = 0;
    crispy->mouselook = !crispy->mouselook;

    crispy->post_rendering_hook = M_CrispyToggleSkyHook;
}

void M_CrispyToggleNeghealth(int choice)
{
    choice = 0;
    crispy->neghealth = !crispy->neghealth;
}

void M_CrispyToggleDefaultSkill(int choice)
{
    ChangeSettingEnum(&crispy->defaultskill, choice, NUM_SKILLS);
    M_SetDefaultDifficulty();
}

void M_CrispyToggleOverunder(int choice)
{
    if (!crispy->singleplayer)
    {
	return;
    }

    choice = 0;
    crispy->overunder = !crispy->overunder;

    // [crispy] update the "critical" struct
    CheckCrispySingleplayer(!demorecording && !demoplayback && !netgame);
}

void M_CrispyTogglePitch(int choice)
{
    choice = 0;
    crispy->pitch = !crispy->pitch;

    crispy->post_rendering_hook = M_CrispyToggleSkyHook;
}

void M_CrispyTogglePlayerCoords(int choice)
{
    // [crispy] disable "always" setting
    ChangeSettingEnum(&crispy->playercoords, choice, NUM_WIDGETS - 2);
}

void M_CrispyToggleSecretmessage(int choice)
{
    ChangeSettingEnum(&crispy->secretmessage, choice, NUM_SECRETMESSAGE);
}

void M_CrispyToggleSmoothScaling(int choice)
{
    choice = 0;
    smooth_pixel_scaling = !smooth_pixel_scaling;
}

static void M_CrispyToggleSmoothLightingHook (void)
{
    crispy->smoothlight = !crispy->smoothlight;

#ifdef CRISPY_TRUECOLOR
    // [crispy] re-calculate amount of colormaps and light tables
    R_InitColormaps();
#endif
    // [crispy] re-calculate the zlight[][] array
    R_InitLightTables();
    // [crispy] re-calculate the scalelight[][] array
    R_ExecuteSetViewSize();
    // [crispy] re-calculate fake contrast
    P_SegLengths(true);
}

void M_CrispyToggleSmoothLighting(int choice)
{
    choice = 0;

    crispy->post_rendering_hook = M_CrispyToggleSmoothLightingHook;
}

void M_CrispyToggleSmoothMap(int choice)
{
    choice = 0;
    crispy->smoothmap = !crispy->smoothmap;
    // Update function pointer used to draw lines
    AM_LevelInit(true);
}


void M_CrispyToggleSndChannels(int choice)
{
    S_UpdateSndChannels(choice);
}

void M_CrispyToggleSoundfixes(int choice)
{
    choice = 0;
    crispy->soundfix = !crispy->soundfix;
}

void M_CrispyToggleSoundMono(int choice)
{
    choice = 0;
    crispy->soundmono = !crispy->soundmono;

    S_UpdateStereoSeparation();
}

// [Daniel] Doom picks a zombieman's or sergeant's sight and death sound
// at random from the same three, so in voice mods one character speaks
// the other's lines. With this on, the zombieman keeps the first sound
// and the sergeant and chaingunner share the other two.
void M_CrispyToggleOwnVoices(int choice)
{
    choice = 0;
    crispy->ownvoices = !crispy->ownvoices;
}

// [Daniel DOOM] PlayStation Doom: the world at the PlayStation's 15 tics
// a second, with its own speeds; at once in a level, never in demos or
// multiplayer.
void M_CrispyTogglePSXTiming(int choice)
{
    choice = 0;
    if (!psxmode)
    {
        return;
    }
    psx_timing = !psx_timing;
    if (gamestate == GS_LEVEL)
    {
        PSX_ApplyTiming(!demoplayback && !demorecording && !netgame);
    }
}

void M_CrispyToggleStatsFormat(int choice)
{
    ChangeSettingEnum(&crispy->statsformat, choice, NUM_STATSFORMATS);
}

void M_CrispyToggleTranslucency(int choice)
{
    ChangeSettingEnum(&crispy->translucency, choice, NUM_TRANSLUCENCY);
}

void M_CrispyToggleUncapped(int choice)
{
    choice = 0;

    crispy->uncapped = !crispy->uncapped;
}

void M_CrispyToggleVsyncHook (void)
{
    crispy->vsync = !crispy->vsync;

    I_ToggleVsync();
}

void M_CrispyToggleVsync(int choice)
{
    choice = 0;

    if (force_software_renderer)
    {
	return;
    }

    crispy->post_rendering_hook = M_CrispyToggleVsyncHook;
}

static void M_CrispyToggleWidescreenHook (void)
{
    ChangeSettingEnum(&crispy->widescreen, hookchoice, NUM_RATIOS);

    // [crispy] no need to re-init when switching from wide to compact
    {
	// [crispy] re-initialize framebuffers, textures and renderer
	I_ReInitGraphics(REINIT_FRAMEBUFFERS | REINIT_TEXTURES | REINIT_ASPECTRATIO);
	// [crispy] re-calculate framebuffer coordinates
	R_ExecuteSetViewSize();
	// [crispy] re-draw bezel
	R_FillBackScreen();
	// [crispy] re-calculate disk icon coordinates
	EnableLoadingDisk();
	// [crispy] re-calculate automap coordinates
	AM_LevelInit(true);
    }
}

// [Daniel DOOM] field of view in steps of 5 degrees, 60 to 130
void M_CrispyToggleFov(int choice)
{
    int fov = R_FieldOfView();

    if (choice == 0)
    {
        fov = fov <= 60 ? 130 : fov - 5;
    }
    else
    {
        fov = fov >= 130 ? 60 : fov + 5;
    }
    crispy->fov = fov;
    setsizeneeded = true;
}

void M_CrispyToggleWidescreen(int choice)
{
    hookchoice = choice;

    crispy->post_rendering_hook = M_CrispyToggleWidescreenHook;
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

    S_ChangeMusicDevice(music_devices[index]);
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
        S_ChangeMusicDevice(SNDDEVICE_FSYNTH);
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
        S_ChangeMusicDevice(SNDDEVICE_FSYNTH);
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
        S_ChangeMusicDevice(SNDDEVICE_GENMIDI);
    }
#endif
}

multiitem_t multiitem_midireset[4] =
{
    {0, "None"},
    {1, "GM"},
    {2, "GS (SC-55)"},
    {3, "XG"},
};

void M_CrispyToggleMidiReset(int choice)
{
#ifdef _WIN32
    ChangeSettingEnum(&winmm_reset_type, choice, arrlen(multiitem_midireset));

    if (snd_musicdevice == SNDDEVICE_GENMIDI)
    {
        S_ChangeMusicDevice(SNDDEVICE_GENMIDI);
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
        S_ChangeMusicDevice(snd_musicdevice);
    }
}

// [Daniel DOOM] Threads drawing the software view: Auto (one per core),
// then a fixed number. Takes effect on the next frame.
static const int renderthreads[] = {0, 1, 2, 3, 4, 6, 8, 12, 16};
#define NUM_RENDERTHREADS arrlen(renderthreads)

void M_CrispyToggleRenderThreads(int choice)
{
    int i;

    for (i = 0; i < NUM_RENDERTHREADS - 1; i++)
    {
        if (renderthreads[i] >= crispy->renderthreads)
        {
            break;
        }
    }
    i = (i + (choice ? 1 : NUM_RENDERTHREADS - 1)) % NUM_RENDERTHREADS;
    crispy->renderthreads = renderthreads[i];
}

const char *M_RenderThreadsName(void)
{
    static char name[24];

    if (!I_ThreadsAvailable())
    {
        return "1 (no threads here)";
    }
    if (crispy->renderthreads <= 0)
    {
        M_snprintf(name, sizeof(name), "Auto (%d)", SDL_GetCPUCount());
    }
    else
    {
        M_snprintf(name, sizeof(name), "%d", crispy->renderthreads);
    }
    return name;
}

// [Daniel] Takes effect the next time a map is loaded.
void M_CrispyToggleMapFixes(int choice)
{
    choice = 0;
    crispy->mapfixes = !crispy->mapfixes;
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
    S_RestartAudio();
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
    S_RestartAudio();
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
    S_RestartAudio();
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
    S_RestartAudio();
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
