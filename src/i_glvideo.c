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
//   Hardware (OpenGL 3.3) video output; see i_glvideo.h.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL_vulkan.h"

#include "i_glvideo.h"
#include "i_vkgl.h"
#include "i_vkvideo.h"
#include "m_argv.h"
#include "m_misc.h"

#define X(ret, name, args) i_gl_##name##_t qgl##name;
I_GL_FUNCS
#undef X

static SDL_Window *gl_window;
static SDL_GLContext gl_context;
static boolean gl_active;

// [Daniel DOOM] the same renderer on Vulkan (i_vkgl.c), with HDR; OpenGL
// when Vulkan is not there
static boolean gl_use_vulkan;
static boolean gl_vulkan_failed;

static boolean WantVulkan(void)
{
    //!
    // @category video
    //
    // Run the hardware renderer on OpenGL instead of Vulkan.
    //
    return vid_vulkan && !gl_vulkan_failed && !M_ParmExists("-novulkan")
        && !M_ParmExists("-opengl");
}

boolean I_GL_UsingVulkan(void)
{
    return gl_use_vulkan;
}

void I_GL_DisableVulkan(void)
{
    gl_vulkan_failed = true;
    gl_use_vulkan = false;
}

static GLuint overlay_program, overlay_vao;
int gl_texture_filter = 3;
int gl_anisotropy = 16;
int gl_smooth_light = 1;
int gl_true_color = 1;
int gl_true_pitch = 1;
int gl_sky_dome = 1;
int gl_sprite_lift = 1;

static GLint overlay_u_buffer, overlay_u_palette, overlay_u_holes;
static GLuint buffer_tex, palette_tex;
static int buffer_tex_w, buffer_tex_h;
static boolean holes_this_frame;

static int buf_w = 320, buf_h = 200, buf_display_h = 240;

// Everything is drawn into this framebuffer, then scaled to the window.
// It keeps the last frame for screenshots and lets the 3D view render at
// a resolution other than the window's.
static GLuint fbo, fbo_color, fbo_depth;
static int fbo_w, fbo_h;
static int render_scale = 100;

static void BindFrame(void);

// Where the buffer is shown in the window (bottom-left origin).
static int disp_x, disp_y, disp_w = 1, disp_h = 1;

static const char overlay_vs[] =
    "out vec2 uv;\n"
    "void main() {\n"
    "    vec2 p = vec2((gl_VertexID & 1) * 2 - 1, (gl_VertexID >> 1) * 2 - 1);\n"
    "    uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";

static const char overlay_fs[] =
    "in vec2 uv;\n"
    "out vec4 color;\n"
    "uniform sampler2D buffer;\n"
    "uniform sampler2D palette;\n"
    "uniform int holes;\n"
    "void main() {\n"
    "    ivec2 size = textureSize(buffer, 0);\n"
    "    ivec2 t = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);\n"
    "    int index = int(texelFetch(buffer, t, 0).r * 255.0 + 0.5);\n"
    "    if (holes != 0 && index == " "251" ") discard;\n"
    "    if (holes != 0 && index == " "247" ") { color = vec4(0.0, 0.0, 0.0, 0.55); return; }\n"
    "    if (holes != 0 && index == " "240" ") { color = vec4(0.0, 0.0, 0.0, 0.3); return; }\n"
    "    color = vec4(texelFetch(palette, ivec2(index, 0), 0).rgb, 1.0);\n"
    "}\n";

