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
// DESCRIPTION:
//	DOOM graphics stuff for SDL.
//


#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#include "SDL_opengl.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "crispy.h"

#include "config.h"
#include "d_loop.h"
#include "deh_str.h"
#include "doomtype.h"
#include "i_input.h"
#include "i_joystick.h"
#include "i_system.h"
#include "i_timer.h"
#include "i_glvideo.h" // [Daniel DOOM] hardware renderer
#include "i_vkvideo.h" // [Daniel DOOM] Vulkan presenter (HDR)
#include "i_touch.h" // [Daniel DOOM] on-screen touch controls
#include "i_threads.h"
#include "i_video.h"
#include "net_client.h"
#include "m_argv.h"
#include "m_config.h"
#include "m_misc.h"
#include "tables.h"
#include "v_diskicon.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

int SCREENWIDTH, SCREENHEIGHT, SCREENHEIGHT_4_3;
int SQUAREPIXELS; // [Daniel DOOM]
int NONWIDEWIDTH; // [crispy] non-widescreen SCREENWIDTH
int WIDESCREENDELTA; // [crispy] horizontal widescreen offset

// These are (1) the window (or the full screen) that our game is rendered to
// and (2) the renderer that scales the texture (see below) into this window.

static SDL_Window *screen;
static SDL_Renderer *renderer;

// Window title

static const char *window_title = "";

// [Daniel DOOM] which renderer runs, shown in the title bar
static char renderer_label[256] = "Software";

// These are (1) the 320x200x8 paletted buffer that we draw to (i.e. the one
// that holds I_VideoBuffer), (2) the 320x200x32 RGBA intermediate buffer that
// we blit the former buffer to, (3) the intermediate 320x200 texture that we
// load the RGBA buffer to and that we render into another texture (4) which
// is upscaled by an integer factor UPSCALE using "nearest" scaling and which
// in turn is finally rendered to screen using "linear" scaling.

#ifndef CRISPY_TRUECOLOR
static SDL_Surface *screenbuffer = NULL;
#endif
static SDL_Surface *argbbuffer = NULL;
static SDL_Texture *texture = NULL;
static SDL_Texture *texture_upscaled = NULL;

#ifndef CRISPY_TRUECOLOR
static SDL_Rect blit_rect = {
    0,
    0,
    MAXWIDTH,
    MAXHEIGHT
};
#endif

// palette

#ifdef CRISPY_TRUECOLOR
static SDL_Texture *curpane = NULL;
static SDL_Texture *redpane = NULL;
static SDL_Texture *yelpane = NULL;
static SDL_Texture *grnpane = NULL;
// Hexen exclusive color panes
static SDL_Texture *grnspane = NULL;
static SDL_Texture *bluepane = NULL;
static SDL_Texture *graypane = NULL;
static SDL_Texture *orngpane = NULL;
static int pane_alpha;
extern pixel_t* pal_color; // [crispy] evil hack to get FPS dots working as in Vanilla
#else
static SDL_Color palette[256];
#endif
static boolean palette_to_set;

// display has been set up?

static boolean initialized = false;

// disable mouse?

static boolean nomouse = false;
int usemouse = 1;

// Save screenshots in PNG format.

int png_screenshots = 1; // [crispy]

// SDL video driver name

char *video_driver = "";

// Window position:

char *window_position = "center";

// SDL display number on which to run.

int video_display = 0;

// Screen width and height, from configuration file.

int window_width = 800;
int window_height = 600;

// Fullscreen mode, 0x0 for SDL_WINDOW_FULLSCREEN_DESKTOP.

int fullscreen_width = 0, fullscreen_height = 0;

// Maximum number of pixels to use for intermediate scale buffer.

static int max_scaling_buffer_pixels = 16000000;

// Run in full screen mode?  (int type for config code)

int fullscreen = true;

// [Daniel DOOM] fullscreen that takes the display over (a mode change at
// the desktop's own size and refresh rate) instead of a borderless window
int fullscreen_exclusive = false;

// Aspect ratio correction mode

int aspect_ratio_correct = true;
static int actualheight;

// Smooth pixel scaling
int smooth_pixel_scaling = true;

// Force integer scales for resolution-independent rendering

int integer_scaling = false;

// VGA Porch palette change emulation

int vga_porch_flash = false;

// Force software rendering, for systems which lack effective hardware
// acceleration

int force_software_renderer = false;

// [Daniel DOOM] Hardware (OpenGL) renderer: 0 = software, 1 = hardware.
// The 3D view's resolution is gl_render_scale percent of the window's.
int vid_hardware = 1;
int gl_render_scale = 100;
static boolean gl_unavailable;
static boolean vk_unavailable;

// [Daniel DOOM] the software renderer's frame goes to the screen through
// Vulkan (with HDR) when it can
static boolean WantVulkan(void)
{
    //!
    // @category video
    //
    // Show the software renderer's frames without Vulkan.
    //
    return vid_vulkan && !vk_unavailable && !M_ParmExists("-novulkan");
}

// -hardware / -software override the setting for this run only.
static boolean WantHardware(void)
{
#if defined(__EMSCRIPTEN__)
    // OpenGL 3.3 is a desktop API; browsers have OpenGL ES.
    return false;
#endif
#if defined(__ANDROID__)
    // [Daniel DOOM] phones have Vulkan (not desktop OpenGL): the hardware
    // renderer runs there when Vulkan does
    if (!vid_vulkan || M_ParmExists("-novulkan") || M_ParmExists("-software"))
    {
        return false;
    }
#endif
    //!
    // @category video
    //
    // Draw the 3D view with OpenGL (hardware renderer).
    //
    if (M_ParmExists("-hardware"))
    {
        return !gl_unavailable;
    }

    //!
    // @category video
    //
    // Draw the 3D view in software.
    //
    if (M_ParmExists("-software"))
    {
        return false;
    }
    return vid_hardware && !gl_unavailable;
}

// Time to wait for the screen to settle on startup before starting the
// game (ms)

static int startup_delay = 1000;

// Grab the mouse? (int type for config code). nograbmouse_override allows
// this to be temporarily disabled via the command line.

static int grabmouse = true;
static boolean nograbmouse_override = false;

// The screen buffer; this is modified to draw things to the screen

pixel_t *I_VideoBuffer = NULL;

// If true, game is running as a screensaver

boolean screensaver_mode = false;

// Flag indicating whether the screen is currently visible:
// when the screen isnt visible, don't render the screen

boolean screenvisible = true;

// If true, we display dots at the bottom of the screen to 
// indicate FPS.

static boolean display_fps_dots;

// If this is true, the screen is rendered but not blitted to the
// video buffer.

static boolean noblit;

// Callback function to invoke to determine whether to grab the 
// mouse pointer.

static grabmouse_callback_t grabmouse_callback = NULL;

// Does the window currently have focus?

static boolean window_focused = true;

// Window resize state.

static boolean need_resize = false;
static unsigned int last_resize_time;
#define RESIZE_DELAY 500

// Gamma correction level to use

int usegamma = 0;

// Joystick/gamepad hysteresis
unsigned int joywait = 0;

// Icon RGB data and dimensions
static const unsigned int *icon_data;
static int icon_w;
static int icon_h;

static boolean MouseShouldBeGrabbed()
{
    // never grab the mouse when in screensaver mode
   
    if (screensaver_mode)
        return false;

    // if the window doesn't have focus, never grab it

    if (!window_focused)
        return false;

    // always grab the mouse when full screen (dont want to 
    // see the mouse pointer)

    if (fullscreen)
        return true;

    // Don't grab the mouse if mouse input is disabled

    if (!usemouse || nomouse)
        return false;

    // if we specify not to grab the mouse, never grab

    if (nograbmouse_override || !grabmouse)
        return false;

    // Invoke the grabmouse callback function to determine whether
    // the mouse should be grabbed

    if (grabmouse_callback != NULL)
    {
        return grabmouse_callback();
    }
    else
    {
        return true;
    }
}

void I_SetGrabMouseCallback(grabmouse_callback_t func)
{
    grabmouse_callback = func;
}

// Set the variable controlling FPS dots.

void I_DisplayFPSDots(boolean dots_on)
{
    display_fps_dots = dots_on;
}

static void SetShowCursor(boolean show)
{
    if (!screensaver_mode)
    {
        // When the cursor is hidden, grab the input.
        // Relative mode implicitly hides the cursor.
        SDL_SetRelativeMouseMode(!show);
        SDL_GetRelativeMouseState(NULL, NULL);
    }
}

void I_ShutdownGraphics(void)
{
    if (initialized)
    {
        SetShowCursor(true);

        SDL_FreeSurface(argbbuffer);
#ifndef CRISPY_TRUECOLOR
        SDL_FreeSurface(screenbuffer);
#endif
        SDL_DestroyTexture(texture_upscaled);
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        I_GL_Shutdown();
        I_VK_Shutdown();
        SDL_DestroyWindow(screen);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);

        initialized = false;
    }
}



//
// I_StartFrame
//
void I_StartFrame (void)
{
    // er?

}

// Adjust window_width / window_height variables to be an an aspect
// ratio consistent with the aspect_ratio_correct variable.
static void AdjustWindowSize(void)
{
    if (aspect_ratio_correct || integer_scaling)
    {
        static int old_v_w, old_v_h;

        if (old_v_w > 0 && old_v_h > 0)
        {
          int rendered_height;

          // rendered height does not necessarily match window height
          if (window_height * old_v_w > window_width * old_v_h)
            rendered_height = (window_width * old_v_h + old_v_w - 1) / old_v_w;
          else
            rendered_height = window_height;

          window_width = rendered_height * SCREENWIDTH / actualheight;
        }

        old_v_w = SCREENWIDTH;
        old_v_h = actualheight;
#if 0
        if (window_width * actualheight <= window_height * SCREENWIDTH)
        {
            // We round up window_height if the ratio is not exact; this leaves
            // the result stable.
            window_height = (window_width * actualheight + SCREENWIDTH - 1) / SCREENWIDTH;
        }
        else
        {
            window_width = window_height * SCREENWIDTH / actualheight;
        }
#endif
    }
}

