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
//   Hardware (OpenGL 3.3) video output.  The game's 8-bit screen buffer
//   (menus, status bar, HUD, weapon) is drawn through a palette shader on
//   top of the 3D view that the hardware renderer draws at the window's
//   own resolution.  Pixels of the 2D layer left at I_GL_HOLE show the 3D
//   view through them.
//

#ifndef __I_GLVIDEO__
#define __I_GLVIDEO__

#include <stddef.h>
#include "SDL.h"
#include "doomtype.h"

// The OpenGL types and constants used, declared here instead of including
// SDL_opengl.h, which pulls <windows.h> into the game on Windows.
typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef unsigned int GLbitfield;
typedef unsigned char GLboolean;
typedef unsigned char GLubyte;
typedef int GLint;
typedef int GLsizei;
typedef float GLfloat;
typedef char GLchar;
typedef ptrdiff_t GLintptr;
typedef ptrdiff_t GLsizeiptr;

#define GL_FALSE                  0
#define GL_TRUE                   1
#define GL_TRIANGLES              0x0004
#define GL_TRIANGLE_STRIP         0x0005
#define GL_LEQUAL                 0x0203
#define GL_SRC_ALPHA              0x0302
#define GL_ONE_MINUS_SRC_ALPHA    0x0303
#ifndef GL_ONE
#define GL_ONE                    1
#endif
#define GL_FUNC_ADD               0x8006
#define GL_FUNC_REVERSE_SUBTRACT  0x800B
#define GL_DEPTH_TEST             0x0B71
#define GL_BLEND                  0x0BE2
#define GL_SCISSOR_TEST           0x0C11
#define GL_UNPACK_ALIGNMENT       0x0CF5
#define GL_PACK_ALIGNMENT         0x0D05
#define GL_TEXTURE_2D             0x0DE1
#define GL_UNSIGNED_BYTE          0x1401
#define GL_FLOAT                  0x1406
#define GL_RED                    0x1903
#define GL_RGB                    0x1907
#define GL_RGBA                   0x1908
#define GL_RENDERER               0x1F01
#define GL_VERSION                0x1F02
#define GL_NEAREST                0x2600
#define GL_LINEAR                 0x2601
#define GL_TEXTURE_MAG_FILTER     0x2800
#define GL_TEXTURE_MIN_FILTER     0x2801
#define GL_TEXTURE_WRAP_S         0x2802
#define GL_TEXTURE_WRAP_T         0x2803
#define GL_REPEAT                 0x2901
#define GL_DEPTH_BUFFER_BIT       0x00000100
#define GL_COLOR_BUFFER_BIT       0x00004000
#define GL_RGBA8                  0x8058
#define GL_CLAMP_TO_EDGE          0x812F
#define GL_DEPTH_COMPONENT24      0x81A6
#define GL_RG                     0x8227
#define GL_R8                     0x8229
#define GL_RG8                    0x822B
#define GL_TEXTURE0               0x84C0
#define GL_TEXTURE1               0x84C1
#define GL_TEXTURE2               0x84C2
#define GL_TEXTURE3               0x84C3
#define GL_TEXTURE4               0x84C4
#define GL_TEXTURE5               0x84C5
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST  0x2701
#define GL_NEAREST_MIPMAP_LINEAR  0x2702
#define GL_LINEAR_MIPMAP_LINEAR   0x2703
#define GL_TEXTURE_MAX_ANISOTROPY 0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY 0x84FF
#define GL_ARRAY_BUFFER           0x8892
#define GL_STREAM_DRAW            0x88E0
#define GL_FRAGMENT_SHADER        0x8B30
#define GL_VERTEX_SHADER          0x8B31
#define GL_COMPILE_STATUS         0x8B81
#define GL_LINK_STATUS            0x8B82
#define GL_READ_FRAMEBUFFER       0x8CA8
#define GL_DRAW_FRAMEBUFFER       0x8CA9
#define GL_FRAMEBUFFER_COMPLETE   0x8CD5
#define GL_COLOR_ATTACHMENT0      0x8CE0
#define GL_DEPTH_ATTACHMENT       0x8D00
#define GL_FRAMEBUFFER            0x8D40
#define GL_RENDERBUFFER           0x8D41

// Palette index that no 2D graphic uses at any light level (checked for
// DOOM.WAD and DOOM2.WAD); marks "see through to the 3D view".
#define I_GL_HOLE 251

// [Daniel DOOM] Also unused by any 2D graphic: the weapon of an invisible
// player, drawn as a darker or lighter shadow over the 3D view.
#define I_GL_SHADOW 247
#define I_GL_SHADOW_LIGHT 240

#if defined(_WIN32) && !defined(_WIN64)
#define I_GL_APIENTRY __stdcall
#else
#define I_GL_APIENTRY
#endif

// Fences (GL 3.2): wait for the GPU to reach a point in the stream.
typedef struct __GLsync *i_gl_sync_t;
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#define GL_SYNC_FLUSH_COMMANDS_BIT    0x00000001
#define GL_TIMEOUT_EXPIRED            0x911B
#define GL_WAIT_FAILED                0x911D

