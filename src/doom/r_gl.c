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
//   Hardware (OpenGL 3.3) 3D view.
//
//   Textures stay 8-bit: each texel is a palette index and an alpha.
//   The fragment shader picks the COLORMAP row the software renderer
//   would use at that distance and light level, then looks the colour up
//   in the current palette, so lighting, invulnerability, light amp and
//   damage/pickup flashes look as they do in software, but at the
//   window's own resolution (3840x2160 on a 4K display) and without the
//   software renderer's per-column cost.
//
//   Milestone 1: walls, floors, ceilings, sky, sprites, masked middle
//   textures.  Everything in the level is drawn each frame (no BSP
//   culling); a 2016-era GPU handles that easily for vanilla-sized maps.
//

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i_glvideo.h"
#include "i_video.h"
#include "i_swap.h"
#include "doomstat.h"
#include "p_local.h"
#include "r_local.h"
#include "r_sky.h"
#include "r_gl.h"
#include "w_wad.h"
#include "z_zone.h"
#include "p_mapformat.h"
#include "d_loop.h"

#define NEAR_Z  2.0f
#define FAR_Z   65536.0f

extern int scaledviewwidth_nonwide;
extern int numtextures;
extern int *texturewidth;
extern void R_MaybeInterpolateSector(sector_t *sector);

// ---------------------------------------------------------------------
// Vertex batches, one per texture.

typedef struct
{
    float x, y, z;      // world position (map units, z up)
    float u, v;         // texture coordinates (texture repeats)
    float light;        // COLORMAP start row for this light level
    float mode;         // 0 wall/sprite scale light, 1 flat light, 2 full
} glvert_t;

#define MODE_SCALE 0.0f
#define MODE_FLAT  1.0f
#define MODE_FULL  2.0f
// A wall section with no texture: the plane at height u shows through,
// as the software renderer's visplanes bleed into it (MODE_FLAT light).
#define MODE_FILL  3.0f

typedef struct
{
    GLuint tex;
    int w, h;
    glvert_t *verts;
    int num, max;
    int frame;
    boolean listed;
} gltex_t;

static gltex_t *walltex;
static int num_walltex;
static gltex_t *flattex;
static int num_flattex;
static gltex_t *spritetex;
static int num_spritetex;

static gltex_t **used;
static int num_used, max_used;
static int frame_count;

// Sky step quads (drawn with the sky shader).
static gltex_t sky_batch;

// Shadow (fuzz) and translucent sprites, drawn back to front.
typedef struct
{
    gltex_t *t;
    glvert_t v[6];
    float depth;
    boolean shadow;
} transsprite_t;

static transsprite_t *trans;
static int num_trans, max_trans;

// ---------------------------------------------------------------------
// Floor and ceiling polygons for each subsector, carved from the BSP.

typedef struct
{
    double x, y;
} pt_t;

typedef struct
{
    float *xy;      // num * 2
    int num;
} sspoly_t;

static sspoly_t *sspolys;
static int num_sspolys;
static boolean level_ready;

// ---------------------------------------------------------------------
// GL objects

static boolean gl_ready, gl_failed;
static GLuint world_prog, sky_prog;
static GLuint vao, vbo;
static GLuint colormap_tex;
static size_t vbo_size;

typedef struct
{
    GLint viewpos, viewz, fwd, right, proj, pitch, zparams;
    GLint tex, colormap, palette, fixedrow, lightparams, alpha, shadow;
    GLint full, viewport, sky;
} uniforms_t;

static uniforms_t wu, su;

static const char *attribs[] = { "a_pos", "a_uv", "a_light" };

static const char world_vs[] =
    "in vec3 a_pos;\n"
    "in vec2 a_uv;\n"
    "in vec2 a_light;\n"
    "uniform vec2 u_viewpos;\n"
    "uniform float u_viewz;\n"
    "uniform vec2 u_fwd;\n"
    "uniform vec2 u_right;\n"
    "uniform vec3 u_proj;\n"     // f_x, f_y, shear
    "uniform vec2 u_pitch;\n"    // cos, sin of the view pitch
    "uniform vec2 u_zparams;\n"
    "uniform int u_full;\n"
    "out vec2 v_uv;\n"
    "out vec2 v_light;\n"
    "out float v_depth;\n"
    "out vec3 v_world;\n"
    "void main() {\n"
    "    v_world = a_pos;\n"
    "    if (u_full != 0) {\n"
    "        vec2 p = vec2((gl_VertexID & 1) * 2 - 1,"
    " (gl_VertexID >> 1) * 2 - 1);\n"
    "        gl_Position = vec4(p, 1.0, 1.0);\n"
    "        v_uv = vec2(0.0); v_light = vec2(0.0); v_depth = 1.0;\n"
    "        return;\n"
    "    }\n"
    "    vec2 d = a_pos.xy - u_viewpos;\n"
    "    float f = dot(d, u_fwd);\n"
    "    float r = dot(d, u_right);\n"
    "    float up = a_pos.z - u_viewz;\n"
    // True perspective: rotate the view by the look pitch instead of
    // shearing it as the software renderer does.  Lighting still uses the
    // level distance f, as software does.
    "    float vf = f * u_pitch.x + up * u_pitch.y;\n"
    "    float vu = up * u_pitch.x - f * u_pitch.y;\n"
    "    gl_Position = vec4(u_proj.x * r, u_proj.y * vu,\n"
    "                       u_zparams.x * vf + u_zparams.y, vf);\n"
    "    v_uv = a_uv;\n"
    "    v_light = a_light;\n"
    "    v_depth = f;\n"
    "}\n";