static void HandleWindowEvent(SDL_WindowEvent *event)
{
    int i;

    switch (event->event)
    {
#if 0 // SDL2-TODO
        case SDL_ACTIVEEVENT:
            // need to update our focus state
            UpdateFocus();
            break;
#endif
        case SDL_WINDOWEVENT_EXPOSED:
            palette_to_set = true;
            break;

        case SDL_WINDOWEVENT_RESIZED:
            need_resize = true;
            last_resize_time = SDL_GetTicks();
            break;

        // Don't render the screen when the window is minimized:

        case SDL_WINDOWEVENT_MINIMIZED:
            screenvisible = false;
            break;

        case SDL_WINDOWEVENT_MAXIMIZED:
        case SDL_WINDOWEVENT_RESTORED:
            screenvisible = true;
            break;

        // Update the value of window_focused when we get a focus event
        //
        // We try to make ourselves be well-behaved: the grab on the mouse
        // is removed if we lose focus (such as a popup window appearing),
        // and we dont move the mouse around if we aren't focused either.

        case SDL_WINDOWEVENT_FOCUS_GAINED:
            window_focused = true;
            break;

        case SDL_WINDOWEVENT_FOCUS_LOST:
            window_focused = false;
            break;

        // We want to save the user's preferred monitor to use for running the
        // game, so that next time we're run we start on the same display. So
        // every time the window is moved, find which display we're now on and
        // update the video_display config variable.

        case SDL_WINDOWEVENT_MOVED:
            i = SDL_GetWindowDisplayIndex(screen);
            if (i >= 0)
            {
                video_display = i;
            }
            break;

        default:
            break;
    }
}

static boolean ToggleFullScreenKeyShortcut(SDL_Keysym *sym)
{
    Uint16 flags = (KMOD_LALT | KMOD_RALT);
#if defined(__MACOSX__)
    flags |= (KMOD_LGUI | KMOD_RGUI);
#endif
    return (sym->scancode == SDL_SCANCODE_RETURN || 
            sym->scancode == SDL_SCANCODE_KP_ENTER) && (sym->mod & flags) != 0;
}

// [Daniel DOOM] 0 windowed, 1 fullscreen (borderless), 2 exclusive
int I_GetDisplayMode(void)
{
    return !fullscreen ? 0 : fullscreen_exclusive ? 2 : 1;
}

static boolean ExclusiveSize(void)
{
    return fullscreen_exclusive
        || fullscreen_width != 0 || fullscreen_height != 0;
}

// [Daniel DOOM] The fastest refresh rate a display offers at a mode's
// size. The desktop mode can report less than the panel runs at: with
// Windows' Dynamic refresh rate on, a 120 Hz screen reports 60.
static void FastestRefresh(int display, SDL_DisplayMode *dm)
{
    int i, n = SDL_GetNumDisplayModes(display);

    for (i = 0; i < n; i++)
    {
        SDL_DisplayMode m;

        if (SDL_GetDisplayMode(display, i, &m) == 0
         && m.w == dm->w && m.h == dm->h && m.format == dm->format
         && m.refresh_rate > dm->refresh_rate)
        {
            *dm = m;
        }
    }
}

