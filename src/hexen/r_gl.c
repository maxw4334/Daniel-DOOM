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

#include "i_system.h"
#include "i_glvideo.h"
#include "i_video.h"
#include "i_swap.h"
#include "h2def.h"
#include "p_local.h"
#include "r_local.h"
#include "r_gl.h"

// [Daniel DOOM] Heretic: Doom's hardware renderer without its PlayStation
// Doom and press release beta modes.
#define psxmode 0
#define psxcolored 0
#define psxworld 0
#define gamebeta 0
#define worldfrac fractionaltic
#define ML_PSXTRANSLUCENT 0
#define MF_FLIPPABLE 0
#define PSX_CMAPSIZE (256 * 34)
#define PSX_OVERROWS 0
#define PSX_LightRow(level, x) 0
#define SKYSTRETCH_HEIGHT 228
static const byte psxlights[256][3];
#define PSX_BlendMode(thing) (-1)
#define R_MaybeInterpolateSector R_CheckInterpolateSector
void R_CheckInterpolateSector(sector_t *sector);
extern int scaledviewwidth_nonwide;
static int R_FieldOfView(void) { return 90; }   // Hexen's fixed view

static angle_t LerpAngleF(angle_t oangle, angle_t nangle, fixed_t frac)
{
    if (nangle == oangle)
        return nangle;
    else if (nangle > oangle)
    {
        if (nangle - oangle < ANG270)
            return oangle + (angle_t)((nangle - oangle) * FIXED2DOUBLE(frac));
        else // Wrapped around
            return oangle - (angle_t)((oangle - nangle) * FIXED2DOUBLE(frac));
    }
    else // nangle < oangle
    {
        if (oangle - nangle < ANG270)
            return oangle - (angle_t)((oangle - nangle) * FIXED2DOUBLE(frac));
        else // Wrapped around
            return oangle + (angle_t)((nangle - oangle) * FIXED2DOUBLE(frac));
    }
}
extern int skytexturemid;
// Hexen's skies: two layers on some maps (sky 1 in front, with holes),
// each scrolling by its own column offset.
extern int Sky1Texture, Sky2Texture;
extern fixed_t Sky1ColumnOffset, Sky2ColumnOffset;
extern boolean DoubleSky;
#define skytexture (DoubleSky ? Sky2Texture : Sky1Texture)
// the view angle the back layer is drawn from (its scroll added)
#define SKY_ANGLE(layer1) ((angle_t) (viewangle \
        + (((layer1) || !DoubleSky ? Sky1ColumnOffset : Sky2ColumnOffset) << 6)))
#include "w_wad.h"
#include "z_zone.h"
#include "p_mapformat.h"
#include "d_loop.h"
#include "m_bbox.h"
#include "m_argv.h"
#include "i_timer.h"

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
    float top[3], bottom[3];    // average colour of the first and last row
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
    float alpha;        // [Daniel DOOM] how opaque a translucent sprite is
    int psxblend;       // PlayStation blend mode 0-3, or -1
} transsprite_t;

static float view_x, view_y, view_z, view_cos, view_sin;
static float view_pcos = 1.0f, view_psin = 0.0f;

static transsprite_t *trans;
static int num_trans, max_trans;

static transsprite_t *NewTrans(void)
{
    if (num_trans == max_trans)
    {
        max_trans = max_trans ? max_trans * 2 : 64;
        trans = realloc(trans, max_trans * sizeof(*trans));
    }
    return &trans[num_trans++];
}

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

// Daniel DOOM: whole-sector floors and ceilings, filled from the
// sector's own outline (even-odd rule), so no part of a floor depends on
// how the node builder cut the map. Sectors whose outline does not close
// keep the per-subsector polygons above.

typedef struct
{
    float *xy;      // triangles: num * 2 floats
    int num;        // vertices (a multiple of 3); 0: use the subsectors
    int drawn;      // frame_count when last added
} secpoly_t;

static secpoly_t *secpolys;
static int num_secpolys;
static int no_sector_flats;     // -noglsectorflats: the old way, to compare

// ---------------------------------------------------------------------
// GL objects

static boolean gl_ready, gl_failed;
static GLuint world_prog, sky_prog, world_rgb_prog, sky_rgb_prog;
static GLuint gamma_tex, basepal_tex;
static GLuint psxlight_tex;     // [Daniel DOOM] PlayStation light colours
static byte base_rgb[768];         // PLAYPAL 0, before gamma
static int black_index, white_index;
static byte gamma_now[256];
static float max_aniso;
static GLuint vao, vbo;
static GLuint colormap_tex;
static size_t vbo_size;

typedef struct
{
    GLint viewpos, viewz, fwd, right, proj, pitch, zparams;
    GLint tex, colormap, palette, fixedrow, lightparams, alpha, shadow, psx;
    GLint psxlight;
    GLint full, viewport, sky;
    GLint gamma, tintmul, tintadd, banded, skytop, skybot, basepal, skydome, skymask, fog, fogk;
} uniforms_t;

static uniforms_t wu, su, wru, sru;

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
    "    gl_Position = vec4(u_proj.x * r, u_proj.y * vu + u_proj.z * vf,\n"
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
    // [Daniel DOOM] PlayStation light: x = LIGHTLEVELS, y = LIGHTBRIGHT\n"
    "uniform vec2 u_psx;\n"
    "uniform sampler2D u_psxlight;\n"
    "float PsxRow(float start, float depth, bool isflat) {\n"
    "    float lightnum = u_psx.x - u_psx.y - start * u_psx.x / 64.0;\n"
    "    float level = clamp((lightnum + 0.5) * 256.0 / u_psx.x, 0.0, 255.0);\n"
    "    float inten = isflat ? 160.0 - depth * 0.5 : 32768.0 / depth;\n"
    "    inten = clamp(inten, 64.0, 160.0);\n"
    "    return clamp(32.0 - inten * level * 256.0 / 163840.0, -19.0, 31.0);\n"
    "}\n"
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
    // PlayStation: the light colour's COLORMAP set, 4 across
    "    int set = 0;\n"
    "    if (u_psx.x > 0.0 && u_fixedrow < 0) {\n"
    "        float col = floor(light.x / 256.0 + 0.25);\n"
    "        float lx = light.x - col * 256.0;\n"
    "        set = int(col);\n"
    "        row = light.y > 1.5 ? int(lx + 0.5) - 19\n"
    "            : int(floor(PsxRow(lx, depth, light.y > 0.5)));\n"
    "    }\n"
    "    if (u_fixedrow >= 0) row = u_fixedrow;\n"
    "    if (u_psx.x > 0.0) row += 19;\n"
    "    int pal = int(texelFetch(u_colormap, ivec2(index + 256 * (set % 4),"
    " row + 53 * (set / 4)), 0).r"
    " * 255.0 + 0.5);\n"
    "    color = vec4(texelFetch(u_palette, ivec2(pal, 0), 0).rgb,"
    " u_alpha);\n"
    "}\n";

// Shared by the true-colour shaders and the sky: the palette flash
// (damage, pickups, radiation suit) as a per-channel tint, then gamma.
#define FINISH_GLSL \
    "uniform sampler2D u_gamma;\n" \
    "uniform vec3 u_tintmul;\n" \
    "uniform vec3 u_tintadd;\n" \
    "vec3 Finish(vec3 c) {\n" \
    "    c = clamp(c * u_tintmul + u_tintadd, 0.0, 1.0)" \
    " * (255.0 / 256.0) + 0.5 / 256.0;\n" \
    "    return vec3(texture(u_gamma, vec2(c.r, 0.5)).r,\n" \
    "                texture(u_gamma, vec2(c.g, 0.5)).r,\n" \
    "                texture(u_gamma, vec2(c.b, 0.5)).r);\n" \
    "}\n"

// The true-colour world: filtered (mipmapped) RGBA textures, light that
// fades smoothly with distance on the software renderer's curve.
static const char world_rgb_fs[] =
    "in vec2 v_uv;\n"
    "in vec2 v_light;\n"
    "in float v_depth;\n"
    "in vec3 v_world;\n"
    "out vec4 color;\n"
    "uniform sampler2D u_tex;\n"
    "uniform int u_fixedrow;\n"
    "uniform vec4 u_lightparams;\n"
    "uniform float u_alpha;\n"
    "uniform int u_shadow;\n"
    "uniform int u_banded;\n"
    "uniform vec4 u_fog;\n"
    "uniform float u_fogk[32];\n"
    "uniform vec2 u_viewpos;\n"
    "uniform float u_viewz;\n"
    // [Daniel DOOM] PlayStation light: x = LIGHTLEVELS, y = LIGHTBRIGHT\n"
    "uniform vec2 u_psx;\n"
    "uniform sampler2D u_psxlight;\n"
    "float PsxRow(float start, float depth, bool isflat) {\n"
    "    float lightnum = u_psx.x - u_psx.y - start * u_psx.x / 64.0;\n"
    "    float level = clamp((lightnum + 0.5) * 256.0 / u_psx.x, 0.0, 255.0);\n"
    "    float inten = isflat ? 160.0 - depth * 0.5 : 32768.0 / depth;\n"
    "    inten = clamp(inten, 64.0, 160.0);\n"
    "    return clamp(32.0 - inten * level * 256.0 / 163840.0, -19.0, 31.0);\n"
    "}\n"
    FINISH_GLSL
    "void main() {\n"
    "    vec2 uv = v_uv;\n"
    "    vec2 light = v_light;\n"
    "    float vdepth = v_depth;\n"
    "    if (v_light.y > 2.5) {\n"
    "        float k = (v_uv.x - u_viewz) / (v_world.z - u_viewz);\n"
    "        if (k <= 0.0) discard;\n"
    "        vec2 hit = u_viewpos + (v_world.xy - u_viewpos) * k;\n"
    "        uv = vec2(hit.x, -hit.y) / 64.0;\n"
    "        light = vec2(v_light.x, 1.0);\n"
    "        vdepth = v_depth * k;\n"
    "    }\n"
    "    vec4 t = texture(u_tex, uv);\n"
    "    if (t.a < 0.5) discard;\n"
    "    if (u_shadow != 0) { color = vec4(0.0, 0.0, 0.0, u_alpha);"
    " return; }\n"
    "    float depth = max(vdepth, 1.0);\n"
    "    float row;\n"
    "    if (u_fixedrow >= 0) {\n"
    "        row = float(u_fixedrow);\n"
    "    } else if (light.y > 1.5) {\n"
    "        row = 0.0;\n"
    "    } else if (light.y > 0.5) {\n"
    "        float j = min(depth * 65536.0 / exp2(u_lightparams.z),\n"
    "                      u_lightparams.w - 1.0);\n"
    "        float scale = 160.0 * 4294967296.0 /\n"
    "                      ((j + 1.0) * exp2(u_lightparams.z))\n"
    "                      / exp2(u_lightparams.x);\n"
    "        row = light.x - scale * 0.5;\n"
    "    } else {\n"
    "        float j = min(160.0 * 65536.0 / depth\n"
    "                      / exp2(u_lightparams.x),\n"
    "                      u_lightparams.y - 1.0);\n"
    "        row = light.x - j * 0.5;\n"
    "    }\n"
    "    if (u_banded != 0) row = floor(row);\n"
    "    row = clamp(row, 0.0, 31.0);\n"
    "    vec3 tint = vec3(1.0);\n"
    "    if (u_psx.x > 0.0 && u_fixedrow < 0) {\n"
    "        float col = floor(light.x / 256.0 + 0.25);\n"
    "        float lx = light.x - col * 256.0;\n"
    "        tint = texelFetch(u_psxlight, ivec2(int(col), 0), 0).rgb;\n"
    "        row = light.y > 1.5 ? floor(lx + 0.5) - 19.0\n"
    "            : PsxRow(lx, depth, light.y > 0.5);\n"
    "    }\n"
    "    vec3 c = t.rgb;\n"
    "    if (u_fixedrow == 32) {\n"
    "        c = vec3(1.0 - dot(c, vec3(0.299, 0.587, 0.114)));\n"
    "    } else {\n"
    "        if (u_fog.a > 0.0) {\n"
    "            int r0 = int(floor(row));\n"
    "            float k = mix(u_fogk[r0], u_fogk[min(r0 + 1, 31)], fract(row));\n"
    "            c = mix(c, u_fog.rgb, k);\n"
    "        }\n"
    "        else c *= (1.0 - row / 32.0) * (u_psx.x > 0.0 ? 1.25 : 1.0) * tint;\n"
    "    }\n"
    "    color = vec4(Finish(c), u_alpha);\n"
    "}\n";