// OpenGL entry points, loaded at run time through SDL so the game does
// not link against an OpenGL library.
#define I_GL_FUNCS \
    X(const GLubyte *, GetString, (GLenum name)) \
    X(GLenum, GetError, (void)) \
    X(void, Viewport, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, Scissor, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, Enable, (GLenum cap)) \
    X(void, Disable, (GLenum cap)) \
    X(void, Clear, (GLbitfield mask)) \
    X(void, ClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
    X(void, BlendFunc, (GLenum s, GLenum d)) \
    X(void, BlendEquation, (GLenum mode)) \
    X(void, DepthFunc, (GLenum func)) \
    X(void, DepthMask, (GLboolean flag)) \
    X(void, GenTextures, (GLsizei n, GLuint *t)) \
    X(void, DeleteTextures, (GLsizei n, const GLuint *t)) \
    X(void, BindTexture, (GLenum target, GLuint t)) \
    X(void, ActiveTexture, (GLenum unit)) \
    X(void, TexImage2D, (GLenum target, GLint level, GLint ifmt, GLsizei w, \
                         GLsizei h, GLint border, GLenum fmt, GLenum type, \
                         const void *data)) \
    X(void, TexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, \
                            GLsizei w, GLsizei h, GLenum fmt, GLenum type, \
                            const void *data)) \
    X(void, TexParameteri, (GLenum target, GLenum pname, GLint param)) \
    X(void, PixelStorei, (GLenum pname, GLint param)) \
    X(void, TexParameterf, (GLenum target, GLenum pname, GLfloat param)) \
    X(void, GenerateMipmap, (GLenum target)) \
    X(void, GetFloatv, (GLenum pname, GLfloat *v)) \
    X(void, ColorMask, (GLboolean r, GLboolean g, GLboolean b, GLboolean a)) \
    X(GLuint, CreateShader, (GLenum type)) \
    X(void, ShaderSource, (GLuint s, GLsizei n, const GLchar *const *src, \
                           const GLint *len)) \
    X(void, CompileShader, (GLuint s)) \
    X(void, GetShaderiv, (GLuint s, GLenum pname, GLint *v)) \
    X(void, GetShaderInfoLog, (GLuint s, GLsizei max, GLsizei *len, \
                               GLchar *log)) \
    X(void, DeleteShader, (GLuint s)) \
    X(GLuint, CreateProgram, (void)) \
    X(void, AttachShader, (GLuint p, GLuint s)) \
    X(void, BindAttribLocation, (GLuint p, GLuint index, const GLchar *name)) \
    X(void, LinkProgram, (GLuint p)) \
    X(void, GetProgramiv, (GLuint p, GLenum pname, GLint *v)) \
    X(void, GetProgramInfoLog, (GLuint p, GLsizei max, GLsizei *len, \
                                GLchar *log)) \
    X(void, UseProgram, (GLuint p)) \
    X(GLint, GetUniformLocation, (GLuint p, const GLchar *name)) \
    X(void, Uniform1i, (GLint loc, GLint v)) \
    X(void, Uniform1f, (GLint loc, GLfloat v)) \
    X(void, Uniform2f, (GLint loc, GLfloat a, GLfloat b)) \
    X(void, Uniform3f, (GLint loc, GLfloat a, GLfloat b, GLfloat c)) \
    X(void, Uniform1fv, (GLint loc, GLsizei n, const GLfloat *v)) \
    X(void, Uniform4f, (GLint loc, GLfloat a, GLfloat b, GLfloat c, \
                        GLfloat d)) \
    X(void, GenVertexArrays, (GLsizei n, GLuint *a)) \
    X(void, BindVertexArray, (GLuint a)) \
    X(void, GenBuffers, (GLsizei n, GLuint *b)) \
    X(void, BindBuffer, (GLenum target, GLuint b)) \
    X(void, BufferData, (GLenum target, GLsizeiptr size, const void *data, \
                         GLenum usage)) \
    X(void, BufferSubData, (GLenum target, GLintptr offset, GLsizeiptr size, \
                            const void *data)) \
    X(void, VertexAttribPointer, (GLuint index, GLint size, GLenum type, \
                                  GLboolean norm, GLsizei stride, \
                                  const void *ptr)) \
    X(void, EnableVertexAttribArray, (GLuint index)) \
    X(void, DrawArrays, (GLenum mode, GLint first, GLsizei count)) \
    X(void, Finish, (void)) \
    X(i_gl_sync_t, FenceSync, (GLenum condition, GLbitfield flags)) \
    X(GLenum, ClientWaitSync, (i_gl_sync_t sync, GLbitfield flags, \
                               unsigned long long timeout)) \
    X(void, DeleteSync, (i_gl_sync_t sync)) \
    X(void, GenFramebuffers, (GLsizei n, GLuint *f)) \
    X(void, DeleteFramebuffers, (GLsizei n, const GLuint *f)) \
    X(void, BindFramebuffer, (GLenum target, GLuint f)) \
    X(void, FramebufferRenderbuffer, (GLenum target, GLenum attachment, \
                                      GLenum rbtarget, GLuint rb)) \
    X(GLenum, CheckFramebufferStatus, (GLenum target)) \
    X(void, BlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, \
                              GLint dx0, GLint dy0, GLint dx1, GLint dy1, \
                              GLbitfield mask, GLenum filter)) \
    X(void, GenRenderbuffers, (GLsizei n, GLuint *r)) \
    X(void, DeleteRenderbuffers, (GLsizei n, const GLuint *r)) \
    X(void, BindRenderbuffer, (GLenum target, GLuint r)) \
    X(void, RenderbufferStorage, (GLenum target, GLenum fmt, GLsizei w, \
                                  GLsizei h)) \
    X(void, ReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, \
                         GLenum type, void *data))