void I_SetDisplayMode(int mode)
{
    mode = BETWEEN(0, 2, mode);
    fullscreen = mode != 0;
    if (mode != 0)
    {
        fullscreen_exclusive = mode == 2;
    }
    if (screen == NULL)
    {
        return;
    }

    if (mode == 0)
    {
        SDL_SetWindowFullscreen(screen, 0);
        AdjustWindowSize();
        SDL_SetWindowSize(screen, window_width, window_height);
    }
    else if (!ExclusiveSize())
    {
        SDL_SetWindowFullscreen(screen, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    else
    {
        SDL_DisplayMode dm;
        const int d = SDL_GetWindowDisplayIndex(screen);

        // the desktop's size and refresh rate, or the configured size
        if (SDL_GetDesktopDisplayMode(d < 0 ? 0 : d, &dm) == 0)
        {
            if (fullscreen_width != 0 && fullscreen_height != 0)
            {
                SDL_DisplayMode want = dm, got;

                want.w = fullscreen_width;
                want.h = fullscreen_height;
                if (SDL_GetClosestDisplayMode(d < 0 ? 0 : d, &want, &got))
                {
                    dm = got;
                }
            }
            FastestRefresh(d < 0 ? 0 : d, &dm);
            SDL_SetWindowDisplayMode(screen, &dm);
        }
        // from borderless to exclusive, SDL wants windowed in between
        SDL_SetWindowFullscreen(screen, 0);
        SDL_SetWindowFullscreen(screen, SDL_WINDOW_FULLSCREEN);
    }
}

static void I_ToggleFullScreen(void)
{
    // Alt+Enter: windowed, or back to the last kind of fullscreen
    I_SetDisplayMode(fullscreen ? 0 : fullscreen_exclusive ? 2 : 1);
}

void I_GetEvent(void)
{
    SDL_Event sdlevent;

    SDL_PumpEvents();

    while (SDL_PollEvent(&sdlevent))
    {
        if (I_Touch_Event(&sdlevent))
        {
            continue;
        }
        switch (sdlevent.type)
        {
            case SDL_KEYDOWN:
                if (ToggleFullScreenKeyShortcut(&sdlevent.key.keysym))
                {
                    I_ToggleFullScreen();
                    break;
                }
                // deliberate fall-though

            case SDL_KEYUP:
		I_HandleKeyboardEvent(&sdlevent);
                break;

            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP:
            case SDL_MOUSEWHEEL:
                if (usemouse && !nomouse && window_focused)
                {
                    I_HandleMouseEvent(&sdlevent);
                }
                break;

            case SDL_QUIT:
                if (screensaver_mode)
                {
                    I_Quit();
                }
                else
                {
                    event_t event;
                    event.type = ev_quit;
                    D_PostEvent(&event);
                }
                break;

            case SDL_WINDOWEVENT:
                if (sdlevent.window.windowID == SDL_GetWindowID(screen))
                {
                    HandleWindowEvent(&sdlevent.window);
                }
                break;

            default:
                break;
        }
    }
}

// [Daniel DOOM] The picture is as large as fits the window, centred.
void I_WindowToScreen(float wx, float wy, int *x, int *y)
{
    int w = 1, h = 1;
    float pw, ph;

    if (screen != NULL)
    {
        SDL_GetWindowSize(screen, &w, &h);
    }
    pw = w;
    ph = pw * actualheight / SCREENWIDTH;
    if (ph > h)
    {
        ph = h;
        pw = ph * SCREENWIDTH / actualheight;
    }
    wx = (wx * w - (w - pw) / 2) / pw;
    wy = (wy * h - (h - ph) / 2) / ph;
    *x = (int) (wx * SCREENWIDTH * ORIGWIDTH / NONWIDEWIDTH) - WIDESCREENDELTA;
    *y = (int) (wy * ORIGHEIGHT);
}

//
// I_StartTic
//
void I_StartTic (void)
{
    if (!initialized)
    {
        return;
    }

    I_GetEvent();

    if (usemouse && !nomouse && window_focused)
    {
        I_ReadMouse();
    }

    if (joywait < I_GetTime())
    {
        I_UpdateJoystick();
    }

    I_Touch_Tic();
}

void I_UpdateFracTic(void) // [crispy]
{
    // [Daniel DOOM] In a network game a tic runs when every player's
    // commands are in, which is often late and uneven on the faster
    // machine (it waits for the slower one).  The clock's place in the
    // tic then jumps about against what has run, and motion stutters; so
    // there the fraction counts from when the latest tic actually ran.
    if (net_client_connected)
    {
        static int last_gametic = -1;
        static uint64_t last_tic_us;
        const uint64_t now = I_GetTimeUS();
        uint64_t since;

        if (gametic != last_gametic)
        {
            last_gametic = gametic;
            last_tic_us = now;
        }
        since = now - last_tic_us;
        fractionaltic = since >= 1000000 / TICRATE ? FRACUNIT - 1
                      : (fixed_t) (since * TICRATE * FRACUNIT / 1000000);
        return;
    }

    // [AM] Figure out how far into the current tic we're in as a fixed_t.
    fractionaltic = I_GetFracRealTime();
}

void I_StartDisplay(void) // [crispy]
{
    SDL_PumpEvents();

    if (usemouse && !nomouse && window_focused)
    {
        I_ReadMouseUncapped();
    }
}

//
// I_UpdateNoBlit
//
void I_UpdateNoBlit (void)
{
    // what is this?
}

static void UpdateGrab(void)
{
    static boolean currently_grabbed = false;
    boolean grab;

    grab = MouseShouldBeGrabbed();

    if (screensaver_mode)
    {
        // Hide the cursor in screensaver mode

        SetShowCursor(false);
    }
    else if (grab && !currently_grabbed)
    {
        SetShowCursor(false);
    }
    else if (!grab && currently_grabbed)
    {
        int screen_w, screen_h;

        SetShowCursor(true);

        // When releasing the mouse from grab, warp the mouse cursor to
        // the bottom-right of the screen. This is a minimally distracting
        // place for it to appear - we may only have released the grab
        // because we're at an end of level intermission screen, for
        // example.

        SDL_GetWindowSize(screen, &screen_w, &screen_h);
        SDL_WarpMouseInWindow(screen, screen_w - 16, screen_h - 16);
        SDL_GetRelativeMouseState(NULL, NULL);
    }

    currently_grabbed = grab;
}

static void LimitTextureSize(int *w_upscale, int *h_upscale)
{
    SDL_RendererInfo rinfo;
    int orig_w, orig_h;

    orig_w = *w_upscale;
    orig_h = *h_upscale;

    // Query renderer and limit to maximum texture dimensions of hardware:
    if (SDL_GetRendererInfo(renderer, &rinfo) != 0)
    {
        I_Error("CreateUpscaledTexture: SDL_GetRendererInfo() call failed: %s",
                SDL_GetError());
    }

    while (*w_upscale * SCREENWIDTH > rinfo.max_texture_width)
    {
        --*w_upscale;
    }
    while (*h_upscale * SCREENHEIGHT > rinfo.max_texture_height)
    {
        --*h_upscale;
    }

    if ((*w_upscale < 1 && rinfo.max_texture_width > 0) ||
        (*h_upscale < 1 && rinfo.max_texture_height > 0))
    {
        I_Error("CreateUpscaledTexture: Can't create a texture big enough for "
                "the whole screen! Maximum texture size %dx%d",
                rinfo.max_texture_width, rinfo.max_texture_height);
    }

    // We limit the amount of texture memory used for the intermediate buffer,
    // since beyond a certain point there are diminishing returns. Also,
    // depending on the hardware there may be performance problems with very
    // huge textures, so the user can use this to reduce the maximum texture
    // size if desired.

    if (max_scaling_buffer_pixels < SCREENWIDTH * SCREENHEIGHT)
    {
        I_Error("CreateUpscaledTexture: max_scaling_buffer_pixels too small "
                "to create a texture buffer: %d < %d",
                max_scaling_buffer_pixels, SCREENWIDTH * SCREENHEIGHT);
    }

    while (*w_upscale * *h_upscale * SCREENWIDTH * SCREENHEIGHT
           > max_scaling_buffer_pixels)
    {
        if (*w_upscale > *h_upscale)
        {
            --*w_upscale;
        }
        else
        {
            --*h_upscale;
        }
    }

    if (*w_upscale != orig_w || *h_upscale != orig_h)
    {
        printf("CreateUpscaledTexture: Limited texture size to %dx%d "
               "(max %d pixels, max texture size %dx%d)\n",
               *w_upscale * SCREENWIDTH, *h_upscale * SCREENHEIGHT,
               max_scaling_buffer_pixels,
               rinfo.max_texture_width, rinfo.max_texture_height);
    }
}

static void CreateUpscaledTexture(boolean force)
{
    int w, h;
    int h_upscale, w_upscale;
    static int h_upscale_old, w_upscale_old;

    SDL_Texture *new_texture, *old_texture;

    // Get the size of the renderer output. The units this gives us will be
    // real world pixels, which are not necessarily equivalent to the screen's
    // window size (because of highdpi).
    if (SDL_GetRendererOutputSize(renderer, &w, &h) != 0)
    {
        I_Error("Failed to get renderer output size: %s", SDL_GetError());
    }

    // When the screen or window dimensions do not match the aspect ratio
    // of the texture, the rendered area is scaled down to fit. Calculate
    // the actual dimensions of the rendered area.

    if (w * actualheight < h * SCREENWIDTH)
    {
        // Tall window.

        h = w * actualheight / SCREENWIDTH;
    }
    else
    {
        // Wide window.

        w = h * SCREENWIDTH / actualheight;
    }

    // Pick texture size the next integer multiple of the screen dimensions.
    // If one screen dimension matches an integer multiple of the original
    // resolution, there is no need to overscale in this direction.

    w_upscale = (w + SCREENWIDTH - 1) / SCREENWIDTH;
    h_upscale = (h + SCREENHEIGHT - 1) / SCREENHEIGHT;

    // Minimum texture dimensions of 320x200.

    if (w_upscale < 1)
    {
        w_upscale = 1;
    }
    if (h_upscale < 1)
    {
        h_upscale = 1;
    }

    LimitTextureSize(&w_upscale, &h_upscale);

    // Create a new texture only if the upscale factors have actually changed.

    if (h_upscale == h_upscale_old && w_upscale == w_upscale_old && !force)
    {
        return;
    }

    h_upscale_old = h_upscale;
    w_upscale_old = w_upscale;

    // Set the scaling quality for rendering the upscaled texture to "linear",
    // which looks much softer and smoother than "nearest" but does a better
    // job at downscaling from the upscaled texture to screen.

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

    new_texture = SDL_CreateTexture(renderer,
                                SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_TARGET,
                                w_upscale*SCREENWIDTH,
                                h_upscale*SCREENHEIGHT);

    old_texture = texture_upscaled;
    texture_upscaled = new_texture;

    if (old_texture != NULL)
    {
        SDL_DestroyTexture(old_texture);
    }
}

// [AM] Fractional part of the current tic, in the half-open
//      range of [0.0, 1.0).  Used for interpolation.
fixed_t fractionaltic;

//
// I_FinishUpdate
//
#ifndef CRISPY_TRUECOLOR
// [Daniel DOOM] The paletted screen to 32 bits, a band of rows to each
// thread: the same result as SDL_LowerBlit, which does it on one.

#define BLIT_BANDS 32

static Uint32 blit_palette[256];

static void PaletteBlitBand(int band, void *unused)
{
    const int y0 = blit_rect.h * band / BLIT_BANDS;
    const int y1 = blit_rect.h * (band + 1) / BLIT_BANDS;
    const int w = blit_rect.w;
    int x, y;

    for (y = y0; y < y1; y++)
    {
        const byte *src = (const byte *) screenbuffer->pixels
                          + y * screenbuffer->pitch;
        Uint32 *dst = (Uint32 *) ((byte *) argbbuffer->pixels
                                  + y * argbbuffer->pitch);

        for (x = 0; x < w; x++)
        {
            dst[x] = blit_palette[src[x]];
        }
    }
}

static void I_ParallelPaletteBlit(void)
{
    const SDL_Color *c = screenbuffer->format->palette->colors;
    int i;

    for (i = 0; i < 256; i++)
    {
        blit_palette[i] = SDL_MapRGBA(argbbuffer->format,
                                      c[i].r, c[i].g, c[i].b, c[i].a);
    }

    I_ParallelFor(BLIT_BANDS, PaletteBlitBand, NULL);
}
#endif

// [Daniel DOOM] Performance figures for the FPS counter, over the last
// second: the mean and the longest time between frames, the mean time
// spent making a frame (game logic and the renderer) before it is
// presented (the rest: the copy to the screen, the GPU's work, vsync and
// the frame limiter) and the display's refresh rate.
float i_frame_ms, i_frame_ms_max, i_frame_cpu_ms;
int i_refresh_hz;

static uint64_t perf_last_end, perf_present_start;
static uint64_t perf_sum_us, perf_max_us, perf_cpu_us;
static int perf_frames;

#ifdef _WIN32
// The start of DWM_TIMING_INFO (dwmapi.h, packed to 1 byte, 292 bytes in
// all), declared here: dwmapi.h brings a boolean that is not Doom's.
// dwmapi.dll is loaded at run time.
typedef struct
{
    UINT32 cbSize;
    UINT32 rate_num, rate_den;      // rateRefresh
    BYTE rest[292 - 12];
} dd_dwm_timing_t;

static int DwmRefreshRate(void)
{
    static HRESULT (WINAPI *get)(HWND, dd_dwm_timing_t *);
    static boolean tried;
    dd_dwm_timing_t t;

    if (!tried)
    {
        HMODULE dll = LoadLibraryA("dwmapi.dll");

        tried = true;
        if (dll != NULL)
        {
            get = (HRESULT (WINAPI *)(HWND, dd_dwm_timing_t *))
                  (void *) GetProcAddress(dll, "DwmGetCompositionTimingInfo");
        }
    }
    if (get == NULL)
    {
        return 0;
    }
    memset(&t, 0, sizeof(t));
    t.cbSize = sizeof(t);
    if (get(NULL, &t) != 0 || t.rate_den == 0)
    {
        return 0;
    }
    return (int) ((t.rate_num + t.rate_den / 2) / t.rate_den);
}
#endif

static void PerfFrameDone(void)
{
    uint64_t now = I_GetTimeUS();

    if (perf_last_end != 0 && now > perf_last_end)
    {
        uint64_t dt = now - perf_last_end;

        perf_sum_us += dt;
        if (dt > perf_max_us)
        {
            perf_max_us = dt;
        }
        if (perf_present_start > perf_last_end)
        {
            perf_cpu_us += perf_present_start - perf_last_end;
        }
        perf_frames++;
    }
    perf_last_end = now;
}

static void PerfUpdate(void)
{
    SDL_DisplayMode mode;

    if (perf_frames > 0)
    {
        i_frame_ms = perf_sum_us / 1000.0f / perf_frames;
        i_frame_ms_max = perf_max_us / 1000.0f;
        i_frame_cpu_ms = perf_cpu_us / 1000.0f / perf_frames;
    }
    perf_sum_us = perf_max_us = perf_cpu_us = 0;
    perf_frames = 0;

    if (SDL_GetCurrentDisplayMode(video_display, &mode) == 0)
    {
        i_refresh_hz = mode.refresh_rate;
    }
#ifdef _WIN32
    // What Windows composites at now: with Dynamic refresh rate the mode
    // says 60 while the panel may run at 120, or the other way round.
    {
        int hz = DwmRefreshRate();

        if (hz > 0 && !(fullscreen && fullscreen_exclusive))
        {
            i_refresh_hz = hz;
        }
    }
#endif
}

void I_FinishUpdate (void)
{
    static int lasttic;
    int tics;
    int i;

    if (!initialized)
        return;

    if (noblit)
        return;

    if (need_resize)
    {
        if (SDL_GetTicks() > last_resize_time + RESIZE_DELAY)
        {
            int flags;
            // When the window is resized (we're not in fullscreen mode),
            // save the new window size.
            flags = SDL_GetWindowFlags(screen);
            if ((flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == 0)
            {
                SDL_GetWindowSize(screen, &window_width, &window_height);

                // Adjust the window by resizing again so that the window
                // is the right aspect ratio.
                AdjustWindowSize();
                SDL_SetWindowSize(screen, window_width, window_height);
            }
            if (!I_GL_Active() && !I_VK_Active())
            {
                CreateUpscaledTexture(false);
            }
            if (I_VK_Active())
            {
                I_VK_SettingsChanged();     // the swapchain follows the window
            }
            need_resize = false;
            palette_to_set = true;
        }
        else
        {
            return;
        }
    }

    UpdateGrab();

#if 0 // SDL2-TODO
    // Don't update the screen if the window isn't visible.
    // Not doing this breaks under Windows when we alt-tab away 
    // while fullscreen.

    if (!(SDL_GetAppState() & SDL_APPACTIVE))
        return;
#endif

    // draws little dots on the bottom of the screen

    if (display_fps_dots)
    {
	i = I_GetTime();
	tics = i - lasttic;
	lasttic = i;
	if (tics > 20) tics = 20;

	for (i=0 ; i<tics*4 ; i+=4)
#ifndef CRISPY_TRUECOLOR
	    I_VideoBuffer[ (SCREENHEIGHT-1)*SCREENWIDTH + i] = 0xff;
#else
	    I_VideoBuffer[ (SCREENHEIGHT-1)*SCREENWIDTH + i] = pal_color[0xff];
#endif
	for ( ; i<20*4 ; i+=4)
#ifndef CRISPY_TRUECOLOR
	    I_VideoBuffer[ (SCREENHEIGHT-1)*SCREENWIDTH + i] = 0x0;
#else
	    I_VideoBuffer[ (SCREENHEIGHT-1)*SCREENWIDTH + i] = pal_color[0x0];
#endif
    }

	// [crispy] [AM] Real FPS counter
	{
		static int lastmili;
		static int fpscount;
		int mili;

		fpscount++;

		i = SDL_GetTicks();
		mili = i - lastmili;

		// Update FPS counter every second
		if (mili >= 1000)
		{
			crispy->fps = (fpscount * 1000) / mili;
			fpscount = 0;
			lastmili = i;
			PerfUpdate();
		}
	}

	// [Daniel DOOM] the time this frame took to make, before it is
	// handed over to be shown (and vsync or the limiter waits)
	perf_present_start = I_GetTimeUS();

    // Draw disk icon before blit, if necessary.
    V_DrawDiskIcon();

    // [Daniel DOOM] hardware renderer: the 8-bit layer is drawn over the
    // 3D view by OpenGL.
    // [Daniel DOOM] the touch controls' triangles, for the presenter
    if (I_GL_Active() || I_VK_Active())
    {
        I_Touch_Draw();
    }
    if (I_GL_Active())
    {
        I_GL_Present(I_VideoBuffer, SCREENWIDTH, SCREENHEIGHT, actualheight,
                     palette, palette_to_set);
        palette_to_set = false;
    }
    // [Daniel DOOM] the software renderer's frame through Vulkan
    else if (I_VK_Active())
    {
        I_VK_Present(I_VideoBuffer, SCREENWIDTH, SCREENHEIGHT, actualheight,
                     palette);
        palette_to_set = false;
    }
    else
    {

#ifndef CRISPY_TRUECOLOR
    if (palette_to_set)
    {
        SDL_SetPaletteColors(screenbuffer->format->palette, palette, 0, 256);
        palette_to_set = false;

        if (vga_porch_flash)
        {
            // "flash" the pillars/letterboxes with palette changes, emulating
            // VGA "porch" behaviour (GitHub issue #832)
            SDL_SetRenderDrawColor(renderer, palette[0].r, palette[0].g,
                palette[0].b, SDL_ALPHA_OPAQUE);
        }
    }

    // Blit from the paletted 8-bit screen buffer to the intermediate
    // 32-bit RGBA buffer and update the intermediate texture with the
    // contents of the RGBA buffer.

    SDL_LockTexture(texture, &blit_rect, &argbbuffer->pixels,
                    &argbbuffer->pitch);
    // [Daniel DOOM] on every core, when there are threads to spare
    if (I_NumThreads() > 1)
    {
        I_ParallelPaletteBlit();
    }
    else
    {
        SDL_LowerBlit(screenbuffer, &blit_rect, argbbuffer, &blit_rect);
    }
    SDL_UnlockTexture(texture);
#else
    SDL_UpdateTexture(texture, NULL, argbbuffer->pixels, argbbuffer->pitch);
#endif

    // Make sure the pillarboxes are kept clear each frame.

    SDL_RenderClear(renderer);

    if (smooth_pixel_scaling && !force_software_renderer)
    {
        // Render this intermediate texture into the upscaled texture
        // using "nearest" integer scaling.
        SDL_SetRenderTarget(renderer, texture_upscaled);
        SDL_RenderCopy(renderer, texture, NULL, NULL);

        // Finally, render this upscaled texture to screen using linear scaling.

        SDL_SetRenderTarget(renderer, NULL);
        SDL_RenderCopy(renderer, texture_upscaled, NULL, NULL);
    }
    else
    {
        SDL_SetRenderTarget(renderer, NULL);
        SDL_RenderCopy(renderer, texture, NULL, NULL);
    }

#ifdef CRISPY_TRUECOLOR
    if (curpane)
    {
	SDL_SetTextureAlphaMod(curpane, pane_alpha);
	SDL_RenderCopy(renderer, curpane, NULL, NULL);
    }
#endif

    I_Touch_Draw();

    // Draw!

    SDL_RenderPresent(renderer);
    }

    if (crispy->uncapped && !singletics)
    {
        // Limit framerate
        if (crispy->fpslimit >= TICRATE)
        {
            uint64_t target_time = 1000000ull / crispy->fpslimit;
            static uint64_t start_time;

            while (1)
            {
                uint64_t current_time = I_GetTimeUS();
                uint64_t elapsed_time = current_time - start_time;
                uint64_t remaining_time = 0;

                if (elapsed_time >= target_time)
                {
                    start_time = current_time;
                    break;
                }

                remaining_time = target_time - elapsed_time;

                if (remaining_time > 1000)
                {
                    I_Sleep((remaining_time - 1000) / 1000);
                }
            }
        }
    }

    PerfFrameDone();

    // Restore background and undo the disk indicator, if it was drawn.
    V_RestoreDiskBackground();
}


//
// I_ReadScreen
//
void I_ReadScreen (pixel_t* scr)
{
    memcpy(scr, I_VideoBuffer, SCREENWIDTH*SCREENHEIGHT*sizeof(*scr));
}


//
// I_SetPalette
//
// [crispy] intermediate gamma levels
byte gamma2table[18][256];

static const float gammalevels[9] =
{
    // Darker
    0.50f, 0.55f, 0.60f, 0.65f, 0.70f, 0.75f, 0.80f, 0.85f, 0.90f,
};

void I_SetGammaTable (void)
{
	int i, j, k;

	for (i = 0; i < 9; ++i)
	{
		for (j = 0; j < 256; ++j)
		{
			gamma2table[i][j] = (byte)(pow(j / 255.0, 1.0 / gammalevels[i]) * 255.0 + 0.5);
		}
	}

	// [crispy] 5 original gamma levels
	for (i = 9, k = 0; i < 18 && k < 5; i += 2, k++)
	{
		memcpy(gamma2table[i], gammatable[k], 256);
	}

	// [crispy] 4 intermediate gamma levels
	for (i = 10, k = 0; i < 18 && k < 4; i += 2, k++)
	{
		for (j = 0; j < 256; j++)
		{
			gamma2table[i][j] = (gammatable[k][j] + gammatable[k + 1][j]) / 2;
		}
	}
}

// [Daniel DOOM] the palette as the game set it, before gamma (the
// hardware renderer's true-colour view derives its flash tint from it)
byte i_raw_palette[768];

const byte *I_GammaTable(void)
{
    return gamma2table[crispy->gamma];
}

#ifndef CRISPY_TRUECOLOR
void I_SetPalette (byte *doompalette)
{
    int i;

    memcpy(i_raw_palette, doompalette, sizeof(i_raw_palette));

    for (i=0; i<256; ++i)
    {
        // Zero out the bottom two bits of each channel - the PC VGA
        // controller only supports 6 bits of accuracy.

        // [crispy] intermediate gamma levels
        palette[i].a = 0xFFU;
        palette[i].r = gamma2table[crispy->gamma][*doompalette++] & ~3;
        palette[i].g = gamma2table[crispy->gamma][*doompalette++] & ~3;
        palette[i].b = gamma2table[crispy->gamma][*doompalette++] & ~3;
    }

    palette_to_set = true;
}

// Given an RGB value, find the closest matching palette index.

int I_GetPaletteIndex(int r, int g, int b)
{
    int best, best_diff, diff;
    int i;

    best = 0; best_diff = INT_MAX;

    for (i = 0; i < 256; ++i)
    {
        diff = (r - palette[i].r) * (r - palette[i].r)
             + (g - palette[i].g) * (g - palette[i].g)
             + (b - palette[i].b) * (b - palette[i].b);

        if (diff < best_diff)
        {
            best = i;
            best_diff = diff;
        }

        if (diff == 0)
        {
            break;
        }
    }

    return best;
}
#else
void I_SetPalette (int palette)
{
    switch (palette)
    {
	case 0:
	    curpane = NULL;
	    break;
	case 1:
	case 2:
	case 3:
	case 4:
	case 5:
	case 6:
	case 7:
	case 8:
	    curpane = redpane;
	    pane_alpha = 0xff * palette / 9;
	    break;
	case 9:
	case 10:
	case 11:
	case 12:
	    curpane = yelpane;
	    pane_alpha = 0xff * (palette - 8) / 8;
	    break;
	case 13:
	    curpane = grnpane;
	    pane_alpha = 0xff * 125 / 1000;
	    break;
	// Hexen exclusive color panes and palette indexes
	// https://doomwiki.org/wiki/PLAYPAL#Hexen
	case 14:  // STARTPOISONPALS + 1 (13 is shared with other games)
	    curpane = grnspane;
	    pane_alpha = 0x33; // 51 (20%)
	    break;
	case 15:
	    curpane = grnspane;
	    pane_alpha = 0x4c; // 76 (30%)
	    break;
	case 16:
	    curpane = grnspane;
	    pane_alpha = 0x66; // 102 (40%)
	    break;
	case 17:
	    curpane = grnspane;
	    pane_alpha = 0x7f; // 127 (50%)
	    break;
	case 18:
	    curpane = grnspane;
	    pane_alpha = 0x99; // 153 (60%)
	    break;
	case 19:
	    curpane = grnspane;
	    pane_alpha = 0xb2; // 178 (70%)
	    break;
	case 20:
	    curpane = grnspane;
	    pane_alpha = 0xcc; // 204 (80%)
	    break;
	case 21:  // STARTICEPAL
	    curpane = bluepane;
	    pane_alpha = 0x80; // 128 (50%)
	    break;
	case 22:  // STARTHOLYPAL
	    curpane = graypane;
	    pane_alpha = 0x7f; // 127 (50%)
	    break;
	case 23:
	    curpane = graypane;
	    pane_alpha = 0x6a; // 106
	    break;
	case 24:
	    curpane = graypane;
	    pane_alpha = 0x34; // 52
	    break;
	case 25:  // STARTSCOURGEPAL
	    curpane = orngpane;
	    pane_alpha = 0x7f; // 127 (50%)
	    break;
	case 26:
	    curpane = orngpane;
	    pane_alpha = 0x60; // 96
	    break;
	case 27:
	    curpane = orngpane;
	    pane_alpha = 0x48; // 72
	    break;
	default:
	    I_Error("Unknown palette: %d!\n", palette);
	    break;
    }
}
#endif

// 
// Set the window title
//

void I_SetWindowTitle(const char *title)
{
    window_title = title;
}

//
// Call the SDL function to set the window title, based on 
// the title set with I_SetWindowTitle.
//

void I_InitWindowTitle(void)
{
    char *buf;

    // [Daniel DOOM] the build time, so it is plain which exe is running
    buf = M_StringJoin(window_title, " - ", PACKAGE_STRING,
                       " (build " __DATE__ " " __TIME__ " UTC) - ",
                       renderer_label, NULL);
    SDL_SetWindowTitle(screen, buf);
    free(buf);
}

// [Daniel DOOM]
void I_SetRendererLabel(const char *label)
{
    M_StringCopy(renderer_label, label, sizeof(renderer_label));
    printf("Renderer: %s\n", renderer_label);
    if (screen != NULL)
    {
        I_InitWindowTitle();
    }
}

const char *I_RendererLabel(void)
{
    return renderer_label;
}

boolean I_WantedHardware(void)
{
    return WantHardware() || gl_unavailable;
}

void I_RegisterWindowIcon(const unsigned int *icon, int width, int height)
{
    icon_data = icon;
    icon_w = width;
    icon_h = height;
}

// Set the application icon

void I_InitWindowIcon(void)
{
    SDL_Surface *surface;

    surface = SDL_CreateRGBSurfaceFrom((void *) icon_data, icon_w, icon_h,
                                       32, icon_w * 4,
                                       0xffu << 24, 0xffu << 16,
                                       0xffu << 8, 0xffu << 0);

    SDL_SetWindowIcon(screen, surface);
    SDL_FreeSurface(surface);
}

// Set video size to a particular scale factor (1x, 2x, 3x, etc.)

static void SetScaleFactor(int factor)
{
    int height;

    // Pick 320x200 or 320x240, depending on aspect ratio correct
    if (aspect_ratio_correct)
    {
        height = SCREENHEIGHT_4_3;
    }
    else
    {
        height = SCREENHEIGHT;
    }

    window_width = factor * SCREENWIDTH;
    window_height = factor * height;
    fullscreen = false;
}

void I_GraphicsCheckCommandLine(void)
{
    int i;

    //!
    // @category video
    // @vanilla
    //
    // Disable blitting the screen.
    //

    noblit = M_CheckParm ("-noblit");

    //!
    // @category video 
    //
    // Don't grab the mouse when running in windowed mode.
    //

    nograbmouse_override = M_ParmExists("-nograbmouse");

    // default to fullscreen mode, allow override with command line
    // nofullscreen because we love prboom

    //!
    // @category video 
    //
    // Run in a window.
    //

    if (M_CheckParm("-window") || M_CheckParm("-nofullscreen"))
    {
        fullscreen = false;
    }

    //!
    // @category video 
    //
    // Run in fullscreen mode.
    //

    if (M_CheckParm("-fullscreen"))
    {
        fullscreen = true;
    }

    //!
    // @category video 
    //
    // Disable the mouse.
    //

    nomouse = M_CheckParm("-nomouse") > 0;

    //!
    // @category video
    // @arg <W>
    //
    // Specify the screen width, in pixels.  Implies -window.
    //

    i = M_CheckParmWithArgs("-width", 1);

    if (i > 0)
    {
        window_width = atoi(myargv[i + 1]);
        fullscreen = false;
    }

    //!
    // @category video
    // @arg <H>
    //
    // Specify the screen height, in pixels.  Implies -window.
    //

    i = M_CheckParmWithArgs("-height", 1);

    if (i > 0)
    {
        window_height = atoi(myargv[i + 1]);
        fullscreen = false;
    }

    //!
    // @category video
    // @arg <WxH>
    //
    // Specify the dimensions of the window.  Implies -window.
    //

    i = M_CheckParmWithArgs("-geometry", 1);

    if (i > 0)
    {
        int w, h, s;

        s = sscanf(myargv[i + 1], "%ix%i", &w, &h);
        if (s == 2)
        {
            window_width = w;
            window_height = h;
            fullscreen = false;
        }
    }

    //!
    // @category video
    // @arg <x>
    //
    // Specify the display number on which to show the screen.
    //

    i = M_CheckParmWithArgs("-display", 1);

    if (i > 0)
    {
        int display = atoi(myargv[i + 1]);
        if (display >= 0)
        {
            video_display = display;
        }
    }

    //!
    // @category video
    //
    // Don't scale up the screen.  Implies -window.
    //

    if (M_CheckParm("-1")) 
    {
        SetScaleFactor(1);
    }

    //!
    // @category video
    //
    // Double up the screen to 2x its normal size.  Implies -window.
    //

    if (M_CheckParm("-2")) 
    {
        SetScaleFactor(2);
    }

    //!
    // @category video
    //
    // Double up the screen to 3x its normal size.  Implies -window.
    //

    if (M_CheckParm("-3")) 
    {
        SetScaleFactor(3);
    }
}

// Check if we have been invoked as a screensaver by xscreensaver.

void I_CheckIsScreensaver(void)
{
    char *env;

    env = getenv("XSCREENSAVER_WINDOW");

    if (env != NULL)
    {
        screensaver_mode = true;
    }
}

static void SetSDLVideoDriver(void)
{
    // Allow a default value for the SDL video driver to be specified
    // in the configuration file.

    if (strcmp(video_driver, "") != 0)
    {
        char *env_string;

        env_string = M_StringJoin("SDL_VIDEODRIVER=", video_driver, NULL);
        putenv(env_string);
        free(env_string);
    }
}

// Check the display bounds of the display referred to by 'video_display' and
// set x and y to a location that places the window in the center of that
// display.
static void CenterWindow(int *x, int *y, int w, int h)
{
    SDL_Rect bounds;

    if (SDL_GetDisplayBounds(video_display, &bounds) < 0)
    {
        fprintf(stderr, "CenterWindow: Failed to read display bounds "
                        "for display #%d!\n", video_display);
        return;
    }

    *x = bounds.x + SDL_max((bounds.w - w) / 2, 0);
    *y = bounds.y + SDL_max((bounds.h - h) / 2, 0);
}

void I_GetWindowPosition(int *x, int *y, int w, int h)
{
    // Check that video_display corresponds to a display that really exists,
    // and if it doesn't, reset it.
    if (video_display < 0 || video_display >= SDL_GetNumVideoDisplays())
    {
        fprintf(stderr,
                "I_GetWindowPosition: We were configured to run on display #%d, "
                "but it no longer exists (max %d). Moving to display 0.\n",
                video_display, SDL_GetNumVideoDisplays() - 1);
        video_display = 0;
    }

    // in fullscreen mode, the window "position" still matters, because
    // we use it to control which display we run fullscreen on.

    if (fullscreen)
    {
        CenterWindow(x, y, w, h);
        return;
    }

    // in windowed mode, the desired window position can be specified
    // in the configuration file.

    if (window_position == NULL || !strcmp(window_position, ""))
    {
        *x = *y = SDL_WINDOWPOS_UNDEFINED;
    }
    else if (!strcmp(window_position, "center"))
    {
        // Note: SDL has a SDL_WINDOWPOS_CENTER, but this is useless for our
        // purposes, since we also want to control which display we appear on.
        // So we have to do this ourselves.
        CenterWindow(x, y, w, h);
    }
    else if (sscanf(window_position, "%i,%i", x, y) != 2)
    {
        // invalid format: revert to default
        fprintf(stderr, "I_GetWindowPosition: invalid window_position setting\n");
        *x = *y = SDL_WINDOWPOS_UNDEFINED;
    }
}

// [Daniel DOOM] with the hardware renderer there is no SDL renderer: the
// 8-bit buffer goes straight to OpenGL.
static void SetGLBuffers(void)
{
#ifndef CRISPY_TRUECOLOR
    if (screenbuffer != NULL)
    {
        SDL_FreeSurface(screenbuffer);
    }
    screenbuffer = SDL_CreateRGBSurface(0, SCREENWIDTH, SCREENHEIGHT, 8,
                                        0, 0, 0, 0);
    SDL_FillRect(screenbuffer, NULL, 0);
#endif
    if (argbbuffer != NULL)
    {
        SDL_FreeSurface(argbbuffer);
    }
    argbbuffer = SDL_CreateRGBSurfaceWithFormat(0, SCREENWIDTH, SCREENHEIGHT,
                                                32, SDL_PIXELFORMAT_ARGB8888);
    I_GL_SetBufferSize(SCREENWIDTH, SCREENHEIGHT, actualheight);
}

static void SetVideoMode(void)
{
    int w, h;
    int x, y;
    int window_flags = 0, renderer_flags = 0;
    boolean ok;
    SDL_DisplayMode mode;

    w = window_width;
    h = window_height;

    // In windowed mode, the window can be resized while the game is
    // running.
    window_flags = SDL_WINDOW_RESIZABLE;

    // Set the highdpi flag - this makes a big difference on Macs with
    // retina displays, especially when using small window sizes.
    window_flags |= SDL_WINDOW_ALLOW_HIGHDPI;

    if (fullscreen)
    {
        if (!ExclusiveSize())
        {
            // This window_flags means "Never change the screen resolution!
            // Instead, draw to the entire screen by scaling the texture
            // appropriately".
            window_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        }
        else
        {
            SDL_DisplayMode dm;

            // [Daniel DOOM] exclusive at the desktop's size by default
            w = fullscreen_width;
            h = fullscreen_height;
            if ((w == 0 || h == 0)
             && SDL_GetDesktopDisplayMode(video_display, &dm) == 0)
            {
                w = dm.w;
                h = dm.h;
            }
            window_flags |= SDL_WINDOW_FULLSCREEN;
        }
    }

    // Running without window decorations is potentially useful if you're
    // playing in three window mode and want to line up three game windows
    // next to each other on a single desktop.
    // Deliberately not documented because I'm not sure how useful this is yet.
    if (M_ParmExists("-borderless"))
    {
        window_flags |= SDL_WINDOW_BORDERLESS;
    }

    I_GetWindowPosition(&x, &y, w, h);

    // [Daniel DOOM] the hardware renderer needs an OpenGL window.
    if (screen == NULL && WantHardware())
    {
        window_flags |= I_GL_WindowFlags();
    }
    // [Daniel DOOM] and the software renderer a Vulkan one
    else if (screen == NULL && WantVulkan())
    {
        window_flags |= I_VK_WindowFlags();
    }

    // Create window and renderer contexts. We set the window title
    // later anyway and leave the window position "undefined". If
    // "window_flags" contains the fullscreen flag (see above), then
    // w and h are ignored.

    if (screen == NULL)
    {
        screen = SDL_CreateWindow(NULL, x, y, w, h, window_flags);

        // [Daniel DOOM] a Vulkan loader without a driver that can draw to
        // a window: go on without Vulkan
        if (screen == NULL && (window_flags & I_VK_WindowFlags()))
        {
            printf("I_InitGraphics: no Vulkan window (%s)\n", SDL_GetError());
            window_flags &= ~I_VK_WindowFlags();
            if (WantHardware())
            {
                I_GL_DisableVulkan();
                window_flags |= I_GL_WindowFlags();
            }
            else
            {
                vk_unavailable = true;
            }
            screen = SDL_CreateWindow(NULL, x, y, w, h, window_flags);
        }

        if (screen == NULL)
        {
            I_Error("Error creating window for video startup: %s",
            SDL_GetError());
        }

        // [Daniel DOOM] the minimum follows the 320x200 base size, not the
        // rendering resolution, so 1280x800 and up still fit a window.
        SDL_SetWindowMinimumSize(screen, LORESX(SCREENWIDTH),
                                 LORES(actualheight));

        I_InitWindowTitle();
        I_InitWindowIcon();

        // [Daniel DOOM] exclusive fullscreen at the panel's fastest rate
        if (fullscreen && fullscreen_exclusive && ExclusiveSize())
        {
            I_SetDisplayMode(2);
        }

        // [Daniel DOOM] hardware renderer, or software if OpenGL 3.3 is
        // not there.
        if (WantHardware())
        {
            I_GL_SetRenderScale(gl_render_scale);
            ok = I_GL_Init(screen, crispy->vsync && !singletics);
            // [Daniel DOOM] no Vulkan: the same renderer on OpenGL, which
            // needs a window of its own
            if (!ok && I_GL_UsingVulkan())
            {
                printf("I_InitGraphics: hardware renderer on Vulkan "
                       "unavailable (%s), trying OpenGL\n", I_GL_FailReason());
                I_GL_DisableVulkan();
                SDL_DestroyWindow(screen);
                window_flags &= ~I_VK_WindowFlags();
#ifndef __ANDROID__
                window_flags |= I_GL_WindowFlags();
#endif
                screen = SDL_CreateWindow(NULL, x, y, w, h, window_flags);
                if (screen == NULL)
                {
                    I_Error("Error creating window for video startup: %s",
                            SDL_GetError());
                }
                SDL_SetWindowMinimumSize(screen, LORESX(SCREENWIDTH),
                                         LORES(actualheight));
                I_InitWindowTitle();
                I_InitWindowIcon();
#ifdef __ANDROID__
                // phones have no desktop OpenGL: on to software
                vk_unavailable = true;
#else
                ok = I_GL_Init(screen, crispy->vsync && !singletics);
#endif
            }
            if (!ok)
            {
                char label[256];

                printf("I_InitGraphics: hardware renderer unavailable, "
                       "using software\n");
                gl_unavailable = true;
                M_snprintf(label, sizeof(label),
                           "Software (hardware failed: %s)", I_GL_FailReason());
                I_SetRendererLabel(label);
            }
            else
            {
                char label[256];

                if (I_GL_UsingVulkan())
                {
                    M_snprintf(label, sizeof(label), "Hardware (%s, %s)",
                               I_GL_RendererName(), I_VK_OutputName());
                }
                else
                {
                    M_snprintf(label, sizeof(label), "Hardware (OpenGL, %s)",
                               I_GL_RendererName());
                }
                I_SetRendererLabel(label);
            }
        }
        // [Daniel DOOM] software, shown through Vulkan (SDR or HDR); if
        // Vulkan is not there, the window is made again for SDL's renderer
        else if (window_flags & I_VK_WindowFlags())
        {
            char label[256];

            if (I_VK_Init(screen, crispy->vsync && !singletics))
            {
                M_snprintf(label, sizeof(label), "Software (%s, %s)",
                           I_VK_RendererName(), I_VK_OutputName());
            }
            else
            {
                vk_unavailable = true;
                M_snprintf(label, sizeof(label), "Software (no Vulkan: %s)",
                           I_VK_FailReason());
                SDL_DestroyWindow(screen);
                screen = SDL_CreateWindow(NULL, x, y, w, h,
                                          window_flags & ~I_VK_WindowFlags());
                if (screen == NULL)
                {
                    I_Error("Error creating window for video startup: %s",
                            SDL_GetError());
                }
                SDL_SetWindowMinimumSize(screen, LORESX(SCREENWIDTH),
                                         LORES(actualheight));
                I_InitWindowTitle();
                I_InitWindowIcon();
            }
            I_SetRendererLabel(label);
        }
    }

    if (I_GL_Active() || I_VK_Active())
    {
        SetGLBuffers();
        I_Touch_InitWindow(screen);   // [Daniel DOOM] drawn by the presenter
        return;
    }

    // The SDL_RENDERER_TARGETTEXTURE flag is required to render the
    // intermediate texture into the upscaled texture.
    renderer_flags = SDL_RENDERER_TARGETTEXTURE;
	
    if (SDL_GetCurrentDisplayMode(video_display, &mode) != 0)
    {
        I_Error("Could not get display mode for video display #%d: %s",
        video_display, SDL_GetError());
    }

    // Turn on vsync if we aren't in a -timedemo
    if ((!singletics && mode.refresh_rate > 0) || crispy->demowarp)
    {
        if (crispy->vsync) // [crispy] uncapped vsync
        {
            renderer_flags |= SDL_RENDERER_PRESENTVSYNC;
        }
    }

    if (force_software_renderer)
    {
        renderer_flags |= SDL_RENDERER_SOFTWARE;
        renderer_flags &= ~SDL_RENDERER_PRESENTVSYNC;
        crispy->vsync = false;
    }

    if (renderer != NULL)
    {
        SDL_DestroyRenderer(renderer);
        // all associated textures get destroyed
        texture = NULL;
        texture_upscaled = NULL;
    }

    renderer = SDL_CreateRenderer(screen, -1, renderer_flags);

    // If we could not find a matching render driver,
    // try again without hardware acceleration.

    if (renderer == NULL && !force_software_renderer)
    {
        renderer_flags |= SDL_RENDERER_SOFTWARE;
        renderer_flags &= ~SDL_RENDERER_PRESENTVSYNC;

        renderer = SDL_CreateRenderer(screen, -1, renderer_flags);

        // If this helped, save the setting for later.
        if (renderer != NULL)
        {
            force_software_renderer = 1;
        }
    }

    if (renderer == NULL)
    {
        I_Error("Error creating renderer for screen window: %s",
                SDL_GetError());
    }

    I_Touch_Init(renderer);

    // Important: Set the "logical size" of the rendering context. At the same
    // time this also defines the aspect ratio that is preserved while scaling
    // and stretching the texture into the window.

    if (aspect_ratio_correct || integer_scaling)
    {
        SDL_RenderSetLogicalSize(renderer,
                                 SCREENWIDTH,
                                 actualheight);
    }

    // Force integer scales for resolution-independent rendering.

    SDL_RenderSetIntegerScale(renderer, integer_scaling);

    // Blank out the full screen area in case there is any junk in
    // the borders that won't otherwise be overwritten.

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);

#ifndef CRISPY_TRUECOLOR
    // Create the 8-bit paletted and the 32-bit RGBA screenbuffer surfaces.

    if (screenbuffer != NULL)
    {
        SDL_FreeSurface(screenbuffer);
        screenbuffer = NULL;
    }

    if (screenbuffer == NULL)
    {
        screenbuffer = SDL_CreateRGBSurface(0,
                                            SCREENWIDTH, SCREENHEIGHT, 8,
                                            0, 0, 0, 0);
        SDL_FillRect(screenbuffer, NULL, 0);
    }
#endif

    // Format of argbbuffer must match the screen pixel format because we
    // import the surface data into the texture.

    if (argbbuffer != NULL)
    {
        SDL_FreeSurface(argbbuffer);
        argbbuffer = NULL;
    }

    if (argbbuffer == NULL)
    {
#ifdef CRISPY_TRUECOLOR
        argbbuffer = SDL_CreateRGBSurfaceWithFormat(
                     0, SCREENWIDTH, SCREENHEIGHT, 32, SDL_PIXELFORMAT_ARGB8888);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0xff, 0x0, 0x0));
        redpane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(redpane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0xd7, 0xba, 0x45));
        yelpane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(yelpane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0x0, 0xff, 0x0));
        grnpane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(grnpane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0x2c, 0x5c, 0x24)); // 44, 92, 36
        grnspane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(grnspane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0x0, 0x0, 0xe0)); // 0, 0, 224
        bluepane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(bluepane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0x82, 0x82, 0x82)); // 130, 130, 130
        graypane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(graypane, SDL_BLENDMODE_BLEND);

        SDL_FillRect(argbbuffer, NULL, I_MapRGB(0x96, 0x6e, 0x0)); // 150, 110, 0
        orngpane = SDL_CreateTextureFromSurface(renderer, argbbuffer);
        SDL_SetTextureBlendMode(orngpane, SDL_BLENDMODE_BLEND);