// The sky, as a dome around the view: the column comes from the direction
// of the pixel's view ray, the row from its elevation (matching the
// software renderer near the horizon).  Above the texture's top and below
// its bottom it fades into the average colour of that edge, as hardware
// Doom ports draw it, so looking straight up shows no seams or repeats.
#define SKY_RAY_GLSL \
    "in vec2 v_uv;\n" \
    "in vec2 v_light;\n" \
    "in float v_depth;\n" \
    "out vec4 color;\n" \
    "uniform sampler2D u_tex;\n" \
    "uniform vec4 u_viewport;\n" \
    "uniform vec3 u_proj;\n" \
    "uniform vec2 u_pitch;\n" \
    "uniform vec4 u_sky;\n" \
    "uniform vec3 u_skytop;\n" \
    "uniform vec3 u_skybot;\n" \
    "uniform int u_fixedrow;\n" \
    "uniform int u_skydome;\n" \
    "uniform int u_skymask;\n" \
    FINISH_GLSL \
    "void SkyRay(out float a, out float v, out float h, out float mid) {\n" \
    "    vec2 ndc = (gl_FragCoord.xy - u_viewport.xy) / u_viewport.zw" \
    " * 2.0 - 1.0;\n" \
    "    float vu = (ndc.y - u_proj.z) / u_proj.y;\n" \
    "    float side = ndc.x / u_proj.x;\n" \
    "    float f = u_pitch.x - vu * u_pitch.y;\n" \
    "    float up = u_pitch.y + vu * u_pitch.x;\n" \
    "    a = u_sky.x - atan(side, f) / 6.28318530718;\n" \
    "    float el = atan(up, length(vec2(f, side)));\n" \
    "    h = float(textureSize(u_tex, 0).y);\n" \
    /* in (0, h]: Heretic puts the sky's bottom row (200 of 200) on \
       the horizon, which a plain mod would move to the top */ \
    "    mid = u_sky.y - h * floor((u_sky.y - 0.001) / h);\n" \
    /* u_sky.w: keep the software renderer's scale (Heretic's tall \
       skies), fading into the cap above the top row */ \
    "    float k = (u_skydome != 0 && u_sky.w == 0.0)" \
    " ? max(u_proj.y * u_sky.z, mid / 1.13) : u_proj.y * u_sky.z;\n" \
    "    v = mid - k * el;\n" \
    "}\n" \
    /* the top rows blend into a cap of the top row's average colour, the \
       bottom rows into the bottom row's: no row is ever smeared */ \
    "vec3 Edges(vec3 c, float v, float h, float mid) {\n" \
    "    if (u_skydome == 0) {\n" \
    "        if (u_fixedrow == 32) c = vec3(1.0 - dot(c," \
    " vec3(0.299, 0.587, 0.114)));\n" \
    "        return c;\n" \
    "    }\n" \
    "    c = mix(u_skytop, c, smoothstep(0.0, max(mid * 0.4, 1.0), v));\n" \
    "    c = mix(u_skybot, c, smoothstep(0.0, max((h - mid) * 0.6, 1.0)," \
    " h - v));\n" \
    "    if (u_fixedrow == 32) {\n" \
    "        c = vec3(1.0 - dot(c, vec3(0.299, 0.587, 0.114)));\n" \
    "    }\n" \
    "    return c;\n" \
    "}\n"

// Classic: the palette and COLORMAP, unfiltered.
static const char sky_fs[] =
    SKY_RAY_GLSL
    "uniform sampler2D u_colormap;\n"
    "uniform sampler2D u_palette;\n"
    "uniform sampler2D u_basepal;\n"
    "void main() {\n"
    "    float a, v, h, mid;\n"
    "    SkyRay(a, v, h, mid);\n"
    "    if (u_skydome == 0) v = mod(v, h);\n"
    "    ivec2 size = textureSize(u_tex, 0);\n"
    "    int col = int(floor(fract(a) * 1024.0)) % size.x;\n"
    "    vec2 tx = texelFetch(u_tex, ivec2(col, int(clamp(floor(v),"
    " 0.0, h - 1.0))), 0).rg;\n"
    "    if (u_skymask != 0 && tx.g < 0.5) discard;\n"
    "    int index = int(tx.r * 255.0 + 0.5);\n"
    "    int row = u_fixedrow >= 0 ? u_fixedrow : 0;\n"
    "    int pal = int(texelFetch(u_colormap, ivec2(index, row), 0).r"
    " * 255.0 + 0.5);\n"
    "    vec3 c = texelFetch(u_palette, ivec2(pal, 0), 0).rgb;\n"
    "    float top = smoothstep(0.0, max(mid * 0.4, 1.0), v);\n"
    "    float bot = smoothstep(0.0, max((h - mid) * 0.6, 1.0), h - v);\n"
    "    if (u_skydome != 0 && (top < 1.0 || bot < 1.0)) {\n"
    "        c = mix(Finish(Edges(vec3(0.0), -1.0, h, mid)), c, top);\n"
    "        c = mix(Finish(Edges(vec3(0.0), h + 1.0, h, mid)), c, bot);\n"
    "    }\n"
    "    color = vec4(c, 1.0);\n"
    "}\n";