static const char world_fs[] =
    "in vec2 v_uv;\n"
    "in vec2 v_light;\n"
    "in float v_depth;\n"
    "out vec4 color;\n"
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_colormap;\n"
    "uniform sampler2D u_palette;\n"
    "uniform int u_fixedrow;\n"
    // LIGHTSCALESHIFT, MAXLIGHTSCALE, LIGHTZSHIFT, MAXLIGHTZ
    "uniform vec4 u_lightparams;\n"
    "uniform float u_alpha;\n"
    "uniform int u_shadow;\n"
    "uniform vec2 u_viewpos;\n"
    "uniform float u_viewz;\n"
    "in vec3 v_world;\n"
    "void main() {\n"
    "    vec2 uv = v_uv;\n"
    "    vec2 light = v_light;\n"
    "    float vdepth = v_depth;\n"
    "    if (v_light.y > 2.5) {\n"
    // Where the eye's ray through this point meets the plane at height
    // v_uv.x: the flat there, lit as a flat at that distance.
    "        float k = (v_uv.x - u_viewz) / (v_world.z - u_viewz);\n"
    "        if (k <= 0.0) discard;\n"
    "        vec2 hit = u_viewpos + (v_world.xy - u_viewpos) * k;\n"
    "        uv = vec2(hit.x, -hit.y) / 64.0;\n"
    "        light = vec2(v_light.x, 1.0);\n"
    "        vdepth = v_depth * k;\n"
    "    }\n"
    "    vec2 t = texture(u_tex, uv).rg;\n"
    "    if (t.g < 0.5) discard;\n"
    "    if (u_shadow != 0) { color = vec4(0.0, 0.0, 0.0, u_alpha);"
    " return; }\n"
    "    int index = int(t.r * 255.0 + 0.5);\n"
    "    int row;\n"
    "    float depth = max(vdepth, 1.0);\n"
    "    if (u_fixedrow >= 0) {\n"
    "        row = u_fixedrow;\n"
    "    } else if (light.y > 1.5) {\n"
    "        row = 0;\n"
    "    } else if (light.y > 0.5) {\n"
    // zlight[][]: distance in units of 2^LIGHTZSHIFT fixed
    "        float j = min(floor(depth * 65536.0 / exp2(u_lightparams.z)),\n"
    "                      u_lightparams.w - 1.0);\n"
    "        float scale = floor(floor(160.0 * 4294967296.0 /\n"
    "                      ((j + 1.0) * exp2(u_lightparams.z)))\n"
    "                      / exp2(u_lightparams.x));\n"
    "        row = int(light.x) - int(scale) / 2;\n"
    "    } else {\n"
    // scalelight[][]: projection 160 at 320 wide
    "        float j = min(floor(160.0 * 65536.0 / depth\n"
    "                      / exp2(u_lightparams.x)),\n"
    "                      u_lightparams.y - 1.0);\n"
    "        row = int(light.x) - int(j) / 2;\n"
    "    }\n"
    "    row = clamp(row, 0, 31);\n"
    "    if (u_fixedrow >= 0) row = u_fixedrow;\n"
    "    int pal = int(texelFetch(u_colormap, ivec2(index, row), 0).r"
    " * 255.0 + 0.5);\n"
    "    color = vec4(texelFetch(u_palette, ivec2(pal, 0), 0).rgb,"
    " u_alpha);\n"
    "}\n";

// The sky, as a dome around the view: the column comes from the direction
// of the pixel's view ray, the row from its elevation (matching the
// software renderer near the horizon).  Above the texture's top and below
// its bottom it fades into the average colour of that edge, as hardware
// Doom ports draw it, so looking straight up shows no seams or repeats.
static const char sky_fs[] =
    "in vec2 v_uv;\n"
    "in vec2 v_light;\n"
    "in float v_depth;\n"
    "out vec4 color;\n"
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_colormap;\n"
    "uniform sampler2D u_palette;\n"
    "uniform vec4 u_viewport;\n"
    "uniform vec3 u_proj;\n"
    "uniform vec2 u_pitch;\n"
    // view angle (turns), texture mid, rows per unit of NDC y, fixed row
    "uniform vec4 u_sky;\n"
    "vec3 Texel(int col, int row) {\n"
    "    int index = int(texelFetch(u_tex, ivec2(col, row), 0).r * 255.0"
    " + 0.5);\n"
    "    int pal = int(texelFetch(u_colormap, ivec2(index, int(u_sky.w)),"
    " 0).r * 255.0 + 0.5);\n"
    "    return texelFetch(u_palette, ivec2(pal, 0), 0).rgb;\n"
    "}\n"
    "vec3 EdgeColor(int row, int width) {\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int i = 0; i < 16; i++) {\n"
    "        sum += Texel((i * width) / 16 + width / 32, row);\n"
    "    }\n"
    "    return sum / 16.0;\n"
    "}\n"
    "void main() {\n"
    "    vec2 ndc = (gl_FragCoord.xy - u_viewport.xy) / u_viewport.zw"
    " * 2.0 - 1.0;\n"
    // The pixel's view ray, turned back from the pitched view to level.
    "    float vu = ndc.y / u_proj.y;\n"
    "    float side = ndc.x / u_proj.x;\n"
    "    float f = u_pitch.x - vu * u_pitch.y;\n"
    "    float up = u_pitch.y + vu * u_pitch.x;\n"
    "    float a = u_sky.x - atan(side, f) / 6.28318530718;\n"
    "    float el = atan(up, length(vec2(f, side)));\n"
    "    ivec2 size = textureSize(u_tex, 0);\n"
    "    int col = int(floor(fract(a) * 1024.0)) % size.x;\n"
    "    float h = float(size.y);\n"
    // the software renderer wraps the rows: its horizon row is the mid
    // wrapped into the texture
    "    float mid = mod(u_sky.y, h);\n"
    // rows per radian: as the software renderer near the horizon, but
    // steep enough that the texture's top is reached by 55 degrees up
    "    float k = max(u_proj.y * u_sky.z, mid / 0.96);\n"
    "    float v = mid - k * el;\n"
    // then it fades into the top colour over the next 20 degrees
    "    float fade = k * 0.35;\n"
    "    if (v < 0.0) {\n"
    "        float t = clamp(-v / fade, 0.0, 1.0);\n"
    "        color = vec4(mix(Texel(col, 0), EdgeColor(0, size.x),"
    " smoothstep(0.0, 1.0, t)), 1.0);\n"
    "    } else if (v >= h) {\n"
    "        float t = clamp((v - h) / (fade * 0.3), 0.0, 1.0);\n"
    "        color = vec4(mix(Texel(col, size.y - 1),"
    " EdgeColor(size.y - 1, size.x), smoothstep(0.0, 1.0, t)), 1.0);\n"
    "    } else {\n"
    "        color = vec4(Texel(col, int(floor(v))), 1.0);\n"
    "    }\n"
    "}\n";