#else
	    // pixels and pitch will be filled with the texture's values
	    // in I_FinishUpdate()
	    argbbuffer = SDL_CreateRGBSurfaceWithFormatFrom(
                     NULL, w, h, 0, 0, SDL_PIXELFORMAT_ARGB8888);
#endif
    }

    if (texture != NULL)
    {
        SDL_DestroyTexture(texture);
    }

    // Set the scaling quality for rendering the intermediate texture into
    // the upscaled texture to "nearest", which is gritty and pixelated and
    // resembles software scaling pretty well.

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

    // Create the intermediate texture that the RGBA surface gets loaded into.
    // The SDL_TEXTUREACCESS_STREAMING flag means that this texture's content
    // is going to change frequently.

    texture = SDL_CreateTexture(renderer,
                                SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STREAMING,
                                SCREENWIDTH, SCREENHEIGHT);

    // Workaround for SDL 2.0.14+ alt-tab bug (taken from Doom Retro via Prboom-plus and Woof)
#if defined(_WIN32)
    {
        SDL_version ver;
        SDL_GetVersion(&ver);
        if (ver.major == 2 && ver.minor == 0 && (ver.patch == 14 || ver.patch == 16))
        {
           SDL_SetHintWithPriority(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "1", SDL_HINT_OVERRIDE);
        }
    }