// True colour: the texture filtered and mipmapped, so the rows that
// crowd together near the zenith blend instead of shimmering.
static const char sky_rgb_fs[] =
    SKY_RAY_GLSL
    "void main() {\n"
    "    float a, v, h, mid;\n"
    "    SkyRay(a, v, h, mid);\n"
    "    float w = float(textureSize(u_tex, 0).x);\n"
    "    float vw = u_skydome != 0 ? clamp(v, 0.5, h - 0.5) : mod(v, h);\n"
    "    vec2 uv = vec2(a * 1024.0 / w, vw / h);\n"
    // derivatives that ignore the wrap of the angle behind the view
    "    float dax = dFdx(a), day = dFdy(a);\n"
    "    dax -= floor(dax + 0.5);\n"
    "    day -= floor(day + 0.5);\n"
    "    vec2 gx = vec2(dax * 1024.0 / w, dFdx(v) / h);\n"
    "    vec2 gy = vec2(day * 1024.0 / w, dFdy(v) / h);\n"
    "    vec4 tc = textureGrad(u_tex, uv, gx, gy);\n"
    "    if (u_skymask != 0 && tc.a < 0.5) discard;\n"
    "    vec3 c = tc.rgb;\n"
    "    color = vec4(Finish(Edges(c, v, h, mid)), 1.0);\n"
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
    u->psx = qglGetUniformLocation(prog, "u_psx");
    u->psxlight = qglGetUniformLocation(prog, "u_psxlight");
    u->alpha = qglGetUniformLocation(prog, "u_alpha");
    u->shadow = qglGetUniformLocation(prog, "u_shadow");
    u->full = qglGetUniformLocation(prog, "u_full");
    u->viewport = qglGetUniformLocation(prog, "u_viewport");
    u->sky = qglGetUniformLocation(prog, "u_sky");
    u->gamma = qglGetUniformLocation(prog, "u_gamma");
    u->tintmul = qglGetUniformLocation(prog, "u_tintmul");
    u->tintadd = qglGetUniformLocation(prog, "u_tintadd");
    u->banded = qglGetUniformLocation(prog, "u_banded");
    u->skytop = qglGetUniformLocation(prog, "u_skytop");
    u->skybot = qglGetUniformLocation(prog, "u_skybot");
    u->basepal = qglGetUniformLocation(prog, "u_basepal");
    u->skydome = qglGetUniformLocation(prog, "u_skydome");
    u->skymask = qglGetUniformLocation(prog, "u_skymask");
    u->fog = qglGetUniformLocation(prog, "u_fog");
    u->fogk = qglGetUniformLocation(prog, "u_fogk");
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
    world_rgb_prog = I_GL_Program(world_vs, world_rgb_fs, attribs, 3);
    sky_rgb_prog = I_GL_Program(world_vs, sky_rgb_fs, attribs, 3);
    if (world_prog == 0 || sky_prog == 0 || world_rgb_prog == 0
     || sky_rgb_prog == 0)
    {
        printf("R_GL: shaders failed; using the software renderer\n");
        gl_failed = true;
        I_SetRendererLabel("Software (hardware failed: the 3D shaders did "
                           "not compile; see daniel-doom.log)");
        return false;
    }
    GetUniforms(world_prog, &wu);
    GetUniforms(sky_prog, &su);
    GetUniforms(world_rgb_prog, &wru);
    GetUniforms(sky_rgb_prog, &sru);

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
    // Hexen's fog maps fade to grey (FOGMAP) instead of black
    colormap = W_CacheLumpName(LevelUseFullBright ? "COLORMAP" : "FOGMAP",
                               PU_STATIC);
    qglGenTextures(1, &colormap_tex);
    qglBindTexture(GL_TEXTURE_2D, colormap_tex);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // [Daniel DOOM] PSX: overbright rows come first (see psx_conv.c), and
    // with coloured light the 256 sets lie 4 across, 64 down.
    if (psxcolored)
    {
        const byte *sets = W_CacheLumpName("PSXCMAPS", PU_STATIC);
        byte *grid = calloc(1024 * 64 * 53, 1);
        int s, r;

        for (s = 0; s < 256; s++)
        {
            for (r = 0; r < 53; r++)
            {
                memcpy(grid + ((s / 4) * 53 + r) * 1024 + (s % 4) * 256,
                       sets + s * PSX_CMAPSIZE + r * 256, 256);
            }
        }
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 1024, 64 * 53, 0, GL_RED,
                      GL_UNSIGNED_BYTE, grid);
        free(grid);
    }
    else
    {
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256,
                      W_LumpLength(W_GetNumForName(LevelUseFullBright ? "COLORMAP"
                                                   : "FOGMAP")) / 256, 0,
                      GL_RED, GL_UNSIGNED_BYTE, colormap);
    }
    // the light colours themselves, for the true-colour shader
    {
        byte rgba[256 * 4];
        int k;

        for (k = 0; k < 256; k++)
        {
            const boolean white = k == 0 || !psxmode;

            rgba[k * 4] = white ? 255 : psxlights[k][0];
            rgba[k * 4 + 1] = white ? 255 : psxlights[k][1];
            rgba[k * 4 + 2] = white ? 255 : psxlights[k][2];
            rgba[k * 4 + 3] = 255;
        }
        qglGenTextures(1, &psxlight_tex);
        qglBindTexture(GL_TEXTURE_2D, psxlight_tex);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, rgba);
    }

    // The base palette, before gamma: true-colour textures are made from
    // it, and its darkest and brightest entries measure the flash tint.
    {
        const byte *pal = W_CacheLumpName("PLAYPAL", PU_STATIC);
        int lo = 1000, hi = -1;
        byte rgba[256 * 4];

        memcpy(base_rgb, pal, sizeof(base_rgb));
        for (i = 0; i < 256; ++i)
        {
            const int sum = base_rgb[i * 3] + base_rgb[i * 3 + 1]
                          + base_rgb[i * 3 + 2];

            if (sum < lo)
            {
                lo = sum;
                black_index = i;
            }
            if (sum > hi)
            {
                hi = sum;
                white_index = i;
            }
            rgba[i * 4] = base_rgb[i * 3];
            rgba[i * 4 + 1] = base_rgb[i * 3 + 1];
            rgba[i * 4 + 2] = base_rgb[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }
        qglGenTextures(1, &basepal_tex);
        qglBindTexture(GL_TEXTURE_2D, basepal_tex);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, rgba);
    }

    qglGenTextures(1, &gamma_tex);
    qglBindTexture(GL_TEXTURE_2D, gamma_tex);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    memcpy(gamma_now, I_GammaTable(), 256);
    qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256, 1, 0, GL_RED,
                  GL_UNSIGNED_BYTE, gamma_now);

    max_aniso = 0.0f;
    while (qglGetError() != 0)
    {
    }
    qglGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &max_aniso);
    if (qglGetError() != 0)
    {
        max_aniso = 0.0f;
    }
    printf("R_GL: anisotropic filtering up to %gx\n", max_aniso);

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

// How the textures in the cache were made; when the settings change they
// are made again.
static int tex_mode = -1;

static boolean TrueColor(void)
{
    return gl_true_color != 0;
}

static int TexMode(void)
{
    return TrueColor() ? 1 + gl_texture_filter * 32 + MIN(gl_anisotropy, 16)
                       : 0;
}

static void ResetTextureSet(gltex_t *set, int num)
{
    int i;

    for (i = 0; i < num; ++i)
    {
        if (set[i].tex != 0)
        {
            qglDeleteTextures(1, &set[i].tex);
            set[i].tex = 0;
        }
    }
}

static void CheckTextureMode(void)
{
    const int mode = TexMode();

    if (mode != tex_mode)
    {
        if (tex_mode >= 0)
        {
            ResetTextureSet(walltex, num_walltex);
            ResetTextureSet(flattex, num_flattex);
            ResetTextureSet(spritetex, num_spritetex);
        }
        tex_mode = mode;
    }
}

// Transparent texels take the colour of their opaque neighbours, so
// filtering does not draw dark fringes around sprites and masked walls.
static void BleedEdges(byte *rgba, int w, int h)
{
    byte *done = malloc((size_t) w * h);
    int pass, i, x, y, left;

    for (i = 0; i < w * h; ++i)
    {
        done[i] = rgba[i * 4 + 3] != 0;
    }
    for (pass = 0; pass < 8; ++pass)
    {
        left = 0;
        for (y = 0; y < h; ++y)
        {
            for (x = 0; x < w; ++x)
            {
                int sum[3] = { 0, 0, 0 }, n = 0, dx, dy;
                byte *p = &rgba[(y * w + x) * 4];

                if (done[y * w + x])
                {
                    continue;
                }
                for (dy = -1; dy <= 1; ++dy)
                {
                    for (dx = -1; dx <= 1; ++dx)
                    {
                        const int nx = x + dx, ny = y + dy;

                        if (nx >= 0 && nx < w && ny >= 0 && ny < h
                         && done[ny * w + nx] == 1)
                        {
                            const byte *q = &rgba[(ny * w + nx) * 4];

                            sum[0] += q[0];
                            sum[1] += q[1];
                            sum[2] += q[2];
                            ++n;
                        }
                    }
                }
                if (n > 0)
                {
                    p[0] = sum[0] / n;
                    p[1] = sum[1] / n;
                    p[2] = sum[2] / n;
                    done[y * w + x] = 2;
                }
                else
                {
                    ++left;
                }
            }
        }
        for (i = 0; i < w * h; ++i)
        {
            if (done[i] == 2)
            {
                done[i] = 1;
            }
        }
        if (left == 0)
        {
            break;
        }
    }
    free(done);
}

static void RowAverage(const byte *texels, int w, int row, float *out)
{
    float sum[3] = { 0, 0, 0 };
    int x, n = 0;

    for (x = 0; x < w; ++x)
    {
        const byte *p = &texels[(row * w + x) * 2];

        if (p[1])
        {
            sum[0] += base_rgb[p[0] * 3];
            sum[1] += base_rgb[p[0] * 3 + 1];
            sum[2] += base_rgb[p[0] * 3 + 2];
            ++n;
        }
    }
    n = MAX(n, 1);
    out[0] = sum[0] / n / 255.0f;
    out[1] = sum[1] / n / 255.0f;
    out[2] = sum[2] / n / 255.0f;
}

static void Upload(gltex_t *t, const byte *texels, int w, int h,
                   boolean repeat)
{
    qglGenTextures(1, &t->tex);
    qglBindTexture(GL_TEXTURE_2D, t->tex);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,
                     repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,
                     repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    t->w = w;
    t->h = h;
    RowAverage(texels, w, 0, t->top);
    RowAverage(texels, w, h - 1, t->bottom);

    if (!TrueColor())
    {
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, w, h, 0, GL_RG,
                      GL_UNSIGNED_BYTE, texels);
        return;
    }

    {
        static const GLint minf[4] = { GL_NEAREST, GL_NEAREST_MIPMAP_LINEAR,
                                       GL_LINEAR_MIPMAP_NEAREST,
                                       GL_LINEAR_MIPMAP_LINEAR };
        const int filter = BETWEEN(0, 3, gl_texture_filter);
        byte *rgba = malloc((size_t) w * h * 4);
        int i;

        for (i = 0; i < w * h; ++i)
        {
            const int index = texels[i * 2];

            rgba[i * 4] = base_rgb[index * 3];
            rgba[i * 4 + 1] = base_rgb[index * 3 + 1];
            rgba[i * 4 + 2] = base_rgb[index * 3 + 2];
            rgba[i * 4 + 3] = texels[i * 2 + 1] ? 255 : 0;
        }
        BleedEdges(rgba, w, h);
        qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, rgba);
        free(rgba);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                         filter >= 2 ? GL_LINEAR : GL_NEAREST);
        qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minf[filter]);
        if (filter > 0)
        {
            qglGenerateMipmap(GL_TEXTURE_2D);
            if (max_aniso > 1.0f && gl_anisotropy > 1)
            {
                qglTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY,
                                 MIN((float) gl_anisotropy, max_aniso));
            }
        }
    }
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
        // the sky in full, however tall its picture is
        const int h = texnum == Sky1Texture || texnum == Sky2Texture
                    ? R_GL_TextureFullHeight(texnum)
                    : textureheight[texnum] >> FRACBITS;
        byte *texels = malloc((size_t) w * h * 2);

        R_GL_CompositeTextureRows(texnum, texels, h);
        // the front sky of a double sky: colour 0 is a hole
        if (DoubleSky && texnum == texturetranslation[Sky1Texture])
        {
            int k;

            for (k = 0; k < w * h; k++)
            {
                if (texels[k * 2] == 0)
                {
                    texels[k * 2 + 1] = 0;
                }
            }
        }
        Upload(t, texels, w, h, true);
        free(texels);
    }
    return t;
}