#define X(ret, name, args) typedef ret (I_GL_APIENTRY *i_gl_##name##_t) args; \
                           extern i_gl_##name##_t qgl##name;
I_GL_FUNCS
#undef X

// [Daniel DOOM] hardware renderer look:
//   gl_texture_filter: 0 none (sharp pixels), 1 none with mipmaps (sharp
//     up close, no shimmer in the distance), 2 bilinear, 3 trilinear
//   gl_anisotropy: 1 (off) to 16
//   gl_smooth_light: 1 light fades smoothly with distance and true colour,
//     0 the 32 COLORMAP bands of the software renderer
// With filter 0 and smooth light 0 the 3D view uses the game's palette
// and COLORMAP exactly, as the software renderer does.
extern int gl_texture_filter;
extern int gl_anisotropy;
extern int gl_smooth_light;
// gl_true_color: 0 the 3D view goes through Doom's palette and COLORMAP
//   exactly (filter and smooth light do not apply), 1 true colour
// gl_true_pitch: 1 looking up and down turns the camera (true 3D),
//   0 the view is sheared as in the software renderer
// gl_sky_dome: 1 the sky is a dome that fades into a cap, 0 it repeats
//   up the screen as in the software renderer
// gl_sprite_lift: 1 sprites that would sink into the floor are lifted
extern int gl_true_color;
extern int gl_true_pitch;
extern int gl_sky_dome;
extern int gl_sprite_lift;

// Ask for an OpenGL window, or a Vulkan one (call before SDL_CreateWindow);
// returns the extra SDL window flags.
int I_GL_WindowFlags(void);

// [Daniel DOOM] The hardware renderer runs on Vulkan (with HDR) when
// vid_vulkan is on and the GPU has it, else on OpenGL 3.3.
boolean I_GL_UsingVulkan(void);
// Vulkan failed: the next I_GL_WindowFlags asks for OpenGL.
void I_GL_DisableVulkan(void);
void I_GL_Shutdown(void);

// Create the context for the window.  Returns false (and the game falls
// back to software output) if OpenGL 3.3 is not available.
boolean I_GL_Init(SDL_Window *window, boolean vsync);
boolean I_GL_Active(void);

// [Daniel DOOM] the driver's name for the GPU; why OpenGL could not be
// used ("" when it could).
const char *I_GL_RendererName(void);
const char *I_GL_FailReason(void);
void I_GL_SetFailReason(const char *reason);
void I_GL_SetVsync(boolean vsync);

// Draw the 8-bit buffer (w x h, shown at w x display_h) over the frame,
// show it, and clear for the next one.
void I_GL_Present(const byte *buffer, int w, int h, int display_h,
                  const SDL_Color *palette, boolean palette_changed);

// Size of the 8-bit buffer and the height it is shown at (aspect ratio
// correction); call whenever the resolution changes.
void I_GL_SetBufferSize(int w, int h, int display_h);

// Map a rectangle of the 8-bit buffer (top-left origin) to pixels of the
// frame being drawn, for glViewport/glScissor (bottom-left origin).
void I_GL_BufferRectToWindow(int x, int y, int w, int h, int *out);

// Resolution of the 3D view as a percentage of the window's (100 = the
// window's own pixels; 200 on a 1920x1080 window renders 3840x2160 and
// scales it down).
void I_GL_SetRenderScale(int percent);

// Copy the last frame shown (the game's area, without pillarboxes) as
// top-down RGB24.  Returns a malloc'ed buffer.
byte *I_GL_ReadPixels(int *w, int *h);

// Size of the frame being drawn.
void I_GL_FrameSize(int *w, int *h);

// The current 256x1 RGBA palette texture, for the 3D renderer.
GLuint I_GL_PaletteTexture(void);

// The 3D renderer drew this frame: treat I_GL_HOLE pixels as see-through.
void I_GL_UseHoles(void);

// Compile and link a shader program (GLSL 330 core, the version line is
// added).  Attribute locations are bound in order from attribs[].
GLuint I_GL_Program(const char *vs, const char *fs, const char **attribs,
                    int numattribs);

#endif