#endif

    // Initially create the upscaled texture for rendering to screen

    CreateUpscaledTexture(true);
}

// [crispy] re-calculate SCREENWIDTH, SCREENHEIGHT, NONWIDEWIDTH and WIDESCREENDELTA
void I_GetScreenDimensions (void)
{
	SDL_DisplayMode mode;
	int w = 16, h = 10;
	int ah;

	// [Daniel DOOM] any number of lines, not just 200 << n
	SCREENHEIGHT = crispy->resolution > 0 ? crispy->resolution
	                                      : ORIGHEIGHT << crispy->hires;
	// [Daniel DOOM] square pixels: a 4:3 view is 4/3 as wide as it is
	// tall, rather than 8/5 and then stretched
	SQUAREPIXELS = crispy->squarepixels && aspect_ratio_correct == 1;
	SCREENWIDTH = SQUAREPIXELS ? (4 * SCREENHEIGHT / 3) & ~1
	                           : ORIGWIDTH * SCREENHEIGHT / ORIGHEIGHT;

	NONWIDEWIDTH = SCREENWIDTH;

	ah = (aspect_ratio_correct == 1) ? ASPECTHEIGHT(SCREENHEIGHT) : SCREENHEIGHT;

	if (SDL_GetCurrentDisplayMode(video_display, &mode) == 0)
	{
		// [crispy] sanity check: really widescreen display?
		if (mode.w * ah >= mode.h * SCREENWIDTH)
		{
			w = mode.w;
			h = mode.h;
		}
	}

	// [crispy] widescreen rendering makes no sense without aspect ratio correction
	if (crispy->widescreen && aspect_ratio_correct == 1)
	{
		switch(crispy->widescreen)
		{
			case RATIO_16_10:
				w = 16;
				h = 10;
				break;
			case RATIO_16_9:
				w = 16;
				h = 9;
				break;
			case RATIO_21_9:
				w = 21;
				h = 9;
				break;
			default:
				break;
		}

		SCREENWIDTH = w * ah / h;
		// [crispy] make sure SCREENWIDTH is an integer multiple of 4 ...
		SCREENWIDTH = (SCREENWIDTH + (SCREENHEIGHT > ORIGHEIGHT ? 0 : 3)) & (int)~3;
		// [crispy] ... but never exceeds MAXWIDTH (array size!)
		SCREENWIDTH = MIN(SCREENWIDTH, MAXWIDTH);
	}

	WIDESCREENDELTA = LORESX(SCREENWIDTH - NONWIDEWIDTH) / 2;
}

