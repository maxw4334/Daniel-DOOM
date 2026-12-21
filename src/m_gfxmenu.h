//
// [Daniel DOOM] The graphics settings the games' menus share: the
// renderer and the hardware renderer's look.  Each has a toggle
// (dir 1: next, anything else: previous) and a name for the menu.
//

#ifndef __M_GFXMENU__
#define __M_GFXMENU__

void M_GfxToggleRenderer(int dir);      // takes effect on restart
const char *M_GfxRendererName(void);    // what is set, and if it waits

void M_GfxToggleRenderScale(int dir);
const char *M_GfxRenderScaleName(void);
int M_GfxRenderScaleIndex(void);

void M_GfxToggleColor(int dir);
const char *M_GfxColorName(const char *palette); // "Doom Palette" ...

void M_GfxToggleFilter(int dir);
const char *M_GfxFilterName(void);

void M_GfxToggleAniso(int dir);
const char *M_GfxAnisoName(void);
int M_GfxAnisoIndex(void);

void M_GfxToggleLight(int dir);
const char *M_GfxLightName(void);

void M_GfxTogglePitch(int dir);
const char *M_GfxPitchName(void);

void M_GfxToggleSky(int dir);
const char *M_GfxSkyName(void);

void M_GfxToggleLift(int dir);
const char *M_GfxLiftName(void);

void M_GfxToggleRenderThreads(int dir); // software renderer threads
const char *M_GfxRenderThreadsName(void);

// the display: Vulkan presenter and HDR
void M_GfxToggleVulkan(int dir);        // takes effect on restart
const char *M_GfxVulkanName(void);
void M_GfxToggleHDR(int dir);
const char *M_GfxHDRName(void);
const char *M_GfxDisplayName(void);     // what the display gets now
void M_GfxTogglePaperWhite(int dir);
const char *M_GfxPaperWhiteName(void);
void M_GfxTogglePeak(int dir);
const char *M_GfxPeakName(void);
void M_GfxToggleSaturation(int dir);
void M_GfxToggleBlack(int dir);
const char *M_GfxBlackName(void);
void M_GfxToggleHud(int dir);
const char *M_GfxHudName(void);
const char *M_GfxSaturationName(void);

#endif