static void GetUniforms(GLuint prog, uniforms_t *u)
{
    u->viewpos = qglGetUniformLocation(prog, "u_viewpos");
    u->viewz = qglGetUniformLocation(prog, "u_viewz");
    u->fwd = qglGetUniformLocation(prog, "u_fwd");
    u->right = qglGetUniformLocation(prog, "u_right");
    u->proj = qglGetUniformLocation(prog, "u_proj");
    u->pitch = qglGetUniformLocation(prog, "u_pitch");
    u->zparams = qglGetUniformLocation(prog, "u_zparams");
    u->tex = qglGetUniformLocation(prog, "u_tex");
    u->colormap = qglGetUniformLocation(prog, "u_colormap");
    u->palette = qglGetUniformLocation(prog, "u_palette");
    u->fixedrow = qglGetUniformLocation(prog, "u_fixedrow");
    u->lightparams = qglGetUniformLocation(prog, "u_lightparams");
    u->alpha = qglGetUniformLocation(prog, "u_alpha");
    u->shadow = qglGetUniformLocation(prog, "u_shadow");
    u->full = qglGetUniformLocation(prog, "u_full");
    u->viewport = qglGetUniformLocation(prog, "u_viewport");
    u->sky = qglGetUniformLocation(prog, "u_sky");
}

static boolean InitGL(void)
{
    const byte *colormap;
    int i;

    if (gl_ready)
    {
        return true;
    }
    if (gl_failed)
    {
        return false;
    }

    world_prog = I_GL_Program(world_vs, world_fs, attribs, 3);
    sky_prog = I_GL_Program(world_vs, sky_fs, attribs, 3);
    if (world_prog == 0 || sky_prog == 0)
    {
        printf("R_GL: shaders failed; using the software renderer\n");
        gl_failed = true;
        I_SetRendererLabel("Software (hardware failed: the 3D shaders did "
                           "not compile; see daniel-doom.log)");
        return false;
    }
    GetUniforms(world_prog, &wu);
    GetUniforms(sky_prog, &su);

    qglGenVertexArrays(1, &vao);
    qglBindVertexArray(vao);
    qglGenBuffers(1, &vbo);
    qglBindBuffer(GL_ARRAY_BUFFER, vbo);
    qglVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glvert_t),
                           (void *) 0);
    qglVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(glvert_t),
                           (void *) (3 * sizeof(float)));
    qglVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(glvert_t),
                           (void *) (5 * sizeof(float)));
    for (i = 0; i < 3; ++i)
    {
        qglEnableVertexAttribArray(i);
    }

    // The 34 COLORMAP rows (32 light levels, invulnerability, black).
    colormap = W_CacheLumpName("COLORMAP", PU_STATIC);
    qglGenTextures(1, &colormap_tex);
    qglBindTexture(GL_TEXTURE_2D, colormap_tex);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256, 34, 0, GL_RED,
                  GL_UNSIGNED_BYTE, colormap);

    num_walltex = numtextures;
    walltex = calloc(num_walltex, sizeof(*walltex));
    num_flattex = numflats;
    flattex = calloc(num_flattex, sizeof(*flattex));
    num_spritetex = numspritelumps;
    spritetex = calloc(num_spritetex, sizeof(*spritetex));

    gl_ready = true;
    return true;
}

boolean R_GL_Active(void)
{
    return I_GL_Active() && !gl_failed;
}

// ---------------------------------------------------------------------
// Textures

static void Upload(gltex_t *t, const byte *texels, int w, int h,
                   boolean repeat)
{
    qglGenTextures(1, &t->tex);
    qglBindTexture(GL_TEXTURE_2D, t->tex);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                     repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                     repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    qglTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, w, h, 0, GL_RG,
                  GL_UNSIGNED_BYTE, texels);
    t->w = w;
    t->h = h;
}

void R_GL_DrawPatchInto(const patch_t *patch, int x0, int y0,
                        byte *out, int w, int h)
{
    const int pw = SHORT(patch->width);
    int x;

    for (x = 0; x < pw; x++)
    {
        const column_t *column = (const column_t *) ((const byte *) patch
                                    + LONG(patch->columnofs[x]));
        const int tx = x0 + x;
        int top = -1;

        if (tx < 0 || tx >= w)
        {
            continue;
        }
        while (column->topdelta != 0xff)
        {
            const byte *source = (const byte *) column + 3;
            int n;

            top = column->topdelta <= top ? top + column->topdelta
                                          : column->topdelta;
            for (n = 0; n < column->length; n++)
            {
                const int y = y0 + top + n;

                if (y >= 0 && y < h)
                {
                    out[(y * w + tx) * 2] = source[n];
                    out[(y * w + tx) * 2 + 1] = 255;
                }
            }
            column = (const column_t *) ((const byte *) column
                                         + column->length + 4);
        }
    }
}

static gltex_t *WallTexture(int texnum)
{
    gltex_t *t;

    if (texnum <= 0 || texnum >= num_walltex)
    {
        return NULL;
    }
    t = &walltex[texnum];
    if (t->tex == 0)
    {
        const int w = texturewidth[texnum];
        const int h = textureheight[texnum] >> FRACBITS;
        byte *texels = malloc((size_t) w * h * 2);

        R_GL_CompositeTexture(texnum, texels);
        Upload(t, texels, w, h, true);
        free(texels);
    }
    return t;
}

static gltex_t *FlatTexture(int flatnum)
{
    gltex_t *t;

    if (flatnum < 0 || flatnum >= num_flattex)
    {
        return NULL;
    }
    t = &flattex[flatnum];
    if (t->tex == 0)
    {
        const int lump = firstflat + flatnum;
        const byte *src = W_CacheLumpNum(lump, PU_CACHE);
        const int len = W_LumpLength(lump);
        byte texels[64 * 64 * 2];
        int i;

        for (i = 0; i < 64 * 64; ++i)
        {
            texels[i * 2] = i < len ? src[i] : 0;
            texels[i * 2 + 1] = 255;
        }
        Upload(t, texels, 64, 64, true);
    }
    return t;
}

static gltex_t *SpriteTexture(int lump)
{
    gltex_t *t;

    if (lump < 0 || lump >= num_spritetex)
    {
        return NULL;
    }
    t = &spritetex[lump];
    if (t->tex == 0)
    {
        const patch_t *patch = W_CacheLumpNum(firstspritelump + lump,
                                              PU_CACHE);
        const int w = MAX(SHORT(patch->width), 1);
        const int h = MAX(SHORT(patch->height), 1);
        byte *texels = calloc((size_t) w * h, 2);

        R_GL_DrawPatchInto(patch, 0, 0, texels, w, h);
        Upload(t, texels, w, h, false);
        free(texels);
    }
    return t;
}