int I_GL_WindowFlags(void)
{
    gl_use_vulkan = WantVulkan();
    if (gl_use_vulkan)
    {
        return I_VK_WindowFlags();
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    return SDL_WINDOW_OPENGL;
}

static GLuint Compile(GLenum type, const char *body)
{
    const char *src[2] = { "#version 330 core\n", body };
    GLuint shader = qglCreateShader(type);
    GLint ok = 0;

    qglShaderSource(shader, 2, src, NULL);
    qglCompileShader(shader);
    qglGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[2048];

        qglGetShaderInfoLog(shader, sizeof(log), NULL, log);
        printf("I_GL: shader compile failed:\n%s\n", log);
        qglDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint I_GL_Program(const char *vs, const char *fs, const char **attribs,
                    int numattribs)
{
    GLuint v, f;
    GLuint p;
    GLint ok = 0;
    int i;

    if (gl_use_vulkan)
    {
        return I_VKGL_Program(vs, fs, attribs, numattribs);
    }
    v = Compile(GL_VERTEX_SHADER, vs);
    f = Compile(GL_FRAGMENT_SHADER, fs);
    if (v == 0 || f == 0)
    {
        return 0;
    }
    p = qglCreateProgram();
    qglAttachShader(p, v);
    qglAttachShader(p, f);
    for (i = 0; i < numattribs; ++i)
    {
        qglBindAttribLocation(p, i, attribs[i]);
    }
    qglLinkProgram(p);
    qglDeleteShader(v);
    qglDeleteShader(f);
    qglGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[2048];

        qglGetProgramInfoLog(p, sizeof(log), NULL, log);
        printf("I_GL: shader link failed:\n%s\n", log);
        return 0;
    }
    return p;
}

static boolean LoadFunctions(void)
{
#define X(ret, name, args) \
    qgl##name = (i_gl_##name##_t) SDL_GL_GetProcAddress("gl" #name); \
    if (qgl##name == NULL) \
    { \
        printf("I_GL: missing OpenGL function gl%s\n", #name); \
        return false; \
    }
    I_GL_FUNCS
#undef X
    return true;
}

static GLuint NewTexture(void)
{
    GLuint t;

    qglGenTextures(1, &t);
    qglBindTexture(GL_TEXTURE_2D, t);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

// [Daniel DOOM] what the driver calls itself, and why OpenGL failed
static char gl_renderer_name[128];
static char gl_fail_reason[160];

const char *I_GL_RendererName(void)
{
    return gl_renderer_name;
}

const char *I_GL_FailReason(void)
{
    return gl_fail_reason;
}

void I_GL_SetFailReason(const char *reason)
{
    M_StringCopy(gl_fail_reason, reason, sizeof(gl_fail_reason));
}

// [Daniel DOOM] the Vulkan device, and the qgl* functions pointed at it
static boolean InitVulkan(SDL_Window *window, boolean vsync)
{
    if (!I_VK_Init(window, vsync))
    {
        M_snprintf(gl_fail_reason, sizeof(gl_fail_reason), "no Vulkan: %s",
                   I_VK_FailReason());
        return false;
    }
    if (!I_VKGL_Init())
    {
        I_VK_Shutdown();
        I_GL_SetFailReason("Vulkan could not make the renderer's objects");
        return false;
    }
    printf("I_GL: hardware renderer on %s, %s\n", I_VK_RendererName(),
           I_VK_OutputName());
    M_StringCopy(gl_renderer_name, I_VK_RendererName(),
                 sizeof(gl_renderer_name));
    return true;
}

static void ShutdownVulkan(void)
{
    I_VKGL_Shutdown();
    I_VK_Shutdown();
}

boolean I_GL_Init(SDL_Window *window, boolean vsync)
{
    gl_window = window;

    if (gl_use_vulkan)
    {
        if (!InitVulkan(window, vsync))
        {
            return false;
        }
        overlay_program = I_GL_Program(overlay_vs, overlay_fs, NULL, 0);
        if (overlay_program == 0)
        {
            I_GL_SetFailReason("a shader has no SPIR-V (see the log)");
            ShutdownVulkan();
            return false;
        }
        goto made;
    }

    gl_context = SDL_GL_CreateContext(window);

    if (gl_context == NULL)
    {
        printf("I_GL: no OpenGL 3.3 context: %s\n", SDL_GetError());
        M_snprintf(gl_fail_reason, sizeof(gl_fail_reason),
                   "no OpenGL 3.3: %s", SDL_GetError());
        return false;
    }
    if (!LoadFunctions())
    {
        I_GL_SetFailReason("the driver lacks OpenGL 3.3 functions");
        SDL_GL_DeleteContext(gl_context);
        gl_context = NULL;
        return false;
    }

    printf("I_GL: %s, OpenGL %s\n", qglGetString(GL_RENDERER),
           qglGetString(GL_VERSION));
    M_StringCopy(gl_renderer_name, (const char *) qglGetString(GL_RENDERER),
                 sizeof(gl_renderer_name));

    overlay_program = I_GL_Program(overlay_vs, overlay_fs, NULL, 0);
    if (overlay_program == 0)
    {
        I_GL_SetFailReason("a shader did not compile (see the log)");
        SDL_GL_DeleteContext(gl_context);
        gl_context = NULL;
        return false;
    }
made:
    overlay_u_buffer = qglGetUniformLocation(overlay_program, "buffer");
    overlay_u_palette = qglGetUniformLocation(overlay_program, "palette");
    overlay_u_holes = qglGetUniformLocation(overlay_program, "holes");
    qglGenVertexArrays(1, &overlay_vao);

    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    buffer_tex = NewTexture();
    palette_tex = NewTexture();
    qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, NULL);

    I_GL_SetVsync(vsync);
    gl_active = true;

    BindFrame();
    return true;
}

boolean I_GL_Active(void)
{
    return gl_active;
}

static boolean gl_vsync_on;

void I_GL_SetVsync(boolean vsync)
{
    gl_vsync_on = vsync;
    if (gl_use_vulkan)
    {
        I_VK_SetVsync(vsync);
        return;
    }
    // Adaptive vsync where the driver has it, plain vsync otherwise.
    if (vsync)
    {
        if (SDL_GL_SetSwapInterval(-1) != 0)
        {
            SDL_GL_SetSwapInterval(1);
        }
    }
    else
    {
        SDL_GL_SetSwapInterval(0);
    }
}

GLuint I_GL_PaletteTexture(void)
{
    return palette_tex;
}

void I_GL_UseHoles(void)
{
    holes_this_frame = true;
}

void I_GL_SetBufferSize(int w, int h, int display_h)
{
    buf_w = w;
    buf_h = h;
    buf_display_h = display_h;
}

void I_GL_SetRenderScale(int percent)
{
    render_scale = percent < 25 ? 25 : percent > 400 ? 400 : percent;
}

static void FrameTargetSize(int *w, int *h)
{
    int dw, dh;

    if (gl_use_vulkan)
    {
        SDL_Vulkan_GetDrawableSize(gl_window, &dw, &dh);
    }
    else
    {
        SDL_GL_GetDrawableSize(gl_window, &dw, &dh);
    }
    *w = (int) ((long long) dw * render_scale / 100);
    *h = (int) ((long long) dh * render_scale / 100);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    // Stay within what the GPU allows (16384 on current hardware).
    if (*w > 16384) *w = 16384;
    if (*h > 16384) *h = 16384;
}

// Make sure the framebuffer matches the window and render scale, and
// draw into it.
static void BindFrame(void)
{
    int w, h;

    FrameTargetSize(&w, &h);
    if (fbo == 0 || w != fbo_w || h != fbo_h)
    {
        if (fbo != 0)
        {
            qglDeleteFramebuffers(1, &fbo);
            qglDeleteRenderbuffers(1, &fbo_color);
            qglDeleteRenderbuffers(1, &fbo_depth);
        }
        qglGenFramebuffers(1, &fbo);
        qglBindFramebuffer(GL_FRAMEBUFFER, fbo);
        qglGenRenderbuffers(1, &fbo_color);
        qglBindRenderbuffer(GL_RENDERBUFFER, fbo_color);
        qglRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
        qglFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                   GL_RENDERBUFFER, fbo_color);
        qglGenRenderbuffers(1, &fbo_depth);
        qglBindRenderbuffer(GL_RENDERBUFFER, fbo_depth);
        qglRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        qglFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                   GL_RENDERBUFFER, fbo_depth);
        if (qglCheckFramebufferStatus(GL_FRAMEBUFFER)
            != GL_FRAMEBUFFER_COMPLETE)
        {
            printf("I_GL: framebuffer %dx%d incomplete\n", w, h);
        }
        fbo_w = w;
        fbo_h = h;
        printf("I_GL: drawing at %dx%d\n", w, h);

        qglViewport(0, 0, w, h);
        qglDisable(GL_SCISSOR_TEST);
        qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        qglClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    qglBindFramebuffer(GL_FRAMEBUFFER, fbo);
}

void I_GL_FrameSize(int *w, int *h)
{
    FrameTargetSize(w, h);
}

static void UpdateDisplayRect(void)
{
    int dw, dh;

    BindFrame();
    dw = fbo_w;
    dh = fbo_h;

    // Keep the buffer's (aspect corrected) shape, centred in the window.
    if ((long long) dw * buf_display_h > (long long) dh * buf_w)
    {
        disp_h = dh;
        disp_w = (int) ((long long) dh * buf_w / buf_display_h);
    }
    else
    {
        disp_w = dw;
        disp_h = (int) ((long long) dw * buf_display_h / buf_w);
    }
    if (disp_w < 1) disp_w = 1;
    if (disp_h < 1) disp_h = 1;
    disp_x = (dw - disp_w) / 2;
    disp_y = (dh - disp_h) / 2;
}

void I_GL_BufferRectToWindow(int x, int y, int w, int h, int *out)
{
    int x0, x1, y0, y1;

    UpdateDisplayRect();

    x0 = disp_x + (int) ((long long) x * disp_w / buf_w);
    x1 = disp_x + (int) ((long long) (x + w) * disp_w / buf_w);
    // Flip: buffer rows go down, window rows go up.
    y0 = disp_y + (int) ((long long) (buf_h - (y + h)) * disp_h / buf_h);
    y1 = disp_y + (int) ((long long) (buf_h - y) * disp_h / buf_h);

    out[0] = x0;
    out[1] = y0;
    out[2] = x1 - x0;
    out[3] = y1 - y0;
}

void I_GL_Present(const byte *buffer, int w, int h, int display_h,
                  const SDL_Color *palette, boolean palette_changed)
{
    int dw, dh;

    I_GL_SetBufferSize(w, h, display_h);
    UpdateDisplayRect();

    qglActiveTexture(GL_TEXTURE1);
    qglBindTexture(GL_TEXTURE_2D, palette_tex);
    if (palette_changed)
    {
        byte rgba[256 * 4];
        int i;

        for (i = 0; i < 256; ++i)
        {
            rgba[i * 4 + 0] = palette[i].r;
            rgba[i * 4 + 1] = palette[i].g;
            rgba[i * 4 + 2] = palette[i].b;
            rgba[i * 4 + 3] = 255;
        }
        qglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGBA,
                         GL_UNSIGNED_BYTE, rgba);
    }

    qglActiveTexture(GL_TEXTURE0);
    qglBindTexture(GL_TEXTURE_2D, buffer_tex);
    if (w != buffer_tex_w || h != buffer_tex_h)
    {
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED,
                      GL_UNSIGNED_BYTE, buffer);
        buffer_tex_w = w;
        buffer_tex_h = h;
    }
    else
    {
        qglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED,
                         GL_UNSIGNED_BYTE, buffer);
    }

    qglDisable(GL_SCISSOR_TEST);
    qglDisable(GL_DEPTH_TEST);
    // Shadow pixels (an invisible player's weapon) blend over the 3D view.
    qglEnable(GL_BLEND);
    qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    qglViewport(disp_x, disp_y, disp_w, disp_h);
    qglUseProgram(overlay_program);
    qglUniform1i(overlay_u_buffer, 0);
    qglUniform1i(overlay_u_palette, 1);
    qglUniform1i(overlay_u_holes, holes_this_frame);
    qglBindVertexArray(overlay_vao);
    qglDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    holes_this_frame = false;

    // [Daniel DOOM] Vulkan: the frame goes to the swapchain, encoded for
    // SDR or HDR
    if (gl_use_vulkan)
    {
        // where the status bar starts, in the frame (rows go up in GL)
        i_vk_hud_top_window = i_vk_hud_top > 1.0f ? 2.0f
            : ((fbo_h - disp_y - disp_h) + i_vk_hud_top * disp_h) / (float) fbo_h;
        I_VKGL_SwapBuffers(fbo);
        BindFrame();
        return;
    }

    // Scale the frame to the window.  The frame is not cleared: the 2D
    // layer covers all of it every frame, and the 3D view clears its own
    // depth, so it stays readable for screenshots.
    SDL_GL_GetDrawableSize(gl_window, &dw, &dh);
    qglBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    qglBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    qglViewport(0, 0, dw, dh);
    qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    qglClear(GL_COLOR_BUFFER_BIT);
    qglBlitFramebuffer(0, 0, fbo_w, fbo_h, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT,
                       (fbo_w == dw && fbo_h == dh) ? GL_NEAREST : GL_LINEAR);
    SDL_GL_SwapWindow(gl_window);

    // With vsync the driver may queue up to three frames ahead of the
    // screen, each one a refresh of input lag.  Waiting for the GPU to
    // finish the previous frame keeps that to one frame in flight, while
    // the CPU still makes the next frame as the GPU draws this one.
    // (A glFinish here, waiting for this very frame, left the CPU and the
    // GPU taking turns: on OpenGL over Direct3D 12, as on Snapdragon
    // Windows PCs, that missed every other refresh and more.)
    if (gl_vsync_on)
    {
        static i_gl_sync_t last_frame;

        if (last_frame != NULL)
        {
            qglClientWaitSync(last_frame, GL_SYNC_FLUSH_COMMANDS_BIT,
                              100000000ull);   // 100 ms at most
            qglDeleteSync(last_frame);
        }
        last_frame = qglFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    }

    BindFrame();
}

byte *I_GL_ReadPixels(int *w, int *h)
{
    byte *rgb, *row;
    int y;

    UpdateDisplayRect();
    qglBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    qglPixelStorei(GL_PACK_ALIGNMENT, 1);
    rgb = malloc((size_t) disp_w * disp_h * 3);
    row = malloc((size_t) disp_w * 3);
    qglReadPixels(disp_x, disp_y, disp_w, disp_h, GL_RGB, GL_UNSIGNED_BYTE,
                  rgb);
    // GL rows go up; images go down.
    for (y = 0; y < disp_h / 2; ++y)
    {
        byte *a = rgb + (size_t) y * disp_w * 3;
        byte *b = rgb + (size_t) (disp_h - 1 - y) * disp_w * 3;

        memcpy(row, a, disp_w * 3);
        memcpy(a, b, disp_w * 3);
        memcpy(b, row, disp_w * 3);
    }
    free(row);
    *w = disp_w;
    *h = disp_h;
    return rgb;
}

// [Daniel DOOM] free the renderer's device (Vulkan) before the window goes
void I_GL_Shutdown(void)
{
    if (gl_active && gl_use_vulkan)
    {
        ShutdownVulkan();
    }
    gl_active = false;
}