// [crispy] calls native SDL vsync toggle
void I_ToggleVsync (void)
{
    if (I_GL_Active())
    {
        I_GL_SetVsync(crispy->vsync);
        return;
    }
    if (I_VK_Active())
    {
        I_VK_SetVsync(crispy->vsync);
        return;
    }
#if SDL_VERSION_ATLEAST(2, 0, 18)
    SDL_RenderSetVSync(renderer, crispy->vsync);
#else
    I_ReInitGraphics(REINIT_RENDERER | REINIT_TEXTURES | REINIT_ASPECTRATIO);
#endif
}

void I_InitGraphics(void)
{
    SDL_Event dummy;
#ifndef CRISPY_TRUECOLOR
    byte *doompal;
#endif
    char *env;

    // Pass through the XSCREENSAVER_WINDOW environment variable to 
    // SDL_WINDOWID, to embed the SDL window into the Xscreensaver
    // window.

    env = getenv("XSCREENSAVER_WINDOW");

    if (env != NULL)
    {
        char winenv[30];
        unsigned int winid;

        sscanf(env, "0x%x", &winid);
        M_snprintf(winenv, sizeof(winenv), "SDL_WINDOWID=%u", winid);

        putenv(winenv);
    }

    SetSDLVideoDriver();

    // [Daniel DOOM] -touch on a desktop: the touch overlay, and the mouse
    // standing in for a finger (for testing it without a touchscreen).
    if (M_ParmExists("-touchmouse"))
    {
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1");
    }

    if (SDL_Init(SDL_INIT_VIDEO) < 0) 
    {
        I_Error("Failed to initialize video: %s", SDL_GetError());
    }

    // When in screensaver mode, run full screen and auto detect
    // screen dimensions (don't change video mode)
    if (screensaver_mode)
    {
        fullscreen = true;
    }

    // [crispy] run-time variable high-resolution rendering
    I_GetScreenDimensions();

#ifndef CRISPY_TRUECOLOR
    blit_rect.w = SCREENWIDTH;
    blit_rect.h = SCREENHEIGHT;
#endif

    // [crispy] (re-)initialize resolution-agnostic patch drawing
    V_Init();

    if (aspect_ratio_correct == 1)
    {
        actualheight = ASPECTHEIGHT(SCREENHEIGHT);
    }
    else
    {
        actualheight = SCREENHEIGHT;
    }

    // Create the game window; this may switch graphic modes depending
    // on configuration.
    AdjustWindowSize();
    SetVideoMode();

#ifndef CRISPY_TRUECOLOR
    // Start with a clear black screen
    // (screen will be flipped after we set the palette)

    SDL_FillRect(screenbuffer, NULL, 0);

    // Set the palette

    doompal = W_CacheLumpName(DEH_String("PLAYPAL"), PU_CACHE);
    I_SetPalette(doompal);
    SDL_SetPaletteColors(screenbuffer->format->palette, palette, 0, 256);
#endif

    // SDL2-TODO UpdateFocus();
    UpdateGrab();

    // On some systems, it takes a second or so for the screen to settle
    // after changing modes.  We include the option to add a delay when
    // setting the screen mode, so that the game doesn't start immediately
    // with the player unable to see anything.

    if (fullscreen && !screensaver_mode)
    {
        SDL_Delay(startup_delay);
    }

    // The actual 320x200 canvas that we draw to. This is the pixel buffer of
    // the 8-bit paletted screen buffer that gets blit on an intermediate
    // 32-bit RGBA screen buffer that gets loaded into a texture that gets
    // finally rendered into our window or full screen in I_FinishUpdate().

#ifndef CRISPY_TRUECOLOR
    I_VideoBuffer = screenbuffer->pixels;
#else
    I_VideoBuffer = argbbuffer->pixels;
#endif
    V_RestoreBuffer();

    // Clear the screen to black.

    memset(I_VideoBuffer, 0, SCREENWIDTH * SCREENHEIGHT * sizeof(*I_VideoBuffer));

    // clear out any events waiting at the start and center the mouse
  
    while (SDL_PollEvent(&dummy));

    initialized = true;

    // Call I_ShutdownGraphics on quit

    I_AtExit(I_ShutdownGraphics, true);
}