// [Daniel DOOM] Replaces a wall texture's pixels (palette indices, row
// by row), for textures the game animates (the PlayStation fire sky).
void R_GL_UpdateTexture(int texnum, const byte *pixels)
{
    gltex_t *t;
    byte *texels;
    int i, w, h;

    if (!R_GL_Active() || texnum <= 0 || texnum >= num_walltex)
    {
        return;
    }
    t = &walltex[texnum];
    w = texturewidth[texnum];
    h = textureheight[texnum] >> FRACBITS;
    if (t->tex != 0)
    {
        qglDeleteTextures(1, &t->tex);
        t->tex = 0;
    }
    texels = malloc((size_t) w * h * 2);
    for (i = 0; i < w * h; ++i)
    {
        texels[i * 2] = pixels[i];
        texels[i * 2 + 1] = 255;
    }
    Upload(t, texels, w, h, true);
    free(texels);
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
static void WallQuadVerts(glvert_t *v, const gltex_t *t, float x1,
                          float y1, float x2, float y2, float zbot,
                          float ztop, float u1, float u2, float vtop,
                          float light)
{
    const float iw = 1.0f / t->w, ih = 1.0f / t->h;
    const float vt = (vtop - ztop) * ih, vb = (vtop - zbot) * ih;

    SetVert(&v[0], x1, y1, ztop, u1 * iw, vt, light, MODE_SCALE);
    SetVert(&v[1], x1, y1, zbot, u1 * iw, vb, light, MODE_SCALE);
    SetVert(&v[2], x2, y2, zbot, u2 * iw, vb, light, MODE_SCALE);
    v[3] = v[0];
    v[4] = v[2];
    SetVert(&v[5], x2, y2, ztop, u2 * iw, vt, light, MODE_SCALE);
}

static void AddWallQuad(gltex_t *t, float x1, float y1, float x2, float y2,
                        float zbot, float ztop, float u1, float u2,
                        float vtop, float light)
{
    if (ztop > zbot)
    {
        WallQuadVerts(AddVerts(t, 6), t, x1, y1, x2, y2, zbot, ztop, u1, u2,
                      vtop, light);
    }
}

// [Daniel DOOM] A PlayStation see-through middle texture: sorted and
// drawn with the translucent sprites, at 50%.
static void AddTransWallQuad(gltex_t *t, float x1, float y1, float x2,
                             float y2, float zbot, float ztop, float u1,
                             float u2, float vtop, float light)
{
    transsprite_t *ts;

    if (ztop <= zbot)
    {
        return;
    }
    ts = NewTrans();
    ts->t = t;
    WallQuadVerts(ts->v, t, x1, y1, x2, y2, zbot, ztop, u1, u2, vtop, light);
    ts->depth = ((x1 + x2) * 0.5f - view_x) * view_cos
              + ((y1 + y2) * 0.5f - view_y) * view_sin;
    ts->psxblend = 0;
    ts->shadow = false;
    ts->alpha = 0.66f;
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

static float SectorStartRow(const sector_t *sec, int contrast);

// The COLORMAP start row for a sector (plus a wall's fake contrast); in
// PlayStation Doom, plus 256 times the sector's light colour, which the
// shaders take apart again.
static float SectorStart(const sector_t *sec, int contrast)
{
    const float start = SectorStartRow(sec, contrast);

    // The row can fall a little below 0 (smooth lighting's brightest
    // sectors, more so under a muzzle flash) and is interpolated across
    // each triangle, so the shaders unpack it with a quarter-set margin:
    // rows from -64 to 192 come back with the right colour.
    return psxcolored ? start + 256.0f * 0 : start;
}

// With smooth light, between the rows, from the exact light level.
static float SectorStartRow(const sector_t *sec, int contrast)
{
    float lightnum;

    if (!gl_smooth_light)
    {
        return (float) StartMap(SectorLight(sec) + contrast);
    }
    lightnum = sec->rlightlevel / (float) (1 << LIGHTSEGSHIFT)
             + extralight * LIGHTBRIGHT + contrast;
    lightnum = BETWEEN(0.0f, (float) (LIGHTLEVELS - 1), lightnum);
    return (LIGHTLEVELS - LIGHTBRIGHT - lightnum) * 2.0f * NUMCOLORMAPS
           / LIGHTLEVELS;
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

// Is the point inside the sector's outline? Counts crossings of the
// lines that separate the sector from something else.
static boolean PointInSectorArea(const sector_t *sec, double x, double y)
{
    int i, crossings = 0;

    for (i = 0; i < sec->linecount; ++i)
    {
        const line_t *ld = sec->lines[i];
        double x1, y1, x2, y2;

        if (ld->frontsector == ld->backsector)
        {
            continue;
        }
        x1 = ld->v1->x / 65536.0;
        y1 = ld->v1->y / 65536.0;
        x2 = ld->v2->x / 65536.0;
        y2 = ld->v2->y / 65536.0;
        if ((y1 > y) != (y2 > y)
         && x1 + (y - y1) * (x2 - x1) / (y2 - y1) > x)
        {
            ++crossings;
        }
    }
    return (crossings & 1) != 0;
}

static double PolyArea(const pt_t *p, int n, double *cx, double *cy)
{
    double area = 0.0, sx = 0.0, sy = 0.0;
    int i;

    for (i = 0; i < n; ++i)
    {
        const pt_t *a = &p[i], *b = &p[(i + 1) % n];
        const double c = a->x * b->y - b->x * a->y;

        area += c;
        sx += (a->x + b->x) * c;
        sy += (a->y + b->y) * c;
    }
    if (fabs(area) > 1e-9)
    {
        *cx = sx / (3.0 * area);
        *cy = sy / (3.0 * area);
    }
    return fabs(area) * 0.5;
}

static void CarveSubsector(int ssnum, const pt_t *poly, int n)
{
    const subsector_t *ss = &subsectors[ssnum];
    pt_t *a = malloc((n + ss->numlines + 4) * sizeof(*a));
    pt_t *b = malloc((n + ss->numlines + 4) * sizeof(*b));
    pt_t *cut = malloc((n + ss->numlines + 4) * sizeof(*cut));
    sspoly_t *out = &sspolys[ssnum];
    int i;

    memcpy(a, poly, n * sizeof(*a));
    for (i = 0; i < ss->numlines && n >= 3; ++i)
    {
        const seg_t *seg = &segs[ss->firstline + i];
        const double x1 = seg->v1->x / 65536.0, y1 = seg->v1->y / 65536.0;
        const double x2 = seg->v2->x / 65536.0, y2 = seg->v2->y / 65536.0;
        int nb, ncut;
        double cx = 0.0, cy = 0.0;
        pt_t *t;

        nb = ClipPoly(a, n, b, x1, y1, x2 - x1, y2 - y1, 0);

        // A wall's line can run on past the wall and through floor that
        // belongs to this sector (the node builder only promises that the
        // segs lie on the edge, not that their lines do). Cutting along it
        // leaves a hole that shows the sky. Keep the piece if it is floor.
        ncut = ClipPoly(a, n, cut, x1, y1, x2 - x1, y2 - y1, 1);
        if (ncut >= 3 && ss->sector != NULL
         && PolyArea(cut, ncut, &cx, &cy) > 1.0
         && PointInSectorArea(ss->sector, cx + 0.013, cy + 0.017))
        {
            continue;
        }

        n = nb;
        t = a;
        a = b;
        b = t;
    }
    free(cut);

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

// One edge of a sector's outline, bottom (y0) to top (y1).
typedef struct
{
    double x0, y0, x1, y1;
} sedge_t;

static double EdgeX(const sedge_t *e, double y)
{
    return e->x0 + (e->x1 - e->x0) * (y - e->y0) / (e->y1 - e->y0);
}

typedef struct
{
    int left, right;    // edge numbers
    double ybot;        // where this strip started
    boolean live;
} strip_t;

static float *tri_out;
static int tri_num, tri_max;

static void EmitTri(double ax, double ay, double bx, double by,
                    double cx, double cy)
{
    const double area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);

    if (fabs(area) < 1e-7)
    {
        return;
    }
    if (tri_num + 3 > tri_max)
    {
        tri_max = tri_max ? tri_max * 2 : 192;
        tri_out = I_Realloc(tri_out, tri_max * 2 * sizeof(float));
    }
    tri_out[tri_num * 2 + 0] = (float) ax;
    tri_out[tri_num * 2 + 1] = (float) ay;
    tri_out[tri_num * 2 + 2] = (float) bx;
    tri_out[tri_num * 2 + 3] = (float) by;
    tri_out[tri_num * 2 + 4] = (float) cx;
    tri_out[tri_num * 2 + 5] = (float) cy;
    tri_num += 3;
}

static void EmitStrip(const sedge_t *edges, const strip_t *st, double ytop)
{
    const sedge_t *l = &edges[st->left], *r = &edges[st->right];
    const double lb = EdgeX(l, st->ybot), lt = EdgeX(l, ytop);
    const double rb = EdgeX(r, st->ybot), rt = EdgeX(r, ytop);

    EmitTri(lb, st->ybot, lt, ytop, rt, ytop);
    EmitTri(lb, st->ybot, rt, ytop, rb, st->ybot);
}

static int CompareDouble(const void *a, const void *b)
{
    const double x = *(const double *) a, y = *(const double *) b;

    return x < y ? -1 : x > y;
}

static const sedge_t *sort_edges;
static double sort_y;

static int CompareEdgeAtY(const void *a, const void *b)
{
    const double xa = EdgeX(&sort_edges[*(const int *) a], sort_y);
    const double xb = EdgeX(&sort_edges[*(const int *) b], sort_y);

    return xa < xb ? -1 : xa > xb;
}

// Fill one sector: sweep it bottom to top in strips between the heights
// of its vertices, pair up the edges crossing each strip (even-odd), and
// grow a trapezoid upward for as long as the same two edges bound it.
// Returns false if the outline is not closed.
//
// Some outlines in id's own maps are not.  Two ways to mend one: drop the
// loose lines (bridge false), or bridge the gaps between the loose ends
// (bridge true).  FitSectorPolys tries both and keeps the better.

static boolean BuildSectorPolys(const sector_t *sec, secpoly_t *out,
                                boolean bridge)
{
    sedge_t *edges;
    double *ys;
    int *active;
    strip_t *open, *next;
    int numedges = 0, numys = 0, numopen = 0, i, j, k;
    int balance_bad = 0, numgaps = 0;
    boolean pruned, *keep;
    const vertex_t **ends = NULL;

    out->num = 0;
    // (room for the bridges: at most one for each line)
    edges = malloc((sec->linecount * 2 + 1) * sizeof(*edges));
    ys = malloc((sec->linecount * 4 + 2) * sizeof(*ys));

    // Mapper errors leave dangling chains of lines (a line whose far
    // end no other line of the sector touches, e.g. Doom 2 MAP22's
    // torch niches).  They enclose nothing, so drop them, then require
    // what remains to be closed: each vertex used an even number of times.
    keep = malloc((sec->linecount + 1) * sizeof(*keep));
    for (i = 0; i < sec->linecount; ++i)
    {
        keep[i] = sec->lines[i]->frontsector != sec->lines[i]->backsector;
    }
    if (bridge)
    {
        // The vertices used an odd number of times, joined up in pairs,
        // the closest first.  (E1M3's big room has a gap of 8 units in
        // its outer wall; dropping lines from there unravels all of it.)
        ends = malloc((sec->linecount * 2 + 1) * sizeof(*ends));
        for (i = 0; i < sec->linecount * 2; ++i)
        {
            const line_t *ld = sec->lines[i / 2];
            const vertex_t *v = (i & 1) ? ld->v2 : ld->v1;

            if (!keep[i / 2])
            {
                continue;
            }
            for (j = 0; j < numgaps && ends[j] != v; ++j)
            {
            }
            if (j < numgaps)
            {
                ends[j] = ends[--numgaps];
            }
            else
            {
                ends[numgaps++] = v;
            }
        }
    }
    else do
    {
        pruned = false;
        for (i = 0; i < sec->linecount; ++i)
        {
            const line_t *ld = sec->lines[i];
            int uses1 = 0, uses2 = 0;

            if (!keep[i])
            {
                continue;
            }
            for (j = 0; j < sec->linecount; ++j)
            {
                const line_t *o = sec->lines[j];

                if (!keep[j])
                {
                    continue;
                }
                uses1 += (o->v1 == ld->v1) + (o->v2 == ld->v1);
                uses2 += (o->v1 == ld->v2) + (o->v2 == ld->v2);
            }
            if (uses1 == 1 || uses2 == 1)
            {
                keep[i] = false;
                pruned = true;
                continue;
            }
            if (!pruned)
            {
                balance_bad += (uses1 & 1) + (uses2 & 1);
            }
        }
        if (pruned)
        {
            balance_bad = 0;
        }
    } while (pruned);

    for (i = 0; i < sec->linecount || numgaps > 1; ++i)
    {
        const vertex_t *v1, *v2;
        double x1, y1, x2, y2;

        if (i < sec->linecount)
        {
            if (!keep[i])
            {
                continue;
            }
            v1 = sec->lines[i]->v1;
            v2 = sec->lines[i]->v2;
        }
        else
        {
            double best = 1e30;
            int a = 0, b = 1;

            for (j = 0; j < numgaps; ++j)
            {
                for (k = j + 1; k < numgaps; ++k)
                {
                    const double dx = (ends[j]->x - (double) ends[k]->x);
                    const double dy = (ends[j]->y - (double) ends[k]->y);

                    if (dx * dx + dy * dy < best)
                    {
                        best = dx * dx + dy * dy;
                        a = j;
                        b = k;
                    }
                }
            }
            v1 = ends[a];
            v2 = ends[b];
            ends[b] = ends[--numgaps];
            ends[a] = ends[--numgaps];
        }
        x1 = v1->x / 65536.0;
        y1 = v1->y / 65536.0;
        x2 = v2->x / 65536.0;
        y2 = v2->y / 65536.0;
        ys[numys++] = y1;
        ys[numys++] = y2;
        if (y1 == y2)
        {
            continue;   // flat edges bound no strip
        }
        if (y1 > y2)
        {
            double t = x1; x1 = x2; x2 = t;
            t = y1; y1 = y2; y2 = t;
        }
        edges[numedges].x0 = x1;
        edges[numedges].y0 = y1;
        edges[numedges].x1 = x2;
        edges[numedges].y1 = y2;
        ++numedges;
    }

    free(ends);
    free(keep);
    if (balance_bad || numedges < 2)
    {
        free(edges);
        free(ys);
        return false;
    }

    qsort(ys, numys, sizeof(*ys), CompareDouble);
    for (i = 1, j = 1; i < numys; ++i)
    {
        if (ys[i] != ys[j - 1])
        {
            ys[j++] = ys[i];
        }
    }
    numys = j;

    active = malloc(numedges * sizeof(*active));
    open = calloc(numedges, sizeof(*open));
    next = calloc(numedges, sizeof(*next));
    tri_num = 0;
    sort_edges = edges;

    for (k = 0; k + 1 < numys; ++k)
    {
        const double ya = ys[k], yb = ys[k + 1];
        int numactive = 0, numnext = 0;

        for (i = 0; i < numedges; ++i)
        {
            if (edges[i].y0 <= ya && edges[i].y1 >= yb)
            {
                active[numactive++] = i;
            }
        }
        sort_y = (ya + yb) * 0.5;
        qsort(active, numactive, sizeof(*active), CompareEdgeAtY);

        if (numactive & 1)
        {
            // Two outlines cross here; the even-odd rule cannot pair
            // these up, so this sector is drawn the old way.
            free(edges); free(ys); free(active); free(open); free(next);
            tri_num = 0;
            return false;
        }

        // Continue strips whose two edges still bound this slab; close
        // the others.
        for (i = 0; i + 1 < numactive; i += 2)
        {
            strip_t st = { active[i], active[i + 1], ya, true };

            for (j = 0; j < numopen; ++j)
            {
                if (open[j].live && open[j].left == st.left
                 && open[j].right == st.right)
                {
                    st.ybot = open[j].ybot;
                    open[j].live = false;
                    break;
                }
            }
            next[numnext++] = st;
        }
        for (j = 0; j < numopen; ++j)
        {
            if (open[j].live)
            {
                EmitStrip(edges, &open[j], ya);
            }
        }
        memcpy(open, next, numnext * sizeof(*open));
        numopen = numnext;
    }
    for (j = 0; j < numopen; ++j)
    {
        EmitStrip(edges, &open[j], ys[numys - 1]);
    }

    free(edges);
    free(ys);
    free(active);
    free(open);
    free(next);

    if (tri_num == 0)
    {
        return false;
    }
    out->xy = malloc(tri_num * 2 * sizeof(float));
    memcpy(out->xy, tri_out, tri_num * 2 * sizeof(float));
    out->num = tri_num;
    return true;
}

static boolean InTriangles(const secpoly_t *sp, double x, double y)
{
    int i;

    for (i = 0; i < sp->num; i += 3)
    {
        const float *p = &sp->xy[i * 2];
        const double a = (p[2] - p[0]) * (y - p[1]) - (p[3] - p[1]) * (x - p[0]);
        const double b = (p[4] - p[2]) * (y - p[3]) - (p[5] - p[3]) * (x - p[2]);
        const double c = (p[0] - p[4]) * (y - p[5]) - (p[1] - p[5]) * (x - p[4]);

        if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0))
        {
            return true;
        }
    }
    return false;
}

// How far a sector's polygons are from what the BSP says is the sector (its
// subsectors): the area left out, plus the area too much.  *total is the
// sector's area in the BSP.

static double SectorPolyError(const sector_t *sec, const secpoly_t *sp,
                              double *total)
{
    double missed = 0.0, area = 0.0;
    int i, j;

    *total = 0.0;
    for (i = 0; i < num_sspolys; ++i)
    {
        const sspoly_t *p = &sspolys[i];

        if (subsectors[i].sector != sec)
        {
            continue;
        }
        for (j = 1; j < p->num - 1; ++j)
        {
            const float *a = &p->xy[0], *b = &p->xy[j * 2], *c = b + 2;
            const double t = fabs((b[0] - a[0]) * (double) (c[1] - a[1])
                                  - (c[0] - a[0]) * (double) (b[1] - a[1])) / 2;
            int k, hits = 0;

            // the middle, and a point toward each corner
            for (k = 0; k < 4; ++k)
            {
                const double wa = k == 0 ? 1 / 3.0 : k == 1 ? 0.8 : 0.1;
                const double wb = k == 0 ? 1 / 3.0 : k == 2 ? 0.8 : 0.1;

                hits += InTriangles(sp, a[0] * wa + b[0] * wb
                                        + c[0] * (1 - wa - wb),
                                    a[1] * wa + b[1] * wb
                                        + c[1] * (1 - wa - wb));
            }
            *total += t;
            missed += t * (4 - hits) / 4;
        }
    }
    for (i = 0; i < sp->num; i += 3)
    {
        const float *p = &sp->xy[i * 2];

        area += fabs((p[2] - p[0]) * (double) (p[5] - p[1])
                     - (p[4] - p[0]) * (double) (p[3] - p[1])) / 2;
    }
    return missed + MAX(area - (*total - missed), 0.0);
}

// The best polygons for a sector, or none if its subsectors do better.

static boolean FitSectorPolys(const sector_t *sec, secpoly_t *out)
{
    secpoly_t other = { 0 };
    double total, error = 1e30, othererror;

    if (BuildSectorPolys(sec, out, false))
    {
        error = SectorPolyError(sec, out, &total);
        if (error <= MAX(total * 0.02, 64.0))
        {
            return true;
        }
    }
    if (BuildSectorPolys(sec, &other, true))
    {
        othererror = SectorPolyError(sec, &other, &total);
        if (othererror < error)
        {
            free(out->xy);
            out->xy = other.xy;
            out->num = other.num;
            error = othererror;
        }
        else
        {
            free(other.xy);
        }
    }
    if (out->num > 0 && error <= MAX(total * 0.1, 256.0))
    {
        return true;
    }
    free(out->xy);
    out->xy = NULL;
    out->num = 0;
    return false;
}

static void BuildAllSectorPolys(void)
{
    int i, fallback = 0;

    for (i = 0; i < num_secpolys; ++i)
    {
        free(secpolys[i].xy);
    }
    free(secpolys);
    num_secpolys = numsectors;
    secpolys = calloc(MAX(num_secpolys, 1), sizeof(*secpolys));
    no_sector_flats = M_ParmExists("-noglsectorflats");

    for (i = 0; i < numsectors; ++i)
    {
        secpolys[i].drawn = -1;
        if (!FitSectorPolys(&sectors[i], &secpolys[i]))
        {
            ++fallback;
        }
    }
    if (fallback > 0)
    {
        printf("R_GL: %d of %d sectors have open outlines; drawn per "
               "subsector\n", fallback, numsectors);
    }
}

// [Daniel DOOM] Hexen: a fog map's light fades to grey (FOGMAP); the
// table the shaders read follows the map.
static float fog_rgb[4];
static float fog_k[32];
#define CLAMPF(x) ((x) < 0.0 ? 0.0 : (x) > 1.0 ? 1.0 : (x))

static void LoadLevelColormap(void)
{
    static int loaded = -1;
    const char *name = LevelUseFullBright ? "COLORMAP" : "FOGMAP";

    if (loaded == (int) LevelUseFullBright || colormap_tex == 0
     || W_CheckNumForName(name) < 0)
    {
        return;
    }
    loaded = LevelUseFullBright;
    // the colour a fog map's light fades to: its darkest row, averaged
    fog_rgb[3] = 0.0f;
    if (!LevelUseFullBright)
    {
        const byte *fm = W_CacheLumpName(name, PU_STATIC);
        const byte *pal = W_CacheLumpName("PLAYPAL", PU_CACHE);
        double sum[3] = {0, 0, 0};
        int k, c, r;

        for (k = 0; k < 256; k++)
        {
            for (c = 0; c < 3; c++)
            {
                sum[c] += pal[fm[31 * 256 + k] * 3 + c];
            }
        }
        for (c = 0; c < 3; c++)
        {
            fog_rgb[c] = (float) (sum[c] / (256.0 * 255.0));
        }
        fog_rgb[3] = 1.0f;

        // how far each row has faded to it: the best k for
        // row colour = (1 - k) * colour + k * fog, over the palette
        for (r = 0; r < 32; r++)
        {
            double num = 0.0, den = 0.0;

            for (k = 0; k < 256; k++)
            {
                for (c = 0; c < 3; c++)
                {
                    const double pc = pal[k * 3 + c] / 255.0;
                    const double qc = pal[fm[r * 256 + k] * 3 + c] / 255.0;
                    const double fc = fog_rgb[c];

                    num += (qc - pc) * (fc - pc);
                    den += (fc - pc) * (fc - pc);
                }
            }
            fog_k[r] = den > 0.0 ? (float) CLAMPF(num / den) : 0.0f;
        }
    }
    qglBindTexture(GL_TEXTURE_2D, colormap_tex);
    qglPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    qglTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256,
                  W_LumpLength(W_GetNumForName(name)) / 256, 0, GL_RED,
                  GL_UNSIGNED_BYTE, W_CacheLumpName(name, PU_STATIC));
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
    LoadLevelColormap();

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
    BuildAllSectorPolys();
    level_ready = true;
}