// ---------------------------------------------------------------------
// Batching

static void UseBatch(gltex_t *t)
{
    if (t->frame != frame_count)
    {
        t->frame = frame_count;
        t->num = 0;
        t->listed = false;
    }
    if (!t->listed)
    {
        if (num_used == max_used)
        {
            max_used = max_used ? max_used * 2 : 256;
            used = realloc(used, max_used * sizeof(*used));
        }
        used[num_used++] = t;
        t->listed = true;
    }
}

static glvert_t *AddVerts(gltex_t *t, int n)
{
    glvert_t *v;

    UseBatch(t);
    if (t->num + n > t->max)
    {
        t->max = MAX(t->max * 2, t->num + n + 64);
        t->verts = realloc(t->verts, t->max * sizeof(*t->verts));
    }
    v = t->verts + t->num;
    t->num += n;
    return v;
}

static void SetVert(glvert_t *v, float x, float y, float z, float u,
                    float vv, float light, float mode)
{
    v->x = x;
    v->y = y;
    v->z = z;
    v->u = u;
    v->v = vv;
    v->light = light;
    v->mode = mode;
}

// A vertical quad from (x1,y1) to (x2,y2), z from zbot to ztop.
// u1/u2 in texels along the wall, vtop is the world z of texture row 0.
static void AddWallQuad(gltex_t *t, float x1, float y1, float x2, float y2,
                        float zbot, float ztop, float u1, float u2,
                        float vtop, float light)
{
    glvert_t *v;
    const float iw = 1.0f / t->w, ih = 1.0f / t->h;
    const float vt = (vtop - ztop) * ih, vb = (vtop - zbot) * ih;

    if (ztop <= zbot)
    {
        return;
    }
    v = AddVerts(t, 6);
    SetVert(&v[0], x1, y1, ztop, u1 * iw, vt, light, MODE_SCALE);
    SetVert(&v[1], x1, y1, zbot, u1 * iw, vb, light, MODE_SCALE);
    SetVert(&v[2], x2, y2, zbot, u2 * iw, vb, light, MODE_SCALE);
    v[3] = v[0];
    v[4] = v[2];
    SetVert(&v[5], x2, y2, ztop, u2 * iw, vt, light, MODE_SCALE);
}

// A wall section with no texture (a mapping error the original renderer
// hides): the plane at planez, flat t, is projected through it, as the
// software renderer's visplane of the sector behind bleeds into the gap.
static void AddFillQuad(gltex_t *t, float x1, float y1, float x2, float y2,
                        float zbot, float ztop, float planez, float light)
{
    glvert_t *v;

    if (t == NULL || ztop <= zbot)
    {
        return;
    }
    v = AddVerts(t, 6);
    SetVert(&v[0], x1, y1, ztop, planez, 0, light, MODE_FILL);
    SetVert(&v[1], x1, y1, zbot, planez, 0, light, MODE_FILL);
    SetVert(&v[2], x2, y2, zbot, planez, 0, light, MODE_FILL);
    v[3] = v[0];
    v[4] = v[2];
    SetVert(&v[5], x2, y2, ztop, planez, 0, light, MODE_FILL);
}

static void AddSkyQuad(float x1, float y1, float x2, float y2,
                       float zbot, float ztop)
{
    glvert_t *v;

    if (ztop <= zbot)
    {
        return;
    }
    v = AddVerts(&sky_batch, 6);
    SetVert(&v[0], x1, y1, ztop, 0, 0, 0, 0);
    SetVert(&v[1], x1, y1, zbot, 0, 0, 0, 0);
    SetVert(&v[2], x2, y2, zbot, 0, 0, 0, 0);
    v[3] = v[0];
    v[4] = v[2];
    SetVert(&v[5], x2, y2, ztop, 0, 0, 0, 0);
}

// ---------------------------------------------------------------------
// Light

static int StartMap(int lightnum)
{
    if (lightnum < 0)
    {
        lightnum = 0;
    }
    else if (lightnum >= LIGHTLEVELS)
    {
        lightnum = LIGHTLEVELS - 1;
    }
    return ((LIGHTLEVELS - LIGHTBRIGHT - lightnum) * 2) * NUMCOLORMAPS
           / LIGHTLEVELS;
}

static int SectorLight(const sector_t *sec)
{
    return (sec->rlightlevel >> LIGHTSEGSHIFT) + extralight * LIGHTBRIGHT;
}

// ---------------------------------------------------------------------
// Subsector polygons

static int ClipPoly(const pt_t *in, int n, pt_t *out,
                    double px, double py, double dx, double dy, int keep)
{
    // keep 0: the right (front) side of the line through p along d.
    const double len = sqrt(dx * dx + dy * dy);
    int i, num = 0;

    if (len <= 0.0)
    {
        memcpy(out, in, n * sizeof(*in));
        return n;
    }

    for (i = 0; i < n; ++i)
    {
        const pt_t *a = &in[i], *b = &in[(i + 1) % n];
        double da = (dx * (a->y - py) - dy * (a->x - px)) / len;
        double db = (dx * (b->y - py) - dy * (b->x - px)) / len;

        if (keep)
        {
            da = -da;
            db = -db;
        }
        // Inside is da <= 0 (with a little slack for the seg's own line).
        if (da <= 0.01)
        {
            out[num++] = *a;
        }
        if ((da < -0.01 && db > 0.01) || (da > 0.01 && db < -0.01))
        {
            const double f = da / (da - db);

            out[num].x = a->x + (b->x - a->x) * f;
            out[num].y = a->y + (b->y - a->y) * f;
            ++num;
        }
    }
    return num;
}