// [crispy] re-initialize only the parts of the rendering stack that are really necessary

void I_ReInitGraphics (int reinit)
{
	// [crispy] re-set rendering resolution and re-create framebuffers
	if (reinit & REINIT_FRAMEBUFFERS)
	{
		I_GetScreenDimensions();

#ifndef CRISPY_TRUECOLOR
		blit_rect.w = SCREENWIDTH;
		blit_rect.h = SCREENHEIGHT;
#endif

		// [crispy] re-initialize resolution-agnostic patch drawing
		V_Init();

#ifndef CRISPY_TRUECOLOR
		SDL_FreeSurface(screenbuffer);
		screenbuffer = SDL_CreateRGBSurface(
			0, SCREENWIDTH, SCREENHEIGHT, 8,
			0, 0, 0, 0);

		// pixels and pitch will be filled with the texture's values
		// in I_FinishUpdate()
		SDL_FreeSurface(argbbuffer);
		argbbuffer = SDL_CreateRGBSurfaceWithFormatFrom(
			NULL, SCREENWIDTH, SCREENHEIGHT, 0, 0, SDL_PIXELFORMAT_ARGB8888);

		// [crispy] re-set the framebuffer pointer
		I_VideoBuffer = screenbuffer->pixels;
#else
		SDL_FreeSurface(argbbuffer);
		argbbuffer = SDL_CreateRGBSurfaceWithFormat(
			0, SCREENWIDTH, SCREENHEIGHT, 32, SDL_PIXELFORMAT_ARGB8888);

		I_VideoBuffer = argbbuffer->pixels;
#endif
		V_RestoreBuffer();

		// [crispy] it will get re-created below with the new resolution
		SDL_DestroyTexture(texture);
	}

	// [Daniel DOOM] hardware renderer, or Vulkan: no SDL renderer or textures
	if (I_GL_Active() || I_VK_Active())
	{
		if (reinit & REINIT_ASPECTRATIO)
		{
			actualheight = aspect_ratio_correct == 1 ? ASPECTHEIGHT(SCREENHEIGHT)
			                                         : SCREENHEIGHT;
		}
		I_GL_SetBufferSize(SCREENWIDTH, SCREENHEIGHT, actualheight);
		I_GL_SetRenderScale(gl_render_scale);
		need_resize = true;
		return;
	}

	// [crispy] re-create renderer
	if (reinit & REINIT_RENDERER)
	{
		SDL_RendererInfo info = {0};
		int flags;

		SDL_GetRendererInfo(renderer, &info);
		flags = info.flags;

		if (crispy->vsync && !(flags & SDL_RENDERER_SOFTWARE))
		{
			flags |= SDL_RENDERER_PRESENTVSYNC;
		}
		else
		{
			flags &= ~SDL_RENDERER_PRESENTVSYNC;
		}

		SDL_DestroyRenderer(renderer);
		renderer = SDL_CreateRenderer(screen, -1, flags);
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);

		// [crispy] the texture gets destroyed in SDL_DestroyRenderer(), force its re-creation
		texture_upscaled = NULL;
	}

	// [crispy] re-create textures
	if (reinit & REINIT_TEXTURES)
	{
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");

		texture = SDL_CreateTexture(renderer,
		                            SDL_PIXELFORMAT_ARGB8888,
		                            SDL_TEXTUREACCESS_STREAMING,
		                            SCREENWIDTH, SCREENHEIGHT);

		// [crispy] force its re-creation
		CreateUpscaledTexture(true);
	}

	// [crispy] re-set logical rendering resolution
	if (reinit & REINIT_ASPECTRATIO)
	{
		if (aspect_ratio_correct == 1)
		{
			actualheight = ASPECTHEIGHT(SCREENHEIGHT);
		}
		else
		{
			actualheight = SCREENHEIGHT;
		}

		if (aspect_ratio_correct || integer_scaling)
		{
			SDL_RenderSetLogicalSize(renderer,
			                         SCREENWIDTH,
			                         actualheight);
		}
		else
		{
			SDL_RenderSetLogicalSize(renderer, 0, 0);
		}

		#if SDL_VERSION_ATLEAST(2, 0, 5)
		SDL_RenderSetIntegerScale(renderer, integer_scaling);
		#endif
	}

	// [crispy] adjust the window size and re-set the palette
	need_resize = true;
}

