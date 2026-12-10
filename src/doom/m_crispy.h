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

#ifndef __M_CRISPY__
#define __M_CRISPY__

#include "i_video.h"

typedef struct
{
    int value;
    const char *name;
} multiitem_t;

extern multiitem_t multiitem_bobfactor[NUM_BOBFACTORS];

// [Daniel DOOM] hardware renderer
#define NUM_RENDERSCALES 5
extern multiitem_t multiitem_renderer[2];
extern multiitem_t multiitem_renderscale[NUM_RENDERSCALES];
extern multiitem_t multiitem_glcolor[2];
extern multiitem_t multiitem_glfilter[4];
extern multiitem_t multiitem_glaniso[5];
extern multiitem_t multiitem_gllight[2];
extern multiitem_t multiitem_glpitch[2];
extern multiitem_t multiitem_glsky[2];
extern multiitem_t multiitem_gllift[2];
int M_GLAnisoIndex(void);
void M_CrispyToggleGLColor(int choice);
void M_CrispyToggleGLFilter(int choice);
void M_CrispyToggleGLAniso(int choice);
void M_CrispyToggleGLLight(int choice);
void M_CrispyToggleGLPitch(int choice);
void M_CrispyToggleGLSky(int choice);
void M_CrispyToggleGLSpriteLift(int choice);
extern multiitem_t multiitem_rumble[4];
extern int vid_hardware;
extern int gl_render_scale;
int M_RenderScaleIndex(void);
extern multiitem_t multiitem_brightmaps[NUM_BRIGHTMAPS];
extern multiitem_t multiitem_coloredblood[NUM_COLOREDBLOOD];
extern multiitem_t multiitem_centerweapon[NUM_CENTERWEAPON];
extern multiitem_t multiitem_coloredhud[NUM_COLOREDHUD];
extern multiitem_t multiitem_crosshair[NUM_CROSSHAIRS];
extern multiitem_t multiitem_crosshairtype[];
extern multiitem_t multiitem_freeaim[NUM_FREEAIMS];
extern multiitem_t multiitem_demotimer[NUM_DEMOTIMERS];
extern multiitem_t multiitem_demotimerdir[];
extern multiitem_t multiitem_freelook[NUM_FREELOOKS];
extern multiitem_t multiitem_jump[NUM_JUMPS];
extern multiitem_t multiitem_sndchannels[4];
extern multiitem_t multiitem_secretmessage[NUM_SECRETMESSAGE];
extern multiitem_t multiitem_statsformat[NUM_STATSFORMATS];
extern multiitem_t multiitem_translucency[NUM_TRANSLUCENCY];
extern multiitem_t multiitem_widgets[NUM_WIDGETS];
extern multiitem_t multiitem_widescreen[NUM_RATIOS];
#define NUM_RESOLUTIONS 11
extern multiitem_t multiitem_resolution[NUM_RESOLUTIONS];
extern int M_ResolutionIndex(void);
extern multiitem_t multiitem_difficulties[NUM_SKILLS];

extern void M_CrispyToggleAutomapstats(int choice);
extern void M_CrispyToggleBobfactor(int choice);
extern void M_CrispyToggleBrightmaps(int choice);
extern void M_CrispyToggleCenterweapon(int choice);
extern void M_CrispyToggleColoredblood(int choice);
extern void M_CrispyToggleColoredhud(int choice);
extern void M_CrispyToggleCrosshair(int choice);
extern void M_CrispyToggleCrosshairHealth(int choice);
extern void M_CrispyToggleCrosshairTarget(int choice);
extern void M_CrispyToggleCrosshairtype(int choice);
extern void M_CrispyToggleDemoBar(int choice);
extern void M_CrispyToggleDemoTimer(int choice);
extern void M_CrispyToggleDemoTimerDir(int choice);
extern void M_CrispyToggleDemoUseTimer(int choice);
extern void M_CrispyToggleExtAutomap(int choice);
extern void M_CrispyToggleFlipcorpses(int choice);
extern void M_CrispyToggleFreeaim(int choice);
extern void M_CrispyToggleFreelook(int choice);
extern void M_CrispyToggleFullsounds(int choice);
extern void M_CrispyToggleFpsLimit(int choice);
extern void M_CrispyToggleHires(int choice);
extern void M_CrispyToggleAlwaysRun(int choice);
extern void M_CrispyToggleRenderer(int choice);
extern void M_CrispyTogglePitchShift(int choice);
extern void M_CrispyToggleRumble(int choice);
extern void M_CrispyToggleTriggers(int choice);
void M_CrispyToggleShowFPS(int choice);
void M_CrispyToggleTouchLook(int choice);
extern multiitem_t multiitem_midireset[4];
extern int M_MusicDeviceIndex(void);
extern const char *M_MusicDeviceName(void);
extern boolean M_OPL3Enabled(void);
extern void M_CrispyToggleMusicDevice(int choice);
extern void M_CrispyToggleSoundFont(int choice);
extern void M_CrispyToggleSoundFontFx(int choice);
extern void M_CrispyToggleMidiOut(int choice);
extern void M_CrispyToggleMidiReset(int choice);
extern void M_CrispyToggleOPLChip(int choice);
extern void M_CrispyToggleSampleRate(int choice);
extern const char *M_SampleRateName(void);
extern void M_CrispyToggleAudioBuffer(int choice);
extern const char *M_AudioBufferName(void);
extern void M_CrispyToggleOutputDevice(int choice);
extern const char *M_OutputDeviceName(void);
extern void M_CrispyToggleAudioDriver(int choice);
extern void M_CrispyToggleHRTF(int choice);
extern const char *M_AudioDriverName(void);
extern const char *M_AudioDeviceFormat(void);
extern void M_CrispyToggleMapFixes(int choice);
extern void M_CrispyToggleRenderThreads(int choice);
extern const char *M_RenderThreadsName(void);
extern void M_CrispyToggleRenderScale(int choice);
extern void M_CrispyToggleJumping(int choice);
extern void M_CrispyToggleLeveltime(int choice);
extern void M_CrispyToggleMouseLook(int choice);
extern void M_CrispyToggleNeghealth(int choice);
extern void M_CrispyToggleDefaultSkill(int choice);
extern void M_CrispyToggleOverunder(int choice);
extern void M_CrispyTogglePitch(int choice);
extern void M_CrispyTogglePlayerCoords(int choice);
extern void M_CrispyToggleSecretmessage(int choice);
extern void M_CrispyToggleSmoothLighting(int choice);
extern void M_CrispyToggleSmoothMap(int choice);
extern void M_CrispyToggleSmoothScaling(int choice);
extern void M_CrispyToggleSndChannels(int choice);
extern void M_CrispyToggleSoundfixes(int choice);
extern void M_CrispyToggleSoundMono(int choice);
extern void M_CrispyToggleOwnVoices(int choice);
extern void M_CrispyTogglePSXTiming(int choice);
extern void M_CrispyToggleStatsFormat(int choice);
extern void M_CrispyToggleTranslucency(int choice);
extern void M_CrispyToggleUncapped(int choice);
extern void M_CrispyToggleVsync(int choice);
extern void M_CrispyToggleWidescreen(int choice);
extern void M_CrispyToggleFov(int choice);

#endif