static void CarveSubsector(int ssnum, const pt_t *poly, int n)
{
    const subsector_t *ss = &subsectors[ssnum];
    pt_t *a = malloc((n + ss->numlines + 4) * sizeof(*a));
    pt_t *b = malloc((n + ss->numlines + 4) * sizeof(*b));
    sspoly_t *out = &sspolys[ssnum];
    int i;

    memcpy(a, poly, n * sizeof(*a));
    for (i = 0; i < ss->numlines && n >= 3; ++i)
    {
        const seg_t *seg = &segs[ss->firstline + i];
        const double x1 = seg->v1->x / 65536.0, y1 = seg->v1->y / 65536.0;
        const double x2 = seg->v2->x / 65536.0, y2 = seg->v2->y / 65536.0;
        pt_t *t;

        n = ClipPoly(a, n, b, x1, y1, x2 - x1, y2 - y1, 0);
        t = a;
        a = b;
        b = t;
    }

    free(out->xy);
    out->xy = NULL;
    out->num = 0;
    if (n >= 3)
    {
        out->xy = malloc(n * 2 * sizeof(float));
        out->num = n;
        for (i = 0; i < n; ++i)
        {
            out->xy[i * 2] = (float) a[i].x;
            out->xy[i * 2 + 1] = (float) a[i].y;
        }
    }
    free(a);
    free(b);
}

static void CarveNode(int nodenum, const pt_t *poly, int n)
{
    const node_t *node;
    pt_t *front, *back;
    int nf, nb;

    if (nodenum & NF_SUBSECTOR)
    {
        const int ss = nodenum == -1 ? 0 : (nodenum & ~NF_SUBSECTOR);

        if (ss < num_sspolys)
        {
            CarveSubsector(ss, poly, n);
        }
        return;
    }

    node = &nodes[nodenum];
    front = malloc((n + 4) * sizeof(*front));
    back = malloc((n + 4) * sizeof(*back));
    nf = ClipPoly(poly, n, front, node->x / 65536.0, node->y / 65536.0,
                  node->dx / 65536.0, node->dy / 65536.0, 0);
    nb = ClipPoly(poly, n, back, node->x / 65536.0, node->y / 65536.0,
                  node->dx / 65536.0, node->dy / 65536.0, 1);
    CarveNode(node->children[0], front, nf);
    CarveNode(node->children[1], back, nb);
    free(front);
    free(back);
}

void R_GL_LevelLoaded(void)
{
    double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
    pt_t box[4];
    int i;

    level_ready = false;
    if (!R_GL_Active())
    {
        return;
    }

    for (i = 0; i < num_sspolys; ++i)
    {
        free(sspolys[i].xy);
    }
    free(sspolys);
    num_sspolys = numsubsectors;
    sspolys = calloc(num_sspolys, sizeof(*sspolys));

    for (i = 0; i < numvertexes; ++i)
    {
        const double x = vertexes[i].x / 65536.0, y = vertexes[i].y / 65536.0;

        minx = MIN(minx, x);
        miny = MIN(miny, y);
        maxx = MAX(maxx, x);
        maxy = MAX(maxy, y);
    }
    box[0].x = minx - 64; box[0].y = miny - 64;
    box[1].x = minx - 64; box[1].y = maxy + 64;
    box[2].x = maxx + 64; box[2].y = maxy + 64;
    box[3].x = maxx + 64; box[3].y = miny - 64;

    if (numnodes > 0)
    {
        CarveNode(numnodes - 1, box, 4);
    }
    else if (num_sspolys > 0)
    {
        CarveSubsector(0, box, 4);
    }
    level_ready = true;
}

// ---------------------------------------------------------------------
// Per frame geometry

static float view_x, view_y, view_z, view_cos, view_sin;

static boolean IsSky(int pic)
{
    return pic == skyflatnum;
}

static void AddSeg(const seg_t *seg)
{
    const side_t *side = seg->sidedef;
    const line_t *line = seg->linedef;
    const sector_t *front = seg->frontsector, *back = seg->backsector;
    const float x1 = seg->v1->x / 65536.0f, y1 = seg->v1->y / 65536.0f;
    const float x2 = seg->v2->x / 65536.0f, y2 = seg->v2->y / 65536.0f;
    const float dx = x2 - x1, dy = y2 - y1;
    const float len = sqrtf(dx * dx + dy * dy);
    float u1, u2, ffloor, fceil, light;
    gltex_t *t;

    if (side == NULL || line == NULL || front == NULL)
    {
        return;
    }
    // Only the side facing the viewer.
    if (dx * (view_y - y1) - dy * (view_x - x1) > 0.0f)
    {
        return;
    }

    u1 = (seg->offset + side->textureoffset) / 65536.0f;
    u2 = u1 + len;
    ffloor = front->interpfloorheight / 65536.0f;
    fceil = front->interpceilingheight / 65536.0f;
    light = (float) StartMap(SectorLight(front) + seg->fakecontrast);

    if (back == NULL)
    {
        t = WallTexture(texturetranslation[side->midtexture]);
        if (t != NULL)
        {
            const float vtop = (line->flags & ML_DONTPEGBOTTOM)
                             ? ffloor + t->h : fceil;

            AddWallQuad(t, x1, y1, x2, y2, ffloor, fceil, u1, u2,
                        vtop + side->rowoffset / 65536.0f, light);
        }
        return;
    }

    {
        const float bfloor = back->interpfloorheight / 65536.0f;
        const float bceil = back->interpceilingheight / 65536.0f;
        const boolean bothsky = IsSky(front->ceilingpic)
                             && IsSky(back->ceilingpic);

        // Upper
        if (bceil < fceil)
        {
            if (bothsky)
            {
                // Sky hack: nothing is drawn, and the sky shows down to
                // the lower of the two ceilings.
                glvert_t *v = AddVerts(&sky_batch, 6);

                SetVert(&v[0], x1, y1, fceil, 0, 0, 0, 0);
                SetVert(&v[1], x1, y1, bceil, 0, 0, 0, 0);
                SetVert(&v[2], x2, y2, bceil, 0, 0, 0, 0);
                v[3] = v[0];
                v[4] = v[2];
                SetVert(&v[5], x2, y2, fceil, 0, 0, 0, 0);
            }
            else if ((t = WallTexture(texturetranslation[side->toptexture]))
                     != NULL)
            {
                const float vtop = (line->flags & ML_DONTPEGTOP)
                                 ? fceil : bceil + t->h;

                AddWallQuad(t, x1, y1, x2, y2, MAX(bceil, ffloor), fceil,
                            u1, u2, vtop + side->rowoffset / 65536.0f,
                            light);
            }
            else if (side->toptexture == 0)
            {
                if (IsSky(back->ceilingpic))
                {
                    AddSkyQuad(x1, y1, x2, y2, MAX(bceil, ffloor), fceil);
                }
                else if (view_z < bceil)
                {
                    AddFillQuad(FlatTexture(flattranslation[back->ceilingpic]),
                                x1, y1, x2, y2, MAX(bceil, ffloor), fceil,
                                bceil, (float) StartMap(SectorLight(back)));
                }
            }
        }

        // Lower
        if (bfloor > ffloor)
        {
            t = WallTexture(texturetranslation[side->bottomtexture]);
            if (t != NULL && !(IsSky(front->floorpic)
                               && IsSky(back->floorpic)))
            {
                const float vtop = (line->flags & ML_DONTPEGBOTTOM)
                                 ? fceil : bfloor;

                AddWallQuad(t, x1, y1, x2, y2, ffloor, MIN(bfloor, fceil),
                            u1, u2, vtop + side->rowoffset / 65536.0f,
                            light);
            }
            else if (side->bottomtexture == 0 && !IsSky(back->floorpic)
                     && view_z > bfloor)
            {
                AddFillQuad(FlatTexture(flattranslation[back->floorpic]),
                            x1, y1, x2, y2, ffloor, MIN(bfloor, fceil),
                            bfloor, (float) StartMap(SectorLight(back)));
            }
        }

        // Masked middle: drawn once, not tiled vertically.
        t = WallTexture(texturetranslation[side->midtexture]);
        if (t != NULL)
        {
            const float lo = MAX(ffloor, bfloor), hi = MIN(fceil, bceil);
            float top, bottom;

            if (line->flags & ML_DONTPEGBOTTOM)
            {
                top = lo + t->h;
            }
            else
            {
                top = hi;
            }
            top += side->rowoffset / 65536.0f;
            bottom = top - t->h;
            // Clip to the opening; keep row 0 at the texture's top.
            AddWallQuad(t, x1, y1, x2, y2, MAX(bottom, lo), MIN(top, hi),
                        u1, u2, top, light);
        }
    }
}