// ---------------------------------------------------------------------
// Per frame geometry


static boolean IsSky(int pic)
{
    return pic == skyflatnum;
}

static void AddSeg(const seg_t *seg)
{
    const side_t *side = seg->sidedef;
    const line_t *line = seg->linedef;
    const sector_t *front = seg->frontsector, *back = seg->backsector;
    // where it is drawn: polyobjects move smoothly between tics
    const float x1 = seg->v1->r_x / 65536.0f, y1 = seg->v1->r_y / 65536.0f;
    const float x2 = seg->v2->r_x / 65536.0f, y2 = seg->v2->r_y / 65536.0f;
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
    light = SectorStart(front, 0);   // Hexen has no fake contrast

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
                                bceil, SectorStart(back, 0));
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
                            bfloor, SectorStart(back, 0));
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
            if (psxmode && (line->flags & ML_PSXTRANSLUCENT))
            {
                AddTransWallQuad(t, x1, y1, x2, y2, MAX(bottom, lo),
                                 MIN(top, hi), u1, u2, top, light);
            }
            else
            {
                AddWallQuad(t, x1, y1, x2, y2, MAX(bottom, lo), MIN(top, hi),
                            u1, u2, top, light);
            }
        }
    }
}

static void AddSectorFlats(const sector_t *sec, secpoly_t *sp)
{
    const float floorz = sec->interpfloorheight / 65536.0f;
    const float ceilz = sec->interpceilingheight / 65536.0f;
    const float light = SectorStart(sec, 0);
    int pass, i;

    sp->drawn = frame_count;
    for (pass = 0; pass < 2; ++pass)
    {
        const float z = pass ? ceilz : floorz;
        const int pic = pass ? sec->ceilingpic : sec->floorpic;
        gltex_t *t;
        glvert_t *v;

        if ((pass ? view_z >= ceilz : view_z <= floorz) || IsSky(pic))
        {
            continue;
        }
        t = FlatTexture(flattranslation[pic]);
        if (t == NULL)
        {
            continue;
        }
        v = AddVerts(t, sp->num);
        for (i = 0; i < sp->num; ++i)
        {
            const float x = sp->xy[i * 2], y = sp->xy[i * 2 + 1];

            SetVert(&v[i], x, y, z, x / 64.0f, -y / 64.0f, light, MODE_FLAT);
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

    // Daniel DOOM: the whole sector at once, when its outline allows
    {
        const int secnum = (int) (sec - sectors);

        if (secnum >= 0 && secnum < num_secpolys && secpolys[secnum].num > 0
         && !no_sector_flats)
        {
            if (secpolys[secnum].drawn != frame_count)
            {
                AddSectorFlats(sec, &secpolys[secnum]);
            }
            return;
        }
    }

    if (p->num < 3)
    {
        return;
    }
    light = SectorStart(sec, 0);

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
    float vbot = 1.0f;
    gltex_t *t;
    glvert_t *v;
    glvert_t quad[6];

    if (crispy->uncapped && thing->interp == true && leveltime > oldleveltime)
    {
        // [Daniel DOOM] PlayStation speed: things move with the world
        const fixed_t f = (psxworld && !thing->player) ? worldfrac : fractionaltic;

        ix = thing->oldx + FixedMul(thing->x - thing->oldx, f);
        iy = thing->oldy + FixedMul(thing->y - thing->oldy, f);
        iz = thing->oldz + FixedMul(thing->z - thing->oldz, f);
        iangle = LerpAngleF(thing->oldangle, thing->angle, f);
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
    // Behind the view (with the pitch: looking down shows what is below)
    if (depth * view_pcos + (iz / 65536.0f + 32.0f - view_z) * view_psin
        < -64.0f)
    {
        return;
    }

    if ((unsigned) thing->sprite >= (unsigned) numsprites
     || (thing->flags2 & MF2_DONTDRAW))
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
    // Hexen: feet in water and lava are hidden; the sprite sinks by
    // floorclip and its bottom is cut off
    if (thing->floorclip > 0)
    {
        const float fc = thing->floorclip / 65536.0f;

        top -= fc;
        bottom = top - MAX(t->h - fc, 1.0f);
        vbot = MAX(t->h - fc, 1.0f) / t->h;
    }
    else if (gl_sprite_lift && bottom < floorz && top > floorz
     && !(thing->flags & MF_MISSILE))
    {
        top += floorz - bottom;
        bottom = floorz;
    }

    rx = view_sin;
    ry = -view_cos;

    if (fixedcolormap == NULL && psxmode)
    {
        // [Daniel DOOM] PlayStation Doom: no fall-off with distance; the
        // row (+19) comes from here.  Full bright is white, 1.25x.
        mode = MODE_FULL;
        light = (thing->frame & FF_FULLBRIGHT) ? PSX_OVERROWS
              : PSX_OVERROWS + PSX_LightRow(MIN(255, sec->rlightlevel
                                                   + extralight * 16), 128)
                + (psxcolored ? 256.0f * 0 : 0.0f);
    }
    else if (fixedcolormap == NULL && (thing->frame & FF_FULLBRIGHT)
          && LevelUseFullBright)       // fog maps light nothing up
    {
        mode = MODE_FULL;
        light = 0;
    }
    else
    {
        mode = MODE_SCALE;
        light = SectorStart(sec, 0);
    }

    {
        const float u0 = flip ? 1.0f : 0.0f, u1 = flip ? 0.0f : 1.0f;
        const float lx = fx + rx * left, ly = fy + ry * left;
        const float hx = fx + rx * right, hy = fy + ry * right;

        SetVert(&quad[0], lx, ly, top, u0, 0, light, mode);
        SetVert(&quad[1], lx, ly, bottom, u0, vbot, light, mode);
        SetVert(&quad[2], hx, hy, bottom, u1, vbot, light, mode);
        quad[3] = quad[0];
        quad[4] = quad[2];
        SetVert(&quad[5], hx, hy, top, u1, 0, light, mode);
    }

    // [Daniel DOOM] A sprite against a wall (a torch, a hanging body) is a
    // card through its middle: the wall would hide the half behind it,
    // where the software renderer draws it whole.  Moved toward the eye
    // and shrunk by the same amount, it looks the same and clears the
    // wall.
    if (!(thing->flags & MF_MISSILE) && depth > 8.0f)
    {
        const float pull = MIN(MIN(thing->radius / 65536.0f + 4.0f, 24.0f),
                               depth - 4.0f);
        const float k = (depth - pull) / depth;
        int q;

        for (q = 0; q < 6; q++)
        {
            quad[q].x = view_x + (quad[q].x - view_x) * k;
            quad[q].y = view_y + (quad[q].y - view_y) * k;
            quad[q].z = view_z + (quad[q].z - view_z) * k;
        }
    }

    if (psxmode ? PSX_BlendMode(thing) >= 0
                : ((thing->flags & (MF_SHADOW | MF_ALTSHADOW))
                   || (crispy->translucency && (thing->flags & MF_TRANSLUCENT))))
    {
        transsprite_t *ts = NewTrans();

        ts->t = t;
        memcpy(ts->v, quad, sizeof(quad));
        ts->depth = depth;
        ts->psxblend = psxmode ? PSX_BlendMode(thing) : -1;
        // Heretic's shadows (ghosts, the invisible) are see-through, not
        // Doom's fuzz
        ts->shadow = false;
        // Hexen's tinttab (ghosts) is faint, its alt tinttab less so
        ts->alpha = (thing->flags & MF_SHADOW) ? 0.38f
                  : (thing->flags & MF_ALTSHADOW) ? 0.56f : 0.66f;
        return;
    }

    v = AddVerts(t, 6);
    memcpy(v, quad, sizeof(quad));
}

// ---------------------------------------------------------------------
// Visibility: the BSP is walked front to back, and an angle clipper (as
// in GZDoom) remembers which directions solid walls already cover, so
// only what can be seen is sent to the GPU.  Angles are measured around
// the view, turned so the view direction is 0x80000000.

typedef struct
{
    unsigned lo, hi;    // inclusive
} cliprange_t;

#define MAXCLIP 2048

static cliprange_t cliprange[MAXCLIP];
static int num_clip;
static double clip_vx, clip_vy;
static int *sector_seen;
static int num_sector_seen;

static int no_cull = -1;   // -noglcull: send everything (for comparison)

static unsigned ClipAngle(double x, double y)
{
    const double a = atan2(y - clip_vy, x - clip_vx);
    const long long u = (long long) floor(a * (4294967296.0 / (2.0 * M_PI)));

    return (unsigned) u - viewangle + 0x80000000u;
}

// Is any part of lo..hi (lo <= hi) left uncovered?
static boolean RangeVisible(unsigned lo, unsigned hi)
{
    int i;

    for (i = 0; i < num_clip; ++i)
    {
        if (cliprange[i].lo <= lo && cliprange[i].hi >= hi)
        {
            return false;
        }
        if (cliprange[i].lo > lo)
        {
            break;
        }
    }
    return true;
}

static void AddClipRange(unsigned lo, unsigned hi)
{
    cliprange_t merged;
    int i, first, last;

    // the ranges that overlap or touch lo..hi
    for (first = 0; first < num_clip
                    && (unsigned long long) cliprange[first].hi + 1 < lo;
         ++first)
    {
    }
    for (last = first; last < num_clip
                       && cliprange[last].lo <= (unsigned long long) hi + 1;
         ++last)
    {
    }
    merged.lo = lo;
    merged.hi = hi;
    if (last > first)
    {
        merged.lo = MIN(lo, cliprange[first].lo);
        merged.hi = MAX(hi, cliprange[last - 1].hi);
    }
    else if (num_clip == MAXCLIP)
    {
        return;     // full: draw a little more than needed
    }
    // replace first..last-1 with merged
    memmove(&cliprange[first + 1], &cliprange[last],
            (num_clip - last) * sizeof(cliprange[0]));
    num_clip -= last - first - 1;
    cliprange[first] = merged;
    (void) i;
}

// lo to hi going anticlockwise, which may wrap through 0.
static boolean ArcVisible(unsigned lo, unsigned hi)
{
    if (lo <= hi)
    {
        return RangeVisible(lo, hi);
    }
    return RangeVisible(lo, 0xffffffffu) || RangeVisible(0, hi);
}

static void AddArc(unsigned lo, unsigned hi)
{
    if (lo <= hi)
    {
        AddClipRange(lo, hi);
    }
    else
    {
        AddClipRange(lo, 0xffffffffu);
        AddClipRange(0, hi);
    }
}

// Start the frame: everything outside the view's horizontal extent is
// covered.  Looking far enough up or down, the view sees all around.
static void ClipStart(void)
{
    const float fovk = 1.0f / tanf(R_FieldOfView() * 3.14159265f / 360.0f);
    const double f_x = fovk * scaledviewwidth_nonwide / (double) scaledviewwidth;
    const double f_y = fovk * scaledviewwidth_nonwide / (double) viewheight;
    // the lowest level-forward component of the view's corner rays
    const double fmin = view_pcos - fabs(view_psin) / f_y;

    clip_vx = viewx / 65536.0;
    clip_vy = viewy / 65536.0;
    num_clip = 0;
    if (no_cull < 0)
    {
        no_cull = M_ParmExists("-noglcull");
    }
    if (fmin > 0.05 && !no_cull)
    {
        double half = atan2(1.0 / f_x, fmin) + 4.0 * M_PI / 180.0;
        unsigned h;

        if (half < M_PI * 0.98)
        {
            h = (unsigned) (half * (4294967296.0 / (2.0 * M_PI)));
            AddClipRange(0, 0x80000000u - h);
            AddClipRange(0x80000000u + h, 0xffffffffu);
        }
    }
}

static boolean ClipFull(void)
{
    return num_clip == 1 && cliprange[0].lo == 0
        && cliprange[0].hi == 0xffffffffu;
}

static boolean BoxVisible(const fixed_t *box)
{
    const double top = box[BOXTOP] / 65536.0, bottom = box[BOXBOTTOM] / 65536.0;
    const double left = box[BOXLEFT] / 65536.0, right = box[BOXRIGHT] / 65536.0;
    unsigned a[4], ref;
    int i, lo = 0, hi = 0;

    if (clip_vx >= left - 1.0 && clip_vx <= right + 1.0
     && clip_vy >= bottom - 1.0 && clip_vy <= top + 1.0)
    {
        return true;
    }
    a[0] = ClipAngle(left, top);
    a[1] = ClipAngle(right, top);
    a[2] = ClipAngle(right, bottom);
    a[3] = ClipAngle(left, bottom);
    ref = a[0];
    for (i = 1; i < 4; ++i)
    {
        const int d = (int) (a[i] - ref);

        lo = MIN(lo, d);
        hi = MAX(hi, d);
    }
    return ArcVisible(ref + (unsigned) lo, ref + (unsigned) hi);
}

static void WalkSeg(const seg_t *seg)
{
    const double x1 = seg->v1->r_x / 65536.0, y1 = seg->v1->r_y / 65536.0;
    const double x2 = seg->v2->r_x / 65536.0, y2 = seg->v2->r_y / 65536.0;
    const sector_t *front = seg->frontsector, *back = seg->backsector;
    unsigned a1, a2;

    // the side facing away
    if ((x2 - x1) * (clip_vy - y1) - (y2 - y1) * (clip_vx - x1) > 0.0)
    {
        return;
    }
    a1 = ClipAngle(x1, y1);
    a2 = ClipAngle(x2, y2);
    if (a1 - a2 >= 0x80000000u)
    {
        return;     // edge on, or seen from behind
    }
    if (!ArcVisible(a2, a1))
    {
        return;
    }

    AddSeg(seg);
    if (seg->linedef != NULL)
    {
        seg->linedef->flags |= ML_MAPPED;
    }

    // Solid: one-sided, or a closed door or lift.
    if (back == NULL
     || back->interpceilingheight <= front->interpfloorheight
     || back->interpfloorheight >= front->interpceilingheight
     || back->interpceilingheight <= back->interpfloorheight)
    {
        if (!no_cull)
        {
            AddArc(a2, a1);
        }
    }
}

static void WalkSubsector(int num)
{
    const subsector_t *ss = &subsectors[num];
    sector_t *sec = ss->sector;
    int i;

    if (sec != NULL)
    {
        const int secnum = (int) (sec - sectors);

        if (secnum >= 0 && secnum < num_sector_seen
         && sector_seen[secnum] != frame_count)
        {
            mobj_t *thing;

            sector_seen[secnum] = frame_count;
            for (thing = sec->thinglist; thing != NULL; thing = thing->snext)
            {
                AddThing(thing, sec);
            }
        }
    }
    if (num < num_sspolys)
    {
        AddFlats(num);
    }
    // Hexen's polyobjects (sliding and swinging walls): their segs, as
    // the software renderer draws them, before the subsector's own
    if (ss->poly != NULL)
    {
        for (i = 0; i < ss->poly->numsegs; ++i)
        {
            WalkSeg(ss->poly->segs[i]);
        }
    }
    for (i = 0; i < ss->numlines; ++i)
    {
        WalkSeg(&segs[ss->firstline + i]);
    }
}

static void WalkNode(int bspnum)
{
    while (!(bspnum & NF_SUBSECTOR))
    {
        const node_t *bsp = &nodes[bspnum];
        const int side = R_PointOnSide(viewx, viewy, (node_t *) bsp);

        if (BoxVisible(bsp->bbox[side]))
        {
            WalkNode(bsp->children[side]);
        }
        if (ClipFull() || !BoxVisible(bsp->bbox[side ^ 1]))
        {
            return;
        }
        bspnum = bsp->children[side ^ 1];
    }
    WalkSubsector(bspnum == -1 ? 0 : (bspnum & ~NF_SUBSECTOR));
}

// ---------------------------------------------------------------------
// Drawing

static void SetCommonUniforms(const uniforms_t *u, const int *vp)
{
    // [Daniel DOOM] field of view: 1 / tan(fov / 2)
    const float fovk = 1.0f / tanf(R_FieldOfView() * 3.14159265f / 360.0f);
    const float f_x = fovk * scaledviewwidth_nonwide / scaledviewwidth;
    const float f_y = fovk * scaledviewwidth_nonwide / viewheight;
    const float shear = (float) r_gl_shear;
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
    if (u->psxlight >= 0)
    {
        qglUniform1i(u->psxlight, 5);
    }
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

// The palette flash as a tint of the base palette, per channel: the
// current palette's darkest and brightest entries against the base's.
static void SetFinishUniforms(const uniforms_t *u)
{
    float mul[3], add[3];
    int c;

    for (c = 0; c < 3; ++c)
    {
        const float bb = base_rgb[black_index * 3 + c];
        const float wb = base_rgb[white_index * 3 + c];
        const float bc = i_raw_palette[black_index * 3 + c];
        const float wc = i_raw_palette[white_index * 3 + c];

        mul[c] = wb > bb ? (wc - bc) / (wb - bb) : 1.0f;
        add[c] = (bc - bb * mul[c]) / 255.0f;
    }
    qglUniform3f(u->tintmul, mul[0], mul[1], mul[2]);
    if (u->fog >= 0)
    {
        qglUniform4f(u->fog, fog_rgb[0], fog_rgb[1], fog_rgb[2], fog_rgb[3]);
        qglUniform1fv(u->fogk, 32, fog_k);
    }
    qglUniform3f(u->tintadd, add[0], add[1], add[2]);
    qglUniform1i(u->gamma, 3);
    if (u->basepal >= 0)
    {
        qglUniform1i(u->basepal, 4);
    }
}

// [Daniel DOOM] Hexen's double sky: sky 1, with its holes, over sky 2
// (already drawn), each layer scrolling by its own offset.
static void DrawFrontSky(gltex_t *back, const uniforms_t *u, GLenum mode,
                         int first, int count)
{
    gltex_t *front;

    if (!DoubleSky || (front = WallTexture(texturetranslation[Sky1Texture]))
                      == NULL)
    {
        return;
    }
    qglBindTexture(GL_TEXTURE_2D, front->tex);
    qglUniform1i(u->skymask, 1);
    qglUniform4f(u->sky, (float) (SKY_ANGLE(true) / 4294967296.0),
                 skytexturemid / 65536.0f,
                 320.0f / scaledviewwidth_nonwide * viewheight / 2.0f, 1.0f);
    qglDrawArrays(mode, first, count);
    qglUniform1i(u->skymask, 0);
    qglUniform4f(u->sky, (float) (SKY_ANGLE(false) / 4294967296.0),
                 skytexturemid / 65536.0f,
                 320.0f / scaledviewwidth_nonwide * viewheight / 2.0f, 1.0f);
    qglBindTexture(GL_TEXTURE_2D, back->tex);
}

void R_GL_RenderView(player_t *player)
{
    int vp[4];
    int i, total, first, fixedrow;
    const boolean truecolor = TrueColor();
    const uniforms_t *const wuni = truecolor ? &wru : &wu;
    const uniforms_t *const suni = truecolor ? &sru : &su;
    gltex_t *sky;

    if (!InitGL())
    {
        static boolean warned;

        // [Daniel DOOM] say so on screen, not only in the log
        if (!warned && player != NULL)
        {
            warned = true;
            P_SetMessage(player, "HARDWARE RENDERER FAILED: USING SOFTWARE "
                                 "(SEE DANIEL-DOOM.LOG)", true);
        }
        return;
    }
    if (!level_ready || num_sspolys != numsubsectors)
    {
        R_GL_LevelLoaded();
    }
    CheckTextureMode();

    ++frame_count;
    num_used = 0;
    num_trans = 0;

    view_x = viewx / 65536.0f;
    view_y = viewy / 65536.0f;
    view_z = viewz / 65536.0f;
    view_cos = (float) cos(viewangle * (2.0 * M_PI / 4294967296.0));
    view_sin = (float) sin(viewangle * (2.0 * M_PI / 4294967296.0));
    view_pcos = (float) cos(r_gl_pitch);
    view_psin = (float) sin(r_gl_pitch);

    for (i = 0; i < numsectors; ++i)
    {
        R_MaybeInterpolateSector(&sectors[i]);
    }
    R_InterpolateTextureOffsets();

    // What can be seen, front to back.
    if (num_sector_seen != numsectors)
    {
        free(sector_seen);
        num_sector_seen = numsectors;
        sector_seen = calloc(MAX(numsectors, 1), sizeof(*sector_seen));
    }
    {
        static int stats = -1, frames, walk_us, last_ms;
        const int t0 = stats ? I_GetTimeUS() : 0;

        if (stats < 0)
        {
            stats = M_ParmExists("-glstats");
        }
        ClipStart();
        if (numnodes > 0)
        {
            WalkNode(numnodes - 1);
        }
        else if (numsubsectors > 0)
        {
            WalkSubsector(0);
        }
        if (stats)
        {
            int n = 0;

            walk_us += I_GetTimeUS() - t0;
            ++frames;
            for (i = 0; i < num_used; ++i)
            {
                n += used[i]->num;
            }
            if (I_GetTimeMS() - last_ms >= 2000)
            {
                printf("R_GL: %d batches, %d vertices, %d sprites see-through,"
                       " walk %.3f ms, %d fps\n", num_used, n, num_trans,
                       walk_us / 1000.0 / frames,
                       frames * 1000 / MAX(I_GetTimeMS() - last_ms, 1));
                frames = 0;
                walk_us = 0;
                last_ms = I_GetTimeMS();
            }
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
    if (total > 0)
    {
        Upload_Verts(frame_verts, total);
    }

    // Viewport: the view window of the 2D buffer, in window pixels.
    I_GL_BufferRectToWindow(viewwindowx, viewwindowy, scaledviewwidth,
                            viewheight, vp);
    qglViewport(vp[0], vp[1], vp[2], vp[3]);
    qglScissor(vp[0], vp[1], vp[2], vp[3]);
    qglEnable(GL_SCISSOR_TEST);
    qglDepthMask(GL_TRUE);
    qglClear(GL_DEPTH_BUFFER_BIT);
    qglDisable(GL_BLEND);

    // Gamma, if it changed.
    if (memcmp(gamma_now, I_GammaTable(), 256) != 0)
    {
        memcpy(gamma_now, I_GammaTable(), 256);
        qglBindTexture(GL_TEXTURE_2D, gamma_tex);
        qglTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RED,
                         GL_UNSIGNED_BYTE, gamma_now);
    }

    qglActiveTexture(GL_TEXTURE1);
    qglBindTexture(GL_TEXTURE_2D, colormap_tex);
    qglActiveTexture(GL_TEXTURE2);
    qglBindTexture(GL_TEXTURE_2D, I_GL_PaletteTexture());
    qglActiveTexture(GL_TEXTURE3);
    qglBindTexture(GL_TEXTURE_2D, gamma_tex);
    qglActiveTexture(GL_TEXTURE4);
    qglBindTexture(GL_TEXTURE_2D, basepal_tex);
    qglActiveTexture(GL_TEXTURE5);
    qglBindTexture(GL_TEXTURE_2D, psxlight_tex);
    qglActiveTexture(GL_TEXTURE0);

    fixedrow = fixedcolormap != NULL
             ? (int) ((fixedcolormap - colormaps) / 256) : -1;
    // smooth diminishing lighting has more rows; the shaders want 0..33
    if (fixedrow > 0 && NUMCOLORMAPS != 32)
    {
        fixedrow = fixedrow * 32 / NUMCOLORMAPS;
    }

    qglEnable(GL_DEPTH_TEST);
    qglDepthFunc(GL_LEQUAL);
    qglDepthMask(GL_TRUE);

    sky = WallTexture(texturetranslation[skytexture]);
    if (sky != NULL)
    {
        float mid = skytexturemid / 65536.0f;
        float iscale = 320.0f / scaledviewwidth_nonwide;

        if (crispy->stretchsky && sky->h < 200)
        {
            iscale = iscale * sky->h / SKYSTRETCH_HEIGHT;
            mid = mid * sky->h / SKYSTRETCH_HEIGHT;
        }
        qglUseProgram(truecolor ? sky_rgb_prog : sky_prog);
        SetCommonUniforms(suni, vp);
        SetFinishUniforms(suni);
        qglUniform1i(suni->fixedrow, fixedrow);
        qglUniform1i(suni->skydome, gl_sky_dome != 0);
        qglUniform1i(suni->skymask, 0);
        qglUniform4f(suni->sky, (float) (SKY_ANGLE(false) / 4294967296.0),
                     mid, iscale * viewheight / 2.0f, 1.0f);
        qglUniform3f(suni->skytop, sky->top[0], sky->top[1], sky->top[2]);
        qglUniform3f(suni->skybot, sky->bottom[0], sky->bottom[1],
                     sky->bottom[2]);
        qglBindTexture(GL_TEXTURE_2D, sky->tex);

        // The sky "steps" first: they hide what is behind them, as the
        // software renderer's sky hack does.
        if (sky_batch.frame == frame_count && sky_batch.num > 0)
        {
            qglDrawArrays(GL_TRIANGLES, total - num_trans * 6
                          - sky_batch.num, sky_batch.num);
            DrawFrontSky(sky, suni, GL_TRIANGLES,
                         total - num_trans * 6 - sky_batch.num, sky_batch.num);
        }
    }

    qglUseProgram(truecolor ? world_rgb_prog : world_prog);
    SetCommonUniforms(wuni, vp);
    if (truecolor)
    {
        SetFinishUniforms(wuni);
        qglUniform1i(wuni->banded, !gl_smooth_light);
    }
    qglUniform1i(wuni->fixedrow, fixedrow);
    qglUniform4f(wuni->lightparams, (float) LIGHTSCALESHIFT,
                 (float) MAXLIGHTSCALE, (float) LIGHTZSHIFT,
                 (float) MAXLIGHTZ);
    qglUniform1f(wuni->alpha, 1.0f);
    qglUniform1i(wuni->shadow, 0);
    qglUniform2f(wuni->psx, psxmode ? (float) LIGHTLEVELS : 0.0f,
                 (float) LIGHTBRIGHT);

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

    // The sky where nothing else was drawn: only those pixels run its
    // shader.
    if (sky != NULL)
    {
        qglUseProgram(truecolor ? sky_rgb_prog : sky_prog);
        qglBindTexture(GL_TEXTURE_2D, sky->tex);
        qglDepthMask(GL_FALSE);
        qglUniform1i(suni->full, 1);
        qglDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        DrawFrontSky(sky, suni, GL_TRIANGLE_STRIP, 0, 4);
        qglUniform1i(suni->full, 0);
        qglDepthMask(GL_TRUE);
        qglUseProgram(truecolor ? world_rgb_prog : world_prog);
    }

    if (num_trans > 0)
    {
        first = total - num_trans * 6;
        qglEnable(GL_BLEND);
        qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        qglDepthMask(GL_FALSE);
        for (i = 0; i < num_trans; ++i)
        {
            const int pb = trans[i].psxblend;

            if (pb >= 0)
            {
                // the PlayStation's modes: 50%, add, subtract, add 25%
                qglBlendEquation(pb == 2 ? GL_FUNC_REVERSE_SUBTRACT
                                         : GL_FUNC_ADD);
                qglBlendFunc(GL_SRC_ALPHA, pb == 0 ? GL_ONE_MINUS_SRC_ALPHA
                                                   : GL_ONE);
                qglUniform1f(wuni->alpha, pb == 0 ? 0.5f : pb == 3 ? 0.25f
                                                              : 1.0f);
                qglUniform1i(wuni->shadow, 0);
                qglBindTexture(GL_TEXTURE_2D, trans[i].t->tex);
                qglDrawArrays(GL_TRIANGLES, first + i * 6, 6);
                qglBlendEquation(GL_FUNC_ADD);
                qglBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                continue;
            }
            qglUniform1i(wuni->shadow, trans[i].shadow);
            qglUniform1f(wuni->alpha, trans[i].shadow ? 0.45f : trans[i].alpha);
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