// [crispy] take screenshot of the rendered image

void I_RenderReadPixels(byte **data, int *w, int *h, int *p)
{
	SDL_Rect rect;
	SDL_PixelFormat *format;
	int temp;
	uint32_t png_format;
	byte *pixels;

	// [Daniel DOOM] hardware renderer: read the last frame back (RGB24)
	if (I_GL_Active())
	{
		*data = I_GL_ReadPixels(w, h);
		*p = *w * 3;
		return;
	}
	// [Daniel DOOM] Vulkan presenter: the frame itself, through the palette
	if (I_VK_Active())
	{
		const byte *src = (const byte *) I_VideoBuffer;
		byte *rgb = malloc(SCREENWIDTH * SCREENHEIGHT * 3);
		int i;

		for (i = 0; i < SCREENWIDTH * SCREENHEIGHT; i++)
		{
			rgb[i * 3] = palette[src[i]].r;
			rgb[i * 3 + 1] = palette[src[i]].g;
			rgb[i * 3 + 2] = palette[src[i]].b;
		}
		*data = rgb;
		*w = SCREENWIDTH;
		*h = SCREENHEIGHT;
		*p = *w * 3;
		return;
	}

	// [crispy] adjust cropping rectangle if necessary
	rect.x = rect.y = 0;
	SDL_GetRendererOutputSize(renderer, &rect.w, &rect.h);
	if (aspect_ratio_correct || integer_scaling)
	{
		if (integer_scaling)
		{
			int temp1, temp2, scale;
			temp1 = rect.w;
			temp2 = rect.h;
			scale = MIN(rect.w / SCREENWIDTH, rect.h / actualheight);

			rect.w = SCREENWIDTH * scale;
			rect.h = actualheight * scale;

			rect.x = (temp1 - rect.w) / 2;
			rect.y = (temp2 - rect.h) / 2;
		}
		else
		if (rect.w * actualheight > rect.h * SCREENWIDTH)
		{
			temp = rect.w;
			rect.w = rect.h * SCREENWIDTH / actualheight;
			rect.x = (temp - rect.w) / 2;
		}
		else
		if (rect.h * SCREENWIDTH > rect.w * actualheight)
		{
			temp = rect.h;
			rect.h = rect.w * actualheight / SCREENWIDTH;
			rect.y = (temp - rect.h) / 2;
		}
	}

	// [crispy] native PNG pixel format
#if SDL_VERSION_ATLEAST(2, 0, 5)
	png_format = SDL_PIXELFORMAT_RGB24;
#else
#if SDL_BYTEORDER == SDL_LIL_ENDIAN
	png_format = SDL_PIXELFORMAT_ABGR8888;
#else
	png_format = SDL_PIXELFORMAT_RGBA8888;
#endif
#endif
	format = SDL_AllocFormat(png_format);
	temp = rect.w * format->BytesPerPixel; // [crispy] pitch

	// Refresh backbuffer with previous texture to ensure it is valid for reading the pixels
	// See https://github.com/fabiangreffrath/crispy-doom/issues/1304
	SDL_RenderCopy(renderer, smooth_pixel_scaling ? texture_upscaled : texture, NULL, NULL);

	// [crispy] allocate memory for screenshot image
	pixels = malloc(rect.h * temp);
	SDL_RenderReadPixels(renderer, &rect, format->format, pixels, temp);

	*data = pixels;
	*w = rect.w;
	*h = rect.h;
	*p = temp;

	SDL_FreeFormat(format);
}

// Bind all variables controlling video options into the configuration
// file system.
void I_BindVideoVariables(void)
{
    M_BindIntVariable("use_mouse",                 &usemouse);
    M_BindIntVariable("fullscreen",                &fullscreen);
    M_BindIntVariable("fullscreen_exclusive",      &fullscreen_exclusive);
    M_BindIntVariable("video_display",             &video_display);
    M_BindIntVariable("aspect_ratio_correct",      &aspect_ratio_correct);
    M_BindIntVariable("integer_scaling",           &integer_scaling);
    M_BindIntVariable("smooth_pixel_scaling",      &smooth_pixel_scaling);
    M_BindIntVariable("vga_porch_flash",           &vga_porch_flash);
    M_BindIntVariable("startup_delay",             &startup_delay);
    M_BindIntVariable("fullscreen_width",          &fullscreen_width);
    M_BindIntVariable("fullscreen_height",         &fullscreen_height);
    M_BindIntVariable("force_software_renderer",   &force_software_renderer);
    M_BindIntVariable("vid_hardware",              &vid_hardware);
    M_BindIntVariable("vid_vulkan",                &vid_vulkan);
    M_BindIntVariable("vid_hdr",                   &vid_hdr);
    M_BindIntVariable("vid_hdr_paperwhite",        &vid_hdr_paperwhite);
    M_BindIntVariable("vid_hdr_peak",              &vid_hdr_peak);
    M_BindIntVariable("vid_saturation",            &vid_saturation);
    M_BindIntVariable("vid_hdr_black",             &vid_hdr_black);
    M_BindIntVariable("vid_hud_brightness",        &vid_hud_brightness);
    M_BindIntVariable("gl_render_scale",           &gl_render_scale);
    M_BindIntVariable("gl_texture_filter",         &gl_texture_filter);
    M_BindIntVariable("gl_anisotropy",             &gl_anisotropy);
    M_BindIntVariable("gl_smooth_light",           &gl_smooth_light);
    M_BindIntVariable("gl_true_color",             &gl_true_color);
    M_BindIntVariable("gl_true_pitch",             &gl_true_pitch);
    M_BindIntVariable("gl_sky_dome",               &gl_sky_dome);
    M_BindIntVariable("gl_sprite_lift",            &gl_sprite_lift);
    M_BindIntVariable("max_scaling_buffer_pixels", &max_scaling_buffer_pixels);
    M_BindIntVariable("window_width",              &window_width);
    M_BindIntVariable("window_height",             &window_height);
    M_BindIntVariable("grabmouse",                 &grabmouse);
    M_BindStringVariable("video_driver",           &video_driver);
    M_BindStringVariable("window_position",        &window_position);
    M_BindIntVariable("usegamma",                  &usegamma);
    M_BindIntVariable("png_screenshots",           &png_screenshots);
}

#ifdef CRISPY_TRUECOLOR
const pixel_t I_MapRGB (const uint8_t r, const uint8_t g, const uint8_t b)
{
	return SDL_MapRGB(argbbuffer->format, r, g, b);
}
#endif