static void AddFlats(int ssnum)
{
    const sspoly_t *p = &sspolys[ssnum];
    const sector_t *sec = subsectors[ssnum].sector;
    const float floorz = sec->interpfloorheight / 65536.0f;
    const float ceilz = sec->interpceilingheight / 65536.0f;
    float light;
    int i;

    if (p->num < 3)
    {
        return;
    }
    light = (float) StartMap(SectorLight(sec));

    if (view_z > floorz && !IsSky(sec->floorpic))
    {
        gltex_t *t = FlatTexture(flattranslation[sec->floorpic]);

        if (t != NULL)
        {
            glvert_t *v = AddVerts(t, (p->num - 2) * 3);

            for (i = 1; i < p->num - 1; ++i, v += 3)
            {
                SetVert(&v[0], p->xy[0], p->xy[1], floorz,
                        p->xy[0] / 64.0f, -p->xy[1] / 64.0f, light, MODE_FLAT);
                SetVert(&v[1], p->xy[i * 2], p->xy[i * 2 + 1], floorz,
                        p->xy[i * 2] / 64.0f, -p->xy[i * 2 + 1] / 64.0f,
                        light, MODE_FLAT);
                SetVert(&v[2], p->xy[i * 2 + 2], p->xy[i * 2 + 3], floorz,
                        p->xy[i * 2 + 2] / 64.0f, -p->xy[i * 2 + 3] / 64.0f,
                        light, MODE_FLAT);
            }
        }
    }

    if (view_z < ceilz && !IsSky(sec->ceilingpic))
    {
        gltex_t *t = FlatTexture(flattranslation[sec->ceilingpic]);

        if (t != NULL)
        {
            glvert_t *v = AddVerts(t, (p->num - 2) * 3);

            for (i = 1; i < p->num - 1; ++i, v += 3)
            {
                SetVert(&v[0], p->xy[0], p->xy[1], ceilz,
                        p->xy[0] / 64.0f, -p->xy[1] / 64.0f, light, MODE_FLAT);
                SetVert(&v[1], p->xy[i * 2], p->xy[i * 2 + 1], ceilz,
                        p->xy[i * 2] / 64.0f, -p->xy[i * 2 + 1] / 64.0f,
                        light, MODE_FLAT);
                SetVert(&v[2], p->xy[i * 2 + 2], p->xy[i * 2 + 3], ceilz,
                        p->xy[i * 2 + 2] / 64.0f, -p->xy[i * 2 + 3] / 64.0f,
                        light, MODE_FLAT);
            }
        }
    }
}

static void AddThing(mobj_t *thing, const sector_t *sec)
{
    fixed_t ix, iy, iz;
    angle_t iangle;
    const spritedef_t *sprdef;
    const spriteframe_t *sprframe;
    int lump;
    boolean flip;
    float fx, fy, depth, left, right, top, bottom, floorz;
    float rx, ry, light, mode;
    gltex_t *t;
    glvert_t *v;
    glvert_t quad[6];

    if (crispy->uncapped && thing->interp == true && leveltime > oldleveltime)
    {
        ix = LerpFixed(thing->oldx, thing->x);
        iy = LerpFixed(thing->oldy, thing->y);
        iz = LerpFixed(thing->oldz, thing->z);
        iangle = LerpAngle(thing->oldangle, thing->angle);
    }
    else
    {
        ix = thing->x;
        iy = thing->y;
        iz = thing->z;
        iangle = thing->angle;
    }

    fx = ix / 65536.0f;
    fy = iy / 65536.0f;
    depth = (fx - view_x) * view_cos + (fy - view_y) * view_sin;
    if (depth < 4.0f)
    {
        return;
    }

    if ((unsigned) thing->sprite >= (unsigned) numsprites)
    {
        return;
    }
    sprdef = &sprites[thing->sprite];
    if (!sprdef->numframes)
    {
        return;
    }
    if ((thing->frame & FF_FRAMEMASK) < sprdef->numframes)
    {
        sprframe = &sprdef->spriteframes[thing->frame & FF_FRAMEMASK];
    }
    else if (gamebeta)
    {
        sprframe = &sprdef->spriteframes[0];
    }
    else
    {
        return;
    }

    if (sprframe->rotate)
    {
        const angle_t ang = R_PointToAngle(ix, iy);
        unsigned rot;

        if (sprframe->rotate == -1)
        {
            return;
        }
        if (sprframe->rotate == 2)
        {
            const unsigned rot2 = (ang - iangle + (unsigned) (ANG45 / 4) * 17);

            rot = (rot2 >> 29) + ((rot2 >> 25) & 8);
        }
        else
        {
            rot = (ang - iangle + (unsigned) (ANG45 / 2) * 9) >> 29;
        }
        lump = sprframe->lump[rot];
        flip = (boolean) sprframe->flip[rot];
    }
    else
    {
        lump = sprframe->lump[0];
        flip = (boolean) sprframe->flip[0];
    }

    if (crispy->flipcorpses && (thing->flags & MF_FLIPPABLE)
     && !(thing->flags & MF_SHOOTABLE) && (thing->health & 1))
    {
        flip = !flip;
    }

    t = SpriteTexture(lump);
    if (t == NULL)
    {
        return;
    }

    // Along the view plane, like the software renderer's sprites.
    left = -(flip ? spritewidth[lump] - spriteoffset[lump]
                  : spriteoffset[lump]) / 65536.0f;
    right = left + spritewidth[lump] / 65536.0f;
    top = (iz + spritetopoffset[lump]) / 65536.0f;
    bottom = top - t->h;

    // The software renderer does not clip sprites to the floor; lift
    // ones that would sink into it (corpses, some items) so the floor
    // does not hide their feet.
    floorz = sec->interpfloorheight / 65536.0f;
    if (bottom < floorz && top > floorz && !(thing->flags & MF_MISSILE))
    {
        top += floorz - bottom;
        bottom = floorz;
    }

    rx = view_sin;
    ry = -view_cos;

    if (fixedcolormap == NULL && (thing->frame & FF_FULLBRIGHT))
    {
        mode = MODE_FULL;
        light = 0;
    }
    else
    {
        mode = MODE_SCALE;
        light = (float) StartMap(SectorLight(sec));
    }

    {
        const float u0 = flip ? 1.0f : 0.0f, u1 = flip ? 0.0f : 1.0f;
        const float lx = fx + rx * left, ly = fy + ry * left;
        const float hx = fx + rx * right, hy = fy + ry * right;

        SetVert(&quad[0], lx, ly, top, u0, 0, light, mode);
        SetVert(&quad[1], lx, ly, bottom, u0, 1, light, mode);
        SetVert(&quad[2], hx, hy, bottom, u1, 1, light, mode);
        quad[3] = quad[0];
        quad[4] = quad[2];
        SetVert(&quad[5], hx, hy, top, u1, 0, light, mode);
    }

    if ((thing->flags & MF_SHADOW)
     || (crispy->translucency && (thing->flags & MF_TRANSLUCENT)))
    {
        transsprite_t *ts;

        if (num_trans == max_trans)
        {
            max_trans = max_trans ? max_trans * 2 : 64;
            trans = realloc(trans, max_trans * sizeof(*trans));
        }
        ts = &trans[num_trans++];
        ts->t = t;
        memcpy(ts->v, quad, sizeof(quad));
        ts->depth = depth;
        ts->shadow = (thing->flags & MF_SHADOW) != 0;
        return;
    }

    v = AddVerts(t, 6);
    memcpy(v, quad, sizeof(quad));
}

// ---------------------------------------------------------------------
// Drawing

static void SetCommonUniforms(const uniforms_t *u, const int *vp)
{
    // [Daniel DOOM] field of view: 1 / tan(fov / 2)
    const float fovk = 1.0f / tanf(R_FieldOfView() * 3.14159265f / 360.0f);
    const float f_x = fovk * scaledviewwidth_nonwide / scaledviewwidth;
    const float f_y = fovk * scaledviewwidth_nonwide / viewheight;
    const float shear = 0.0f;
    const float pitch = (float) r_gl_pitch;

    qglUniform2f(u->viewpos, view_x, view_y);
    qglUniform1f(u->viewz, view_z);
    qglUniform2f(u->fwd, view_cos, view_sin);
    qglUniform2f(u->right, view_sin, -view_cos);
    qglUniform3f(u->proj, f_x, f_y, shear);
    qglUniform2f(u->pitch, cosf(pitch), sinf(pitch));
    qglUniform2f(u->zparams, (FAR_Z + NEAR_Z) / (FAR_Z - NEAR_Z),
                 -2.0f * FAR_Z * NEAR_Z / (FAR_Z - NEAR_Z));
    qglUniform1i(u->tex, 0);
    qglUniform1i(u->colormap, 1);
    qglUniform1i(u->palette, 2);
    qglUniform1i(u->full, 0);
    if (u->viewport >= 0)
    {
        qglUniform4f(u->viewport, (float) vp[0], (float) vp[1],
                     (float) vp[2], (float) vp[3]);
    }
}

static void Upload_Verts(const glvert_t *verts, int num)
{
    const size_t size = num * sizeof(glvert_t);

    qglBindBuffer(GL_ARRAY_BUFFER, vbo);
    if (size > vbo_size)
    {
        vbo_size = size * 2;
        qglBufferData(GL_ARRAY_BUFFER, vbo_size, NULL, GL_STREAM_DRAW);
    }
    else
    {
        // Orphan the old storage so the driver need not wait for it.
        qglBufferData(GL_ARRAY_BUFFER, vbo_size, NULL, GL_STREAM_DRAW);
    }
    qglBufferSubData(GL_ARRAY_BUFFER, 0, size, verts);
}

static int CompareTrans(const void *a, const void *b)
{
    const float da = ((const transsprite_t *) a)->depth;
    const float db = ((const transsprite_t *) b)->depth;

    return da < db ? 1 : da > db ? -1 : 0;
}

static glvert_t *frame_verts;
static int frame_max;

void R_GL_RenderView(player_t *player)
{
    int vp[4];
    int i, total, first, fixedrow;
    sector_t *sec;

    (void) player;

    if (!InitGL())
    {
        return;
    }
    if (!level_ready || num_sspolys != numsubsectors)
    {
        R_GL_LevelLoaded();
    }

    ++frame_count;
    num_used = 0;
    num_trans = 0;

    view_x = viewx / 65536.0f;
    view_y = viewy / 65536.0f;
    view_z = viewz / 65536.0f;
    view_cos = (float) cos(viewangle * (2.0 * M_PI / 4294967296.0));
    view_sin = (float) sin(viewangle * (2.0 * M_PI / 4294967296.0));

    for (i = 0; i < numsectors; ++i)
    {
        R_MaybeInterpolateSector(&sectors[i]);
    }
    R_InterpolateTextureOffsets();

    // Geometry
    for (i = 0; i < numsegs; ++i)
    {
        AddSeg(&segs[i]);
    }
    for (i = 0; i < numsubsectors && i < num_sspolys; ++i)
    {
        AddFlats(i);
    }
    for (i = 0, sec = sectors; i < numsectors; ++i, ++sec)
    {
        mobj_t *thing;

        for (thing = sec->thinglist; thing != NULL; thing = thing->snext)
        {
            AddThing(thing, sec);
        }
    }

    // One vertex buffer for the frame: opaque batches, then the sky
    // steps, then translucent sprites.
    total = sky_batch.frame == frame_count ? sky_batch.num : 0;
    for (i = 0; i < num_used; ++i)
    {
        if (used[i] != &sky_batch)
        {
            total += used[i]->num;
        }
    }
    total += num_trans * 6;
    if (total > frame_max)
    {
        frame_max = total * 2;
        frame_verts = realloc(frame_verts, frame_max * sizeof(*frame_verts));
    }
    first = 0;
    for (i = 0; i < num_used; ++i)
    {
        if (used[i] != &sky_batch)
        {
            memcpy(frame_verts + first, used[i]->verts,
                   used[i]->num * sizeof(glvert_t));
            first += used[i]->num;
        }
    }
    if (sky_batch.frame == frame_count)
    {
        memcpy(frame_verts + first, sky_batch.verts,
               sky_batch.num * sizeof(glvert_t));
        first += sky_batch.num;
    }
    if (num_trans > 0)
    {
        qsort(trans, num_trans, sizeof(*trans), CompareTrans);
        for (i = 0; i < num_trans; ++i)
        {
            memcpy(frame_verts + first + i * 6, trans[i].v,
                   sizeof(trans[i].v));
        }
    }

    qglBindVertexArray(vao);
    Upload_Verts(frame_verts, total);

    // Viewport: the view window of the 2D buffer, in window pixels.
    I_GL_BufferRectToWindow(viewwindowx, viewwindowy, scaledviewwidth,
                            viewheight, vp);
    qglViewport(vp[0], vp[1], vp[2], vp[3]);
    qglScissor(vp[0], vp[1], vp[2], vp[3]);
    qglEnable(GL_SCISSOR_TEST);
    qglDepthMask(GL_TRUE);
    qglClear(GL_DEPTH_BUFFER_BIT);
    qglDisable(GL_BLEND);

    qglActiveTexture(GL_TEXTURE1);
    qglBindTexture(GL_TEXTURE_2D, colormap_tex);
    qglActiveTexture(GL_TEXTURE2);
    qglBindTexture(GL_TEXTURE_2D, I_GL_PaletteTexture());
    qglActiveTexture(GL_TEXTURE0);

    fixedrow = fixedcolormap != NULL
             ? (int) ((fixedcolormap - colormaps) / 256) : -1;

    // Sky behind everything, then the sky "steps" that hide what is
    // behind them, as the software renderer's sky hack does.
    {
        gltex_t *sky = WallTexture(texturetranslation[skytexture]);

        if (sky != NULL)
        {
            const float f_y = (float) scaledviewwidth_nonwide / viewheight;
            float mid = skytexturemid / 65536.0f;
            float iscale = 320.0f / scaledviewwidth_nonwide;

            if (crispy->stretchsky && sky->h < 200)
            {
                iscale = iscale * sky->h / SKYSTRETCH_HEIGHT;
                mid = mid * sky->h / SKYSTRETCH_HEIGHT;
            }
            (void) f_y;

            qglUseProgram(sky_prog);
            SetCommonUniforms(&su, vp);
            qglUniform4f(su.sky,
                         (float) (viewangle / 4294967296.0),
                         mid, iscale * viewheight / 2.0f, 0.0f);
            qglBindTexture(GL_TEXTURE_2D, sky->tex);

            qglDisable(GL_DEPTH_TEST);
            qglDepthMask(GL_FALSE);
            qglUniform1i(su.full, 1);
            qglDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            qglUniform1i(su.full, 0);

            qglEnable(GL_DEPTH_TEST);
            qglDepthFunc(GL_LEQUAL);
            qglDepthMask(GL_TRUE);
            if (sky_batch.frame == frame_count && sky_batch.num > 0)
            {
                qglDrawArrays(GL_TRIANGLES, total - num_trans * 6
                              - sky_batch.num, sky_batch.num);
            }
        }
    }

    qglEnable(GL_DEPTH_TEST);
    qglDepthFunc(GL_LEQUAL);
    qglDepthMask(GL_TRUE);
    qglUseProgram(world_prog);
    SetCommonUniforms(&wu, vp);
    qglUniform1i(wu.fixedrow, fixedrow);
    qglUniform4f(wu.lightparams, (float) LIGHTSCALESHIFT,
                 (float) MAXLIGHTSCALE, (float) LIGHTZSHIFT,
                 (float) MAXLIGHTZ);
    qglUniform1f(wu.alpha, 1.0f);
    qglUniform1i(wu.shadow, 0);

    first = 0;
    for (i = 0; i < num_used; ++i)
    {
        if (used[i] == &sky_batch)
        {
            continue;
        }
        qglBindTexture(GL_TEXTURE_2D, used[i]->tex);
        qglDrawArrays(GL_TRIANGLES, first, used[i]->num);
        first += used[i]->num;
    }

    if (num_trans > 0)
    {
        first = total - num_trans * 6;
        qglEnable(GL_BLEND);
        qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        qglDepthMask(GL_FALSE);
        for (i = 0; i < num_trans; ++i)
        {
            qglUniform1i(wu.shadow, trans[i].shadow);
            qglUniform1f(wu.alpha, trans[i].shadow ? 0.45f : 0.66f);
            qglBindTexture(GL_TEXTURE_2D, trans[i].t->tex);
            qglDrawArrays(GL_TRIANGLES, first + i * 6, 6);
        }
        qglDepthMask(GL_TRUE);
        qglDisable(GL_BLEND);
    }

    qglDisable(GL_SCISSOR_TEST);
    qglDisable(GL_DEPTH_TEST);
    qglUseProgram(0);
}
