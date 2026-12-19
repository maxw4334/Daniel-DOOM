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
//  [Daniel DOOM] The hardware renderer on Vulkan.
//
//  The renderers (doom/heretic/hexen r_gl.c) and i_glvideo.c draw through
//  the qgl* function pointers.  With Vulkan, those point here: a small
//  OpenGL 3.3 subset, just what the renderers use, recorded into Vulkan
//  command buffers.  Shaders are compiled ahead of time to SPIR-V
//  (tools/gen-vkgl-shaders.py) and found by a hash of their GLSL.
//
//  How it maps:
//   - plain uniforms live in one uniform block per program; glUniform*
//     writes a CPU copy, which goes to a per-frame ring at the next draw;
//   - texture units become combined image samplers, one descriptor set
//     per change of textures;
//   - vertex buffers keep a CPU copy that goes to the ring when changed;
//   - the fixed-function state (blend, depth, topology, vertex layout)
//     picks a pipeline from a cache;
//   - framebuffers and renderbuffers are images; the frame is drawn
//     upside down (negative viewport height) so OpenGL's bottom-left
//     origin holds for glViewport, glScissor and glReadPixels.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"

#include "i_glvideo.h"
#include "i_vkgl.h"
#include "i_vkinternal.h"
#include "i_vkvideo.h"
#include "m_misc.h"

// --- the shaders, built by tools/gen-vkgl-shaders.py -------------------------

enum
{
    VKGL_INT, VKGL_FLOAT, VKGL_VEC2, VKGL_VEC3, VKGL_VEC4, VKGL_IVEC2,
    VKGL_IVEC3, VKGL_IVEC4, VKGL_SAMPLER2D, VKGL_MAT4
};

typedef struct
{
    const char *name;
    int type;
    int offset;     // in the uniform block; -1 for samplers
    int count;      // array length
    int stride;     // between array elements
    int binding;    // samplers: the descriptor binding
} vkgl_uniform_t;

typedef struct
{
    const char *name;
    int location;
} vkgl_attrib_t;

typedef struct
{
    unsigned long long hash;
    const unsigned int *vs;
    size_t vs_size;
    const unsigned int *fs;
    size_t fs_size;
    int block_size;
    const vkgl_uniform_t *uniforms;
    int num_uniforms;
    const vkgl_attrib_t *attribs;
} vkgl_shader_t;

#include "i_vkglshaders.h"

#define NUM_SHADERS (sizeof(vkgl_shaders) / sizeof(vkgl_shaders[0]))

// --- limits ------------------------------------------------------------------

#define MAX_UNITS     16    // texture units
#define MAX_SAMPLERS  8     // sampler bindings 1..8 in a program
#define MAX_ATTRIBS   8
#define RING_CHUNK    (4 << 20)
#define FLUSH_AT      (64 << 20)    // upload this much, then wait for it
#define SETS_PER_POOL 1024

// --- objects -----------------------------------------------------------------

typedef struct
{
    boolean used;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkFormat format;
    VkImageAspectFlags aspect;
    VkImageLayout layout;
    int w, h, levels, bpp;
    // sampler state
    GLint min_filter, mag_filter, wrap_s, wrap_t;
    float anisotropy;
    VkSampler sampler;      // cached for the state above
} vktex_t;

typedef struct
{
    boolean used;
    byte *data;             // CPU copy
    size_t size;
    size_t valid;           // bytes written since the last BufferData
    boolean dirty;
    VkBuffer gpu;           // where the copy is in the ring
    VkDeviceSize gpu_offset;
    unsigned int gpu_serial;
} vkbuf_t;

typedef struct
{
    boolean enabled;
    GLint size;
    GLenum type;
    GLboolean normalized;
    GLsizei stride;
    size_t offset;
    GLuint buffer;
} vkattrib_t;

typedef struct
{
    boolean used;
    vkattrib_t attribs[MAX_ATTRIBS];
} vkvao_t;

typedef struct
{
    boolean used;
    GLuint color, depth;    // renderbuffers
    VkFramebuffer fb;       // for (color, depth), made on first use
    VkImageView fb_color, fb_depth;
} vkfbo_t;

typedef struct
{
    boolean used;
    const vkgl_shader_t *shader;
    VkShaderModule vs, fs;
    byte *block;            // the uniform block, CPU copy
    int block_size;         // rounded up
    boolean dirty;
    VkBuffer gpu;
    VkDeviceSize gpu_offset;
    unsigned int gpu_serial;
    int sampler_unit[MAX_SAMPLERS + 1];     // by binding
    int attrib_location[MAX_ATTRIBS];       // GL attribute -> location
} vkprog_t;

// Pipelines are made for each combination of the state below.
typedef struct
{
    GLuint program;
    VkPrimitiveTopology topology;
    byte blend, depth_test, depth_write;
    GLenum blend_src, blend_dst, blend_eq, depth_func;
    struct
    {
        int location;       // -1: none
        GLint size;
        GLenum type;
        GLboolean normalized;
        GLsizei stride;
    } attribs[MAX_ATTRIBS];
} pipekey_t;

typedef struct
{
    pipekey_t key;
    VkPipeline pipeline;
} pipeline_t;

// A ring of host-visible memory per frame, for uniforms, vertices and
// texture uploads.
typedef struct
{
    VkBuffer buffer;
    VkDeviceMemory memory;
    byte *ptr;
    VkDeviceSize size, used;
} chunk_t;

typedef enum { GARBAGE_IMAGE, GARBAGE_VIEW, GARBAGE_MEMORY, GARBAGE_FB,
               GARBAGE_BUFFER } garbage_kind_t;

typedef struct
{
    garbage_kind_t kind;
    uint64_t handle;
} garbage_t;

typedef struct
{
    VkCommandBuffer cmd;
    VkFence fence;
    chunk_t *chunks;
    int num_chunks;
    int chunk;              // the one being filled
    VkDeviceSize uploaded;  // texture bytes since the last wait
    VkDescriptorPool *pools;
    int num_pools, pool;
    garbage_t *garbage;
    int num_garbage, max_garbage;
} frame_t;

// --- state -------------------------------------------------------------------

static boolean vkgl_active;
static VkCommandPool command_pool;
static frame_t frames[I_VK_FRAMES];
static int cur_frame;
static boolean recording;
static unsigned int ring_serial = 1;   // changes whenever the ring is reused

static VkRenderPass render_pass;
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout pipeline_layout;
static VkFormat depth_format;
static VkDeviceSize ubo_align;

static vktex_t *textures;
static int num_textures;
static vktex_t *renderbuffers;
static int num_renderbuffers;
static vkbuf_t *buffers;
static int num_buffers;
static vkvao_t *vaos;
static int num_vaos;
static vkfbo_t *fbos;
static int num_fbos;
static vkprog_t *programs;
static int num_programs;
static pipeline_t *pipelines;
static int num_pipelines, max_pipelines;

typedef struct
{
    int min_filter, mag_filter, wrap_s, wrap_t;
    float anisotropy;
    VkSampler sampler;
} samplerkey_t;

static samplerkey_t *samplers;
static int num_samplers;

static vktex_t dummy;   // 1x1 black, for unbound units

// GL state
static GLenum gl_error;
static GLuint bound_units[MAX_UNITS];
static int active_unit;
static GLuint bound_array_buffer;
static GLuint bound_vao;
static GLuint bound_renderbuffer;
static GLuint draw_fbo, read_fbo;
static GLuint current_program;
static boolean st_blend, st_depth_test, st_scissor_test;
static boolean st_depth_write = true;
static GLenum st_blend_src = GL_ONE, st_blend_dst = 0 /* GL_ZERO */;
static GLenum st_blend_eq = GL_FUNC_ADD, st_depth_func = 0x0201; // GL_LESS
static GLint st_viewport[4], st_scissor[4];
static GLfloat st_clear_color[4];
static GLint unpack_alignment = 4, pack_alignment = 4;

// what is bound in the command buffer
static boolean pass_active;
static GLuint pass_fbo;
static int pass_w, pass_h;
static VkPipeline bound_pipeline;
static VkDescriptorSet bound_set;
static GLuint bound_set_program;
static VkDescriptorImageInfo bound_set_images[MAX_SAMPLERS];
static VkBuffer bound_set_ubo;
static float bound_push_height = -1.0f;

static char renderer_string[300];

// --- helpers -----------------------------------------------------------------

static void SetError(GLenum e)
{
    if (gl_error == 0)
    {
        gl_error = e;
    }
}

static int MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    uint32_t i;

    for (i = 0; i < ivk.memprops.memoryTypeCount; i++)
    {
        if ((bits & (1u << i))
         && (ivk.memprops.memoryTypes[i].propertyFlags & want) == want)
        {
            return (int) i;
        }
    }
    return -1;
}

static boolean AllocMemory(VkMemoryRequirements *req, VkMemoryPropertyFlags want,
                           VkDeviceMemory *out)
{
    VkMemoryAllocateInfo ai;
    int type = MemoryType(req->memoryTypeBits, want);

    if (type < 0 && (want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
    {
        type = MemoryType(req->memoryTypeBits, 0);
    }
    if (type < 0)
    {
        return false;
    }
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req->size;
    ai.memoryTypeIndex = type;
    return ivk.vkAllocateMemory(ivk.device, &ai, NULL, out) == VK_SUCCESS;
}

static boolean HostBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                          VkBuffer *buf, VkDeviceMemory *mem, byte **ptr)
{
    VkBufferCreateInfo ci;
    VkMemoryRequirements req;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.size = size;
    ci.usage = usage;
    if (ivk.vkCreateBuffer(ivk.device, &ci, NULL, buf) != VK_SUCCESS)
    {
        return false;
    }
    ivk.vkGetBufferMemoryRequirements(ivk.device, *buf, &req);
    if (!AllocMemory(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                         | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, mem))
    {
        ivk.vkDestroyBuffer(ivk.device, *buf, NULL);
        return false;
    }
    ivk.vkBindBufferMemory(ivk.device, *buf, *mem, 0);
    return ivk.vkMapMemory(ivk.device, *mem, 0, size, 0, (void **) ptr)
           == VK_SUCCESS;
}

static void DestroyNow(garbage_kind_t kind, uint64_t h);
static void BeginRecording(void);
static boolean shutting_down;

// Free an object once the GPU is done with it: it goes with the frame
// being recorded, and is freed when that frame's slot comes round again
// and its fence has been waited for (which also retires the frame before
// it on the queue).
static void Discard(garbage_kind_t kind, uint64_t handle)
{
    frame_t *f;

    if (handle == 0)
    {
        return;
    }
    if (shutting_down)
    {
        DestroyNow(kind, handle);
        return;
    }
    BeginRecording();
    f = &frames[cur_frame];
    if (f->num_garbage == f->max_garbage)
    {
        f->max_garbage = f->max_garbage ? f->max_garbage * 2 : 64;
        f->garbage = realloc(f->garbage, f->max_garbage * sizeof(garbage_t));
    }
    f->garbage[f->num_garbage].kind = kind;
    f->garbage[f->num_garbage].handle = handle;
    f->num_garbage++;
}

static void DestroyNow(garbage_kind_t kind, uint64_t h)
{
    switch (kind)
        {
            case GARBAGE_IMAGE:
                ivk.vkDestroyImage(ivk.device, (VkImage) h, NULL);
                break;
            case GARBAGE_VIEW:
                ivk.vkDestroyImageView(ivk.device, (VkImageView) h, NULL);
                break;
            case GARBAGE_MEMORY:
                ivk.vkFreeMemory(ivk.device, (VkDeviceMemory) h, NULL);
                break;
            case GARBAGE_FB:
                ivk.vkDestroyFramebuffer(ivk.device, (VkFramebuffer) h, NULL);
                break;
            case GARBAGE_BUFFER:
                ivk.vkDestroyBuffer(ivk.device, (VkBuffer) h, NULL);
                break;
        }
}

static void EmptyGarbage(frame_t *f)
{
    int i;

    for (i = 0; i < f->num_garbage; i++)
    {
        DestroyNow(f->garbage[i].kind, f->garbage[i].handle);
    }
    f->num_garbage = 0;
}

// --- recording ---------------------------------------------------------------

static void ResetFrame(frame_t *f)
{
    int i;

    EmptyGarbage(f);
    for (i = 0; i < f->num_chunks; i++)
    {
        f->chunks[i].used = 0;
    }
    f->chunk = 0;
    f->uploaded = 0;
    for (i = 0; i < f->num_pools; i++)
    {
        ivk.vkResetDescriptorPool(ivk.device, f->pools[i], 0);
    }
    f->pool = 0;
    ring_serial++;
}

static void BeginRecording(void)
{
    frame_t *f = &frames[cur_frame];
    VkCommandBufferBeginInfo bi;

    if (recording)
    {
        return;
    }
    ivk.vkWaitForFences(ivk.device, 1, &f->fence, VK_TRUE, UINT64_MAX);
    ivk.vkResetFences(ivk.device, 1, &f->fence);
    ResetFrame(f);
    ivk.vkResetCommandBuffer(f->cmd, 0);
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    ivk.vkBeginCommandBuffer(f->cmd, &bi);
    recording = true;
    pass_active = false;
    bound_pipeline = VK_NULL_HANDLE;
    bound_set = VK_NULL_HANDLE;
    bound_push_height = -1.0f;
}

static VkCommandBuffer Cmd(void)
{
    BeginRecording();
    return frames[cur_frame].cmd;
}

static void EndPass(void)
{
    if (pass_active)
    {
        ivk.vkCmdEndRenderPass(frames[cur_frame].cmd);
        pass_active = false;
    }
}

// Submit what is recorded and wait for it, then carry on recording the
// same frame (for glReadPixels, and to bound the memory big uploads use).
static void Flush(void)
{
    frame_t *f = &frames[cur_frame];
    VkSubmitInfo si;

    if (!recording)
    {
        return;
    }
    EndPass();
    ivk.vkEndCommandBuffer(f->cmd);
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f->cmd;
    ivk.vkQueueSubmit(ivk.queue, 1, &si, f->fence);
    recording = false;
    // BeginRecording waits for the fence and starts over
    BeginRecording();
}

// Room in this frame's ring.
static boolean RingAlloc(VkDeviceSize size, VkDeviceSize align, VkBuffer *buf,
                         VkDeviceSize *offset, byte **ptr)
{
    frame_t *f = &frames[cur_frame];

    BeginRecording();
    for (;;)
    {
        chunk_t *c;

        if (f->chunk < f->num_chunks)
        {
            VkDeviceSize at;

            c = &f->chunks[f->chunk];
            at = (c->used + align - 1) / align * align;
            if (at + size <= c->size)
            {
                c->used = at + size;
                *buf = c->buffer;
                *offset = at;
                *ptr = c->ptr + at;
                return true;
            }
            f->chunk++;
            continue;
        }
        // a new chunk
        f->chunks = realloc(f->chunks, (f->num_chunks + 1) * sizeof(chunk_t));
        c = &f->chunks[f->num_chunks];
        memset(c, 0, sizeof(*c));
        c->size = size > RING_CHUNK ? size : RING_CHUNK;
        if (!HostBuffer(c->size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT
                               | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                               | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                               | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                        &c->buffer, &c->memory, &c->ptr))
        {
            return false;
        }
        f->num_chunks++;
    }
}

static VkDescriptorSet NewSet(void)
{
    frame_t *f = &frames[cur_frame];
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSet set;

    for (;;)
    {
        if (f->pool < f->num_pools)
        {
            memset(&ai, 0, sizeof(ai));
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = f->pools[f->pool];
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &set_layout;
            if (ivk.vkAllocateDescriptorSets(ivk.device, &ai, &set) == VK_SUCCESS)
            {
                return set;
            }
            f->pool++;
            continue;
        }
        {
            VkDescriptorPoolSize sizes[2];
            VkDescriptorPoolCreateInfo ci;
            VkDescriptorPool pool;

            sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            sizes[0].descriptorCount = SETS_PER_POOL;
            sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            sizes[1].descriptorCount = SETS_PER_POOL * MAX_SAMPLERS;
            memset(&ci, 0, sizeof(ci));
            ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            ci.maxSets = SETS_PER_POOL;
            ci.poolSizeCount = 2;
            ci.pPoolSizes = sizes;
            if (ivk.vkCreateDescriptorPool(ivk.device, &ci, NULL, &pool) != VK_SUCCESS)
            {
                return VK_NULL_HANDLE;
            }
            f->pools = realloc(f->pools, (f->num_pools + 1) * sizeof(*f->pools));
            f->pools[f->num_pools++] = pool;
        }
    }
}

// --- images ------------------------------------------------------------------

static void Transition(vktex_t *t, VkImageLayout to)
{
    VkImageMemoryBarrier b;

    if (t->layout == to)
    {
        return;
    }
    EndPass();
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = t->layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = t->image;
    b.subresourceRange.aspectMask = t->aspect;
    b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    b.subresourceRange.layerCount = 1;
    ivk.vkCmdPipelineBarrier(Cmd(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
                             0, NULL, 1, &b);
    t->layout = to;
}

static void FreeImage(vktex_t *t)
{
    Discard(GARBAGE_VIEW, (uint64_t) t->view);
    Discard(GARBAGE_IMAGE, (uint64_t) t->image);
    Discard(GARBAGE_MEMORY, (uint64_t) t->memory);
    t->view = VK_NULL_HANDLE;
    t->image = VK_NULL_HANDLE;
    t->memory = VK_NULL_HANDLE;
    t->w = t->h = 0;
}

static int MipLevels(int w, int h)
{
    int n = 1;

    while (w > 1 || h > 1)
    {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        n++;
    }
    return n;
}

static boolean MakeImage(vktex_t *t, int w, int h, VkFormat format, int levels,
                         VkImageUsageFlags usage, VkImageAspectFlags aspect)
{
    VkImageCreateInfo ci;
    VkMemoryRequirements req;
    VkImageViewCreateInfo vci;

    FreeImage(t);
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = w;
    ci.extent.height = h;
    ci.extent.depth = 1;
    ci.mipLevels = levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (ivk.vkCreateImage(ivk.device, &ci, NULL, &t->image) != VK_SUCCESS)
    {
        t->image = VK_NULL_HANDLE;
        return false;
    }
    ivk.vkGetImageMemoryRequirements(ivk.device, t->image, &req);
    if (!AllocMemory(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &t->memory))
    {
        ivk.vkDestroyImage(ivk.device, t->image, NULL);
        t->image = VK_NULL_HANDLE;
        return false;
    }
    ivk.vkBindImageMemory(ivk.device, t->image, t->memory, 0);
    memset(&vci, 0, sizeof(vci));
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = t->image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = format;
    vci.subresourceRange.aspectMask = aspect;
    vci.subresourceRange.levelCount = levels;
    vci.subresourceRange.layerCount = 1;
    ivk.vkCreateImageView(ivk.device, &vci, NULL, &t->view);
    t->format = format;
    t->aspect = aspect;
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->w = w;
    t->h = h;
    t->levels = levels;
    return true;
}

// A new texture's levels start black, as sampling them before they are
// filled would show whatever the memory held.
static void ClearImage(vktex_t *t)
{
    VkClearColorValue black;
    VkImageSubresourceRange range;

    memset(&black, 0, sizeof(black));
    memset(&range, 0, sizeof(range));
    range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    range.levelCount = VK_REMAINING_MIP_LEVELS;
    range.layerCount = 1;
    Transition(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    ivk.vkCmdClearColorImage(Cmd(), t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             &black, 1, &range);
}

// --- texture formats ---------------------------------------------------------

static boolean TexFormat(GLint ifmt, GLenum fmt, VkFormat *vf, int *bpp)
{
    (void) fmt;
    switch (ifmt)
    {
        case GL_R8:
        case GL_RED:
            *vf = VK_FORMAT_R8_UNORM;
            *bpp = 1;
            return true;
        case GL_RG8:
        case GL_RG:
            *vf = VK_FORMAT_R8G8_UNORM;
            *bpp = 2;
            return true;
        case GL_RGBA8:
        case GL_RGBA:
            *vf = VK_FORMAT_R8G8B8A8_UNORM;
            *bpp = 4;
            return true;
        default:
            return false;
    }
}

static int FormatBpp(GLenum fmt)
{
    switch (fmt)
    {
        case GL_RED: return 1;
        case GL_RG: return 2;
        case GL_RGB: return 3;
        default: return 4;
    }
}

// Copy pixels (OpenGL's unpack rules) into the ring and from there into
// the image.
static void Upload(vktex_t *t, int x, int y, int w, int h, GLenum fmt,
                   const void *data)
{
    const int src_bpp = FormatBpp(fmt);
    size_t src_pitch = (size_t) w * src_bpp;
    size_t dst_pitch = (size_t) w * t->bpp;
    VkBuffer buf;
    VkDeviceSize offset;
    byte *dst;
    VkBufferImageCopy copy;
    int row;

    if (w <= 0 || h <= 0)
    {
        return;
    }
    if (frames[cur_frame].uploaded > FLUSH_AT)
    {
        Flush();
    }
    src_pitch = (src_pitch + unpack_alignment - 1) / unpack_alignment
                * unpack_alignment;
    if (!RingAlloc(dst_pitch * h, 16, &buf, &offset, &dst))
    {
        SetError(0x0505);   // GL_OUT_OF_MEMORY
        return;
    }
    frames[cur_frame].uploaded += dst_pitch * h;
    for (row = 0; row < h; row++)
    {
        const byte *s = (const byte *) data + row * src_pitch;
        byte *d = dst + row * dst_pitch;

        if (src_bpp == t->bpp)
        {
            memcpy(d, s, dst_pitch);
        }
        else
        {
            int i, c;

            for (i = 0; i < w; i++)
            {
                for (c = 0; c < t->bpp; c++)
                {
                    d[i * t->bpp + c] = c < src_bpp ? s[i * src_bpp + c]
                                                    : (c == 3 ? 255 : 0);
                }
            }
        }
    }
    Transition(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    memset(&copy, 0, sizeof(copy));
    copy.bufferOffset = offset;
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageOffset.x = x;
    copy.imageOffset.y = y;
    copy.imageExtent.width = w;
    copy.imageExtent.height = h;
    copy.imageExtent.depth = 1;
    ivk.vkCmdCopyBufferToImage(Cmd(), buf, t->image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
}

// --- object names ------------------------------------------------------------

#define GEN_NAMES(func, type, array, count) \
static void I_GL_APIENTRY func(GLsizei n, GLuint *out) \
{ \
    int i, k; \
    for (i = 0; i < n; i++) \
    { \
        for (k = 1; k < count; k++) \
        { \
            if (!array[k].used) break; \
        } \
        if (k >= count) \
        { \
            int old = count; \
            count = count ? count * 2 : 64; \
            array = realloc(array, count * sizeof(type)); \
            memset(array + old, 0, (count - old) * sizeof(type)); \
        } \
        memset(&array[k], 0, sizeof(type)); \
        array[k].used = true; \
        out[i] = k; \
    } \
}

static void InitTexture(vktex_t *t);

GEN_NAMES(GenTexturesRaw, vktex_t, textures, num_textures)
GEN_NAMES(GenRenderbuffersRaw, vktex_t, renderbuffers, num_renderbuffers)
GEN_NAMES(vk_GenBuffers, vkbuf_t, buffers, num_buffers)
GEN_NAMES(vk_GenVertexArrays, vkvao_t, vaos, num_vaos)
GEN_NAMES(vk_GenFramebuffers, vkfbo_t, fbos, num_fbos)

static void InitTexture(vktex_t *t)
{
    t->min_filter = GL_NEAREST_MIPMAP_LINEAR;
    t->mag_filter = GL_LINEAR;
    t->wrap_s = GL_REPEAT;
    t->wrap_t = GL_REPEAT;
    t->anisotropy = 1.0f;
}

static void I_GL_APIENTRY vk_GenTextures(GLsizei n, GLuint *out)
{
    int i;

    GenTexturesRaw(n, out);
    for (i = 0; i < n; i++)
    {
        InitTexture(&textures[out[i]]);
    }
}

static void I_GL_APIENTRY vk_GenRenderbuffers(GLsizei n, GLuint *out)
{
    GenRenderbuffersRaw(n, out);
}

static vktex_t *Texture(GLuint name)
{
    return name > 0 && (int) name < num_textures && textures[name].used
           ? &textures[name] : NULL;
}

static vktex_t *BoundTexture(void)
{
    return Texture(bound_units[active_unit]);
}

static vkbuf_t *Buffer(GLuint name)
{
    return name > 0 && (int) name < num_buffers && buffers[name].used
           ? &buffers[name] : NULL;
}

static vkprog_t *Program(GLuint name)
{
    return name > 0 && (int) name < num_programs && programs[name].used
           ? &programs[name] : NULL;
}

static vkfbo_t *Fbo(GLuint name)
{
    return name > 0 && (int) name < num_fbos && fbos[name].used
           ? &fbos[name] : NULL;
}

static vktex_t *Renderbuffer(GLuint name)
{
    return name > 0 && (int) name < num_renderbuffers && renderbuffers[name].used
           ? &renderbuffers[name] : NULL;
}

// --- the OpenGL functions ----------------------------------------------------

static const GLubyte *I_GL_APIENTRY vk_GetString(GLenum name)
{
    if (name == GL_RENDERER)
    {
        return (const GLubyte *) renderer_string;
    }
    if (name == GL_VERSION)
    {
        return (const GLubyte *) "3.3 (Vulkan)";
    }
    return (const GLubyte *) "";
}

static GLenum I_GL_APIENTRY vk_GetError(void)
{
    GLenum e = gl_error;

    gl_error = 0;
    return e;
}

static void I_GL_APIENTRY vk_Viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    st_viewport[0] = x;
    st_viewport[1] = y;
    st_viewport[2] = w;
    st_viewport[3] = h;
}

static void I_GL_APIENTRY vk_Scissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
    st_scissor[0] = x;
    st_scissor[1] = y;
    st_scissor[2] = w;
    st_scissor[3] = h;
}

static void I_GL_APIENTRY vk_Enable(GLenum cap)
{
    switch (cap)
    {
        case GL_BLEND: st_blend = true; break;
        case GL_DEPTH_TEST: st_depth_test = true; break;
        case GL_SCISSOR_TEST: st_scissor_test = true; break;
        default: break;
    }
}

static void I_GL_APIENTRY vk_Disable(GLenum cap)
{
    switch (cap)
    {
        case GL_BLEND: st_blend = false; break;
        case GL_DEPTH_TEST: st_depth_test = false; break;
        case GL_SCISSOR_TEST: st_scissor_test = false; break;
        default: break;
    }
}

static void I_GL_APIENTRY vk_ClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    st_clear_color[0] = r;
    st_clear_color[1] = g;
    st_clear_color[2] = b;
    st_clear_color[3] = a;
}

static void I_GL_APIENTRY vk_BlendFunc(GLenum s, GLenum d)
{
    st_blend_src = s;
    st_blend_dst = d;
}

static void I_GL_APIENTRY vk_BlendEquation(GLenum mode)
{
    st_blend_eq = mode;
}

static void I_GL_APIENTRY vk_DepthFunc(GLenum func)
{
    st_depth_func = func;
}

static void I_GL_APIENTRY vk_DepthMask(GLboolean flag)
{
    st_depth_write = flag != 0;
}

static void I_GL_APIENTRY vk_ColorMask(GLboolean r, GLboolean g, GLboolean b,
                                       GLboolean a)
{
    (void) r; (void) g; (void) b; (void) a;
}

static void I_GL_APIENTRY vk_DeleteTextures(GLsizei n, const GLuint *t)
{
    int i, u;

    for (i = 0; i < n; i++)
    {
        vktex_t *tex = Texture(t[i]);

        if (tex == NULL)
        {
            continue;
        }
        FreeImage(tex);
        tex->used = false;
        for (u = 0; u < MAX_UNITS; u++)
        {
            if (bound_units[u] == t[i])
            {
                bound_units[u] = 0;
            }
        }
    }
    bound_set = VK_NULL_HANDLE;
}

static void I_GL_APIENTRY vk_BindTexture(GLenum target, GLuint t)
{
    (void) target;
    bound_units[active_unit] = t;
}

static void I_GL_APIENTRY vk_ActiveTexture(GLenum unit)
{
    int u = (int) (unit - GL_TEXTURE0);

    if (u >= 0 && u < MAX_UNITS)
    {
        active_unit = u;
    }
}

static void I_GL_APIENTRY vk_TexImage2D(GLenum target, GLint level, GLint ifmt,
                                        GLsizei w, GLsizei h, GLint border,
                                        GLenum fmt, GLenum type,
                                        const void *data)
{
    vktex_t *t = BoundTexture();
    VkFormat vf;
    int bpp;

    (void) target; (void) border; (void) type;
    if (t == NULL || level != 0 || !TexFormat(ifmt, fmt, &vf, &bpp)
     || w <= 0 || h <= 0)
    {
        SetError(0x0500);   // GL_INVALID_ENUM
        return;
    }
    if (t->image == VK_NULL_HANDLE || t->w != w || t->h != h || t->format != vf)
    {
        if (!MakeImage(t, w, h, vf, MipLevels(w, h),
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                       | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT))
        {
            SetError(0x0505);
            return;
        }
        t->bpp = bpp;
        ClearImage(t);
        bound_set = VK_NULL_HANDLE;
    }
    if (data != NULL)
    {
        Upload(t, 0, 0, w, h, fmt, data);
    }
    Transition(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void I_GL_APIENTRY vk_TexSubImage2D(GLenum target, GLint level, GLint x,
                                           GLint y, GLsizei w, GLsizei h,
                                           GLenum fmt, GLenum type,
                                           const void *data)
{
    vktex_t *t = BoundTexture();

    (void) target; (void) type;
    if (t == NULL || t->image == VK_NULL_HANDLE || level != 0 || data == NULL
     || x < 0 || y < 0 || x + w > t->w || y + h > t->h)
    {
        SetError(0x0501);   // GL_INVALID_VALUE
        return;
    }
    Upload(t, x, y, w, h, fmt, data);
    Transition(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void I_GL_APIENTRY vk_TexParameteri(GLenum target, GLenum pname, GLint param)
{
    vktex_t *t = BoundTexture();

    (void) target;
    if (t == NULL)
    {
        return;
    }
    switch (pname)
    {
        case GL_TEXTURE_MIN_FILTER: t->min_filter = param; break;
        case GL_TEXTURE_MAG_FILTER: t->mag_filter = param; break;
        case GL_TEXTURE_WRAP_S: t->wrap_s = param; break;
        case GL_TEXTURE_WRAP_T: t->wrap_t = param; break;
        case GL_TEXTURE_MAX_ANISOTROPY: t->anisotropy = (float) param; break;
        default: return;
    }
    t->sampler = VK_NULL_HANDLE;
}

static void I_GL_APIENTRY vk_TexParameterf(GLenum target, GLenum pname, GLfloat param)
{
    vktex_t *t = BoundTexture();

    if (pname == GL_TEXTURE_MAX_ANISOTROPY)
    {
        if (t != NULL)
        {
            t->anisotropy = param;
            t->sampler = VK_NULL_HANDLE;
        }
        return;
    }
    vk_TexParameteri(target, pname, (GLint) param);
}

static void I_GL_APIENTRY vk_PixelStorei(GLenum pname, GLint param)
{
    if (param != 1 && param != 2 && param != 4 && param != 8)
    {
        return;
    }
    if (pname == GL_UNPACK_ALIGNMENT)
    {
        unpack_alignment = param;
    }
    else if (pname == GL_PACK_ALIGNMENT)
    {
        pack_alignment = param;
    }
}

static void I_GL_APIENTRY vk_GenerateMipmap(GLenum target)
{
    vktex_t *t = BoundTexture();
    VkCommandBuffer cmd;
    VkImageMemoryBarrier b;
    int level, w, h;

    (void) target;
    if (t == NULL || t->image == VK_NULL_HANDLE || t->levels < 2)
    {
        return;
    }
    Transition(t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    cmd = Cmd();
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = t->image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    w = t->w;
    h = t->h;
    for (level = 1; level < t->levels; level++)
    {
        VkImageBlit blit;
        const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;

        // the level above: written, now read
        b.subresourceRange.baseMipLevel = level - 1;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        ivk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL,
                                 0, NULL, 1, &b);
        memset(&blit, 0, sizeof(blit));
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = level - 1;
        blit.srcSubresource.layerCount = 1;
        blit.srcOffsets[1].x = w;
        blit.srcOffsets[1].y = h;
        blit.srcOffsets[1].z = 1;
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = level;
        blit.dstSubresource.layerCount = 1;
        blit.dstOffsets[1].x = nw;
        blit.dstOffsets[1].y = nh;
        blit.dstOffsets[1].z = 1;
        ivk.vkCmdBlitImage(cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                           &blit, VK_FILTER_LINEAR);
        w = nw;
        h = nh;
    }
    // every level but the last is TRANSFER_SRC now; bring them together
    b.subresourceRange.baseMipLevel = 0;
    b.subresourceRange.levelCount = t->levels - 1;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ivk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL,
                             0, NULL, 1, &b);
    Transition(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void I_GL_APIENTRY vk_GetFloatv(GLenum pname, GLfloat *v)
{
    if (pname == GL_MAX_TEXTURE_MAX_ANISOTROPY && ivk.anisotropy)
    {
        *v = ivk.props.limits.maxSamplerAnisotropy;
        return;
    }
    SetError(0x0500);
}

// Shaders come from i_vkglshaders.h: I_GL_Program goes to I_VKGL_Program.
static GLuint I_GL_APIENTRY vk_CreateShader(GLenum type) { (void) type; return 0; }
static void I_GL_APIENTRY vk_ShaderSource(GLuint s, GLsizei n, const GLchar *const *src,
                                          const GLint *len)
{ (void) s; (void) n; (void) src; (void) len; }
static void I_GL_APIENTRY vk_CompileShader(GLuint s) { (void) s; }
static void I_GL_APIENTRY vk_GetShaderiv(GLuint s, GLenum pname, GLint *v)
{ (void) s; (void) pname; *v = 0; }
static void I_GL_APIENTRY vk_GetShaderInfoLog(GLuint s, GLsizei max, GLsizei *len,
                                              GLchar *log)
{ (void) s; (void) len; if (max > 0) log[0] = '\0'; }
static void I_GL_APIENTRY vk_DeleteShader(GLuint s) { (void) s; }
static GLuint I_GL_APIENTRY vk_CreateProgram(void) { return 0; }
static void I_GL_APIENTRY vk_AttachShader(GLuint p, GLuint s) { (void) p; (void) s; }
static void I_GL_APIENTRY vk_BindAttribLocation(GLuint p, GLuint i, const GLchar *n)
{ (void) p; (void) i; (void) n; }
static void I_GL_APIENTRY vk_LinkProgram(GLuint p) { (void) p; }
static void I_GL_APIENTRY vk_GetProgramiv(GLuint p, GLenum pname, GLint *v)
{ (void) p; (void) pname; *v = 0; }
static void I_GL_APIENTRY vk_GetProgramInfoLog(GLuint p, GLsizei max, GLsizei *len,
                                               GLchar *log)
{ (void) p; (void) len; if (max > 0) log[0] = '\0'; }

static void I_GL_APIENTRY vk_UseProgram(GLuint p)
{
    current_program = p;
}

static GLint I_GL_APIENTRY vk_GetUniformLocation(GLuint p, const GLchar *name)
{
    vkprog_t *prog = Program(p);
    char base[64];
    const char *bracket;
    int element = 0, i;

    if (prog == NULL)
    {
        return -1;
    }
    M_StringCopy(base, name, sizeof(base));
    bracket = strchr(name, '[');
    if (bracket != NULL)
    {
        base[bracket - name] = '\0';
        element = atoi(bracket + 1);
    }
    for (i = 0; i < prog->shader->num_uniforms; i++)
    {
        const vkgl_uniform_t *u = &prog->shader->uniforms[i];

        if (!strcmp(u->name, base) && element < u->count)
        {
            return (i << 8) | element;
        }
    }
    return -1;
}

// Where a uniform of the current program is in its block (NULL for
// samplers, which glUniform1i handles, and for unknown locations).
static void *UniformAt(GLint loc, int *count_left)
{
    vkprog_t *prog = Program(current_program);
    const vkgl_uniform_t *u;
    int index = loc >> 8, element = loc & 255;

    if (prog == NULL || loc < 0 || index >= prog->shader->num_uniforms)
    {
        return NULL;
    }
    u = &prog->shader->uniforms[index];
    if (u->type == VKGL_SAMPLER2D || u->offset < 0)
    {
        return NULL;
    }
    if (count_left != NULL)
    {
        *count_left = u->count - element;
    }
    prog->dirty = true;
    return prog->block + u->offset + element * u->stride;
}

static void I_GL_APIENTRY vk_Uniform1i(GLint loc, GLint v)
{
    vkprog_t *prog = Program(current_program);
    int index = loc >> 8;

    if (prog != NULL && loc >= 0 && index < prog->shader->num_uniforms
     && prog->shader->uniforms[index].type == VKGL_SAMPLER2D)
    {
        const int binding = prog->shader->uniforms[index].binding;

        if (binding >= 1 && binding <= MAX_SAMPLERS)
        {
            prog->sampler_unit[binding] = v;
            if (current_program == bound_set_program)
            {
                bound_set = VK_NULL_HANDLE;
            }
        }
        return;
    }
    {
        int *p = UniformAt(loc, NULL);

        if (p != NULL)
        {
            *p = v;
        }
    }
}

static void I_GL_APIENTRY vk_Uniform1f(GLint loc, GLfloat v)
{
    float *p = UniformAt(loc, NULL);

    if (p != NULL)
    {
        p[0] = v;
    }
}

static void I_GL_APIENTRY vk_Uniform2f(GLint loc, GLfloat a, GLfloat b)
{
    float *p = UniformAt(loc, NULL);

    if (p != NULL)
    {
        p[0] = a;
        p[1] = b;
    }
}

static void I_GL_APIENTRY vk_Uniform3f(GLint loc, GLfloat a, GLfloat b, GLfloat c)
{
    float *p = UniformAt(loc, NULL);

    if (p != NULL)
    {
        p[0] = a;
        p[1] = b;
        p[2] = c;
    }
}

static void I_GL_APIENTRY vk_Uniform4f(GLint loc, GLfloat a, GLfloat b, GLfloat c,
                                       GLfloat d)
{
    float *p = UniformAt(loc, NULL);

    if (p != NULL)
    {
        p[0] = a;
        p[1] = b;
        p[2] = c;
        p[3] = d;
    }
}

static void I_GL_APIENTRY vk_Uniform1fv(GLint loc, GLsizei n, const GLfloat *v)
{
    vkprog_t *prog = Program(current_program);
    int left = 0, i, stride;
    byte *p = UniformAt(loc, &left);

    if (p == NULL)
    {
        return;
    }
    stride = prog->shader->uniforms[loc >> 8].stride;
    if (stride == 0)
    {
        stride = 4;
    }
    for (i = 0; i < n && i < left; i++)
    {
        memcpy(p + i * stride, &v[i], sizeof(float));
    }
}

static void I_GL_APIENTRY vk_BindVertexArray(GLuint a)
{
    bound_vao = a;
}

static void I_GL_APIENTRY vk_BindBuffer(GLenum target, GLuint b)
{
    if (target == GL_ARRAY_BUFFER)
    {
        bound_array_buffer = b;
    }
}

static void I_GL_APIENTRY vk_BufferData(GLenum target, GLsizeiptr size,
                                        const void *data, GLenum usage)
{
    vkbuf_t *b = Buffer(bound_array_buffer);

    (void) target; (void) usage;
    if (b == NULL || size < 0)
    {
        return;
    }
    if ((size_t) size != b->size)
    {
        free(b->data);
        b->data = calloc(1, size + 1);
        b->size = size;
    }
    b->valid = 0;
    if (data != NULL)
    {
        memcpy(b->data, data, size);
        b->valid = size;
    }
    b->dirty = true;
}

static void I_GL_APIENTRY vk_BufferSubData(GLenum target, GLintptr offset,
                                           GLsizeiptr size, const void *data)
{
    vkbuf_t *b = Buffer(bound_array_buffer);

    (void) target;
    if (b == NULL || offset < 0 || size < 0 || (size_t) (offset + size) > b->size)
    {
        SetError(0x0501);
        return;
    }
    memcpy(b->data + offset, data, size);
    if ((size_t) (offset + size) > b->valid)
    {
        b->valid = offset + size;
    }
    b->dirty = true;
}

static void I_GL_APIENTRY vk_VertexAttribPointer(GLuint index, GLint size,
                                                 GLenum type, GLboolean norm,
                                                 GLsizei stride, const void *ptr)
{
    vkattrib_t *a;

    if (bound_vao == 0 || (int) bound_vao >= num_vaos || index >= MAX_ATTRIBS)
    {
        return;
    }
    a = &vaos[bound_vao].attribs[index];
    a->size = size;
    a->type = type;
    a->normalized = norm;
    a->stride = stride;
    a->offset = (size_t) ptr;
    a->buffer = bound_array_buffer;
}

static void I_GL_APIENTRY vk_EnableVertexAttribArray(GLuint index)
{
    if (bound_vao != 0 && (int) bound_vao < num_vaos && index < MAX_ATTRIBS)
    {
        vaos[bound_vao].attribs[index].enabled = true;
    }
}

// --- framebuffers ------------------------------------------------------------

static void I_GL_APIENTRY vk_BindFramebuffer(GLenum target, GLuint f)
{
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)
    {
        if (draw_fbo != f)
        {
            EndPass();
        }
        draw_fbo = f;
    }
    if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER)
    {
        read_fbo = f;
    }
}

static void FreeFbo(vkfbo_t *f)
{
    Discard(GARBAGE_FB, (uint64_t) f->fb);
    f->fb = VK_NULL_HANDLE;
}

static void I_GL_APIENTRY vk_DeleteFramebuffers(GLsizei n, const GLuint *f)
{
    int i;

    for (i = 0; i < n; i++)
    {
        vkfbo_t *fbo = Fbo(f[i]);

        if (fbo != NULL)
        {
            if (draw_fbo == f[i])
            {
                EndPass();
                draw_fbo = 0;
            }
            FreeFbo(fbo);
            fbo->used = false;
        }
    }
}

static void I_GL_APIENTRY vk_BindRenderbuffer(GLenum target, GLuint r)
{
    (void) target;
    bound_renderbuffer = r;
}

static void I_GL_APIENTRY vk_DeleteRenderbuffers(GLsizei n, const GLuint *r)
{
    int i, k;

    for (i = 0; i < n; i++)
    {
        vktex_t *rb = Renderbuffer(r[i]);

        if (rb == NULL)
        {
            continue;
        }
        // framebuffers that use it need a new VkFramebuffer
        for (k = 1; k < num_fbos; k++)
        {
            if (fbos[k].used && (fbos[k].color == r[i] || fbos[k].depth == r[i]))
            {
                if (draw_fbo == (GLuint) k)
                {
                    EndPass();
                }
                FreeFbo(&fbos[k]);
            }
        }
        FreeImage(rb);
        rb->used = false;
    }
}

static void I_GL_APIENTRY vk_RenderbufferStorage(GLenum target, GLenum fmt,
                                                 GLsizei w, GLsizei h)
{
    vktex_t *rb = Renderbuffer(bound_renderbuffer);
    boolean ok;

    (void) target;
    if (rb == NULL)
    {
        return;
    }
    if (fmt == GL_DEPTH_COMPONENT24)
    {
        ok = MakeImage(rb, w, h, depth_format, 1,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT);
        rb->bpp = 4;
    }
    else
    {
        ok = MakeImage(rb, w, h, VK_FORMAT_R8G8B8A8_UNORM, 1,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                       | VK_IMAGE_USAGE_SAMPLED_BIT
                       | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                       | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT);
        rb->bpp = 4;
    }
    if (!ok)
    {
        SetError(0x0505);
    }
}

static void I_GL_APIENTRY vk_FramebufferRenderbuffer(GLenum target,
                                                     GLenum attachment,
                                                     GLenum rbtarget, GLuint rb)
{
    vkfbo_t *f = Fbo(target == GL_READ_FRAMEBUFFER ? read_fbo : draw_fbo);

    (void) rbtarget;
    if (f == NULL)
    {
        return;
    }
    if (attachment == GL_COLOR_ATTACHMENT0)
    {
        f->color = rb;
    }
    else if (attachment == GL_DEPTH_ATTACHMENT)
    {
        f->depth = rb;
    }
    EndPass();
    FreeFbo(f);
}

static GLenum I_GL_APIENTRY vk_CheckFramebufferStatus(GLenum target)
{
    vkfbo_t *f = Fbo(target == GL_READ_FRAMEBUFFER ? read_fbo : draw_fbo);
    vktex_t *c, *d;

    if (f == NULL)
    {
        return 0;
    }
    c = Renderbuffer(f->color);
    d = Renderbuffer(f->depth);
    if (c == NULL || d == NULL || c->image == VK_NULL_HANDLE
     || d->image == VK_NULL_HANDLE || c->w != d->w || c->h != d->h)
    {
        return 0x8CD6;  // GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT
    }
    return GL_FRAMEBUFFER_COMPLETE;
}

// Start drawing into the bound framebuffer.
static boolean BeginPass(void)
{
    vkfbo_t *f = Fbo(draw_fbo);
    vktex_t *c, *d;
    VkRenderPassBeginInfo rpi;

    if (pass_active && pass_fbo == draw_fbo)
    {
        return true;
    }
    EndPass();
    if (f == NULL)
    {
        return false;
    }
    c = Renderbuffer(f->color);
    d = Renderbuffer(f->depth);
    if (c == NULL || d == NULL || c->image == VK_NULL_HANDLE
     || d->image == VK_NULL_HANDLE)
    {
        return false;
    }
    if (f->fb == VK_NULL_HANDLE || f->fb_color != c->view || f->fb_depth != d->view)
    {
        VkFramebufferCreateInfo ci;
        VkImageView views[2];

        FreeFbo(f);
        views[0] = c->view;
        views[1] = d->view;
        memset(&ci, 0, sizeof(ci));
        ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        ci.renderPass = render_pass;
        ci.attachmentCount = 2;
        ci.pAttachments = views;
        ci.width = c->w;
        ci.height = c->h;
        ci.layers = 1;
        if (ivk.vkCreateFramebuffer(ivk.device, &ci, NULL, &f->fb) != VK_SUCCESS)
        {
            f->fb = VK_NULL_HANDLE;
            return false;
        }
        f->fb_color = c->view;
        f->fb_depth = d->view;
    }
    Transition(c, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    Transition(d, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);

    memset(&rpi, 0, sizeof(rpi));
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = render_pass;
    rpi.framebuffer = f->fb;
    rpi.renderArea.extent.width = c->w;
    rpi.renderArea.extent.height = c->h;
    ivk.vkCmdBeginRenderPass(Cmd(), &rpi, VK_SUBPASS_CONTENTS_INLINE);
    pass_active = true;
    pass_fbo = draw_fbo;
    pass_w = c->w;
    pass_h = c->h;
    return true;
}

// OpenGL's rectangle (bottom-left origin) in the frame, clipped to it.
static void GLRect(const GLint *r, VkRect2D *out)
{
    int x0 = r[0], x1 = r[0] + r[2];
    int y0 = pass_h - (r[1] + r[3]), y1 = pass_h - r[1];

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > pass_w) x1 = pass_w;
    if (y1 > pass_h) y1 = pass_h;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    out->offset.x = x0;
    out->offset.y = y0;
    out->extent.width = x1 - x0;
    out->extent.height = y1 - y0;
}

static void I_GL_APIENTRY vk_Clear(GLbitfield mask)
{
    VkClearAttachment att[2];
    VkClearRect rect;
    uint32_t n = 0;

    if (!BeginPass())
    {
        return;
    }
    if (mask & GL_COLOR_BUFFER_BIT)
    {
        att[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        att[n].colorAttachment = 0;
        memcpy(att[n].clearValue.color.float32, st_clear_color, sizeof(float) * 4);
        n++;
    }
    if ((mask & GL_DEPTH_BUFFER_BIT) && st_depth_write)
    {
        att[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        att[n].colorAttachment = 0;
        att[n].clearValue.depthStencil.depth = 1.0f;
        att[n].clearValue.depthStencil.stencil = 0;
        n++;
    }
    if (n == 0)
    {
        return;
    }
    if (st_scissor_test)
    {
        GLRect(st_scissor, &rect.rect);
    }
    else
    {
        rect.rect.offset.x = 0;
        rect.rect.offset.y = 0;
        rect.rect.extent.width = pass_w;
        rect.rect.extent.height = pass_h;
    }
    if (rect.rect.extent.width == 0 || rect.rect.extent.height == 0)
    {
        return;
    }
    rect.baseArrayLayer = 0;
    rect.layerCount = 1;
    ivk.vkCmdClearAttachments(Cmd(), n, att, 1, &rect);
}

// --- drawing -----------------------------------------------------------------

static VkBlendFactor BlendFactor(GLenum f)
{
    switch (f)
    {
        case 0: return VK_BLEND_FACTOR_ZERO;
        case GL_ONE: return VK_BLEND_FACTOR_ONE;
        case GL_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
        case GL_ONE_MINUS_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 0x0300: return VK_BLEND_FACTOR_SRC_COLOR;
        case 0x0301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA;
        case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 0x0306: return VK_BLEND_FACTOR_DST_COLOR;
        case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

static VkCompareOp CompareOp(GLenum f)
{
    switch (f)
    {
        case 0x0200: return VK_COMPARE_OP_NEVER;
        case 0x0201: return VK_COMPARE_OP_LESS;
        case 0x0202: return VK_COMPARE_OP_EQUAL;
        case GL_LEQUAL: return VK_COMPARE_OP_LESS_OR_EQUAL;
        case 0x0204: return VK_COMPARE_OP_GREATER;
        case 0x0205: return VK_COMPARE_OP_NOT_EQUAL;
        case 0x0206: return VK_COMPARE_OP_GREATER_OR_EQUAL;
        default: return VK_COMPARE_OP_ALWAYS;
    }
}

static VkFormat AttribFormat(GLint size, GLenum type)
{
    if (type == GL_FLOAT)
    {
        switch (size)
        {
            case 1: return VK_FORMAT_R32_SFLOAT;
            case 2: return VK_FORMAT_R32G32_SFLOAT;
            case 3: return VK_FORMAT_R32G32B32_SFLOAT;
            default: return VK_FORMAT_R32G32B32A32_SFLOAT;
        }
    }
    return VK_FORMAT_R8G8B8A8_UNORM;
}

static VkPipeline MakePipeline(const pipekey_t *key)
{
    vkprog_t *prog = Program(key->program);
    VkPipelineShaderStageCreateInfo stages[2];
    VkVertexInputBindingDescription vb[MAX_ATTRIBS];
    VkVertexInputAttributeDescription va[MAX_ATTRIBS];
    VkPipelineVertexInputStateCreateInfo vin;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                                          VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn;
    VkGraphicsPipelineCreateInfo ci;
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t n = 0;
    int i;

    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = prog->vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = prog->fs;
    stages[1].pName = "main";

    for (i = 0; i < MAX_ATTRIBS; i++)
    {
        if (key->attribs[i].location < 0)
        {
            continue;
        }
        vb[n].binding = n;
        vb[n].stride = key->attribs[i].stride;
        vb[n].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        va[n].location = key->attribs[i].location;
        va[n].binding = n;
        va[n].format = AttribFormat(key->attribs[i].size, key->attribs[i].type);
        va[n].offset = 0;
        n++;
    }
    memset(&vin, 0, sizeof(vin));
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = n;
    vin.pVertexBindingDescriptions = vb;
    vin.vertexAttributeDescriptionCount = n;
    vin.pVertexAttributeDescriptions = va;

    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = key->topology;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = key->depth_test;
    ds.depthWriteEnable = key->depth_test && key->depth_write;
    ds.depthCompareOp = CompareOp(key->depth_func);
    memset(&cba, 0, sizeof(cba));
    cba.blendEnable = key->blend;
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = BlendFactor(key->blend_src);
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = BlendFactor(key->blend_dst);
    cba.colorBlendOp = cba.alphaBlendOp =
        key->blend_eq == GL_FUNC_REVERSE_SUBTRACT ? VK_BLEND_OP_REVERSE_SUBTRACT
        : key->blend_eq == 0x800A ? VK_BLEND_OP_SUBTRACT : VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                       | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    memset(&dyn, 0, sizeof(dyn));
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dyn_states;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vin;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dyn;
    ci.layout = pipeline_layout;
    ci.renderPass = render_pass;
    if (ivk.vkCreateGraphicsPipelines(ivk.device, VK_NULL_HANDLE, 1, &ci, NULL,
                                      &pipeline) != VK_SUCCESS)
    {
        fprintf(stderr, "I_VKGL: a pipeline could not be made\n");
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

static VkPipeline GetPipeline(const pipekey_t *key)
{
    int i;

    for (i = 0; i < num_pipelines; i++)
    {
        if (!memcmp(&pipelines[i].key, key, sizeof(*key)))
        {
            return pipelines[i].pipeline;
        }
    }
    if (num_pipelines == max_pipelines)
    {
        max_pipelines = max_pipelines ? max_pipelines * 2 : 32;
        pipelines = realloc(pipelines, max_pipelines * sizeof(*pipelines));
    }
    pipelines[num_pipelines].key = *key;
    pipelines[num_pipelines].pipeline = MakePipeline(key);
    return pipelines[num_pipelines++].pipeline;
}

static VkSampler GetSampler(vktex_t *t)
{
    VkSamplerCreateInfo ci;
    VkSampler s;
    float aniso = ivk.anisotropy ? t->anisotropy : 1.0f;
    int i;

    if (t->sampler != VK_NULL_HANDLE)
    {
        return t->sampler;
    }
    if (aniso > ivk.props.limits.maxSamplerAnisotropy)
    {
        aniso = ivk.props.limits.maxSamplerAnisotropy;
    }
    for (i = 0; i < num_samplers; i++)
    {
        samplerkey_t *k = &samplers[i];

        if (k->min_filter == t->min_filter && k->mag_filter == t->mag_filter
         && k->wrap_s == t->wrap_s && k->wrap_t == t->wrap_t
         && k->anisotropy == aniso)
        {
            t->sampler = k->sampler;
            return k->sampler;
        }
    }
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = t->mag_filter == GL_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    switch (t->min_filter)
    {
        case GL_LINEAR:
        case GL_LINEAR_MIPMAP_NEAREST:
        case GL_LINEAR_MIPMAP_LINEAR:
            ci.minFilter = VK_FILTER_LINEAR;
            break;
        default:
            ci.minFilter = VK_FILTER_NEAREST;
            break;
    }
    ci.mipmapMode = t->min_filter == GL_NEAREST_MIPMAP_LINEAR
                 || t->min_filter == GL_LINEAR_MIPMAP_LINEAR
                    ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    // without mipmaps OpenGL samples only the first level
    ci.maxLod = t->min_filter == GL_NEAREST || t->min_filter == GL_LINEAR
                ? 0.25f : VK_LOD_CLAMP_NONE;
    ci.addressModeU = t->wrap_s == GL_REPEAT ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                             : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.addressModeV = t->wrap_t == GL_REPEAT ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                             : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.anisotropyEnable = aniso > 1.0f;
    ci.maxAnisotropy = aniso > 1.0f ? aniso : 1.0f;
    if (ivk.vkCreateSampler(ivk.device, &ci, NULL, &s) != VK_SUCCESS)
    {
        return VK_NULL_HANDLE;
    }
    samplers = realloc(samplers, (num_samplers + 1) * sizeof(*samplers));
    samplers[num_samplers].min_filter = t->min_filter;
    samplers[num_samplers].mag_filter = t->mag_filter;
    samplers[num_samplers].wrap_s = t->wrap_s;
    samplers[num_samplers].wrap_t = t->wrap_t;
    samplers[num_samplers].anisotropy = aniso;
    samplers[num_samplers].sampler = s;
    num_samplers++;
    t->sampler = s;
    return s;
}

static void I_GL_APIENTRY vk_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
    vkprog_t *prog = Program(current_program);
    vkvao_t *vao = bound_vao > 0 && (int) bound_vao < num_vaos
                   ? &vaos[bound_vao] : NULL;
    VkCommandBuffer cmd;
    pipekey_t key;
    VkPipeline pipeline;
    VkViewport viewport;
    VkRect2D scissor;
    VkDescriptorImageInfo images[MAX_SAMPLERS];
    VkBuffer vbufs[MAX_ATTRIBS];
    VkDeviceSize voffsets[MAX_ATTRIBS];
    uint32_t nbufs = 0, dyn_offset;
    int i;

    if (prog == NULL || count <= 0)
    {
        return;
    }
    memset(images, 0, sizeof(images));

    // the textures (layout changes end the render pass, so first)
    for (i = 0; i < MAX_SAMPLERS; i++)
    {
        int unit = prog->sampler_unit[i + 1];
        vktex_t *t = unit >= 0 && unit < MAX_UNITS ? Texture(bound_units[unit]) : NULL;

        if (t == NULL || t->image == VK_NULL_HANDLE)
        {
            t = &dummy;
        }
        if (t->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        {
            Transition(t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        images[i].sampler = GetSampler(t);
        images[i].imageView = t->view;
        images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    if (!BeginPass())
    {
        return;
    }
    cmd = Cmd();

    // the pipeline
    memset(&key, 0, sizeof(key));
    key.program = current_program;
    key.topology = mode == GL_TRIANGLE_STRIP ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                             : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    key.blend = st_blend;
    if (st_blend)
    {
        key.blend_src = st_blend_src;
        key.blend_dst = st_blend_dst;
        key.blend_eq = st_blend_eq;
    }
    key.depth_test = st_depth_test;
    if (st_depth_test)
    {
        key.depth_write = st_depth_write;
        key.depth_func = st_depth_func;
    }
    for (i = 0; i < MAX_ATTRIBS; i++)
    {
        const int loc = prog->attrib_location[i];
        vkattrib_t *a = vao != NULL ? &vao->attribs[i] : NULL;
        vkbuf_t *b;

        key.attribs[i].location = -1;
        if (loc < 0 || a == NULL || !a->enabled
         || (b = Buffer(a->buffer)) == NULL)
        {
            continue;
        }
        // the buffer's latest contents, in the ring
        if (b->dirty || b->gpu_serial != ring_serial)
        {
            byte *dst;
            size_t size = b->valid ? b->valid : b->size;

            if (!RingAlloc(size + 16, 16, &b->gpu, &b->gpu_offset, &dst))
            {
                return;
            }
            memcpy(dst, b->data, size);
            b->dirty = false;
            b->gpu_serial = ring_serial;
        }
        key.attribs[i].location = loc;
        key.attribs[i].size = a->size;
        key.attribs[i].type = a->type;
        key.attribs[i].normalized = a->normalized;
        key.attribs[i].stride = a->stride;
        vbufs[nbufs] = b->gpu;
        voffsets[nbufs] = b->gpu_offset + a->offset;
        nbufs++;
    }
    pipeline = GetPipeline(&key);
    if (pipeline == VK_NULL_HANDLE)
    {
        return;
    }
    if (pipeline != bound_pipeline)
    {
        ivk.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        bound_pipeline = pipeline;
    }

    // the uniforms
    if (prog->dirty || prog->gpu_serial != ring_serial)
    {
        byte *dst;

        if (!RingAlloc(prog->block_size, ubo_align, &prog->gpu,
                       &prog->gpu_offset, &dst))
        {
            return;
        }
        memcpy(dst, prog->block, prog->block_size);
        prog->dirty = false;
        prog->gpu_serial = ring_serial;
    }

    // the descriptor set: the uniform block's buffer and the textures
    if (bound_set == VK_NULL_HANDLE || bound_set_program != current_program
     || bound_set_ubo != prog->gpu
     || memcmp(bound_set_images, images, sizeof(images)))
    {
        VkWriteDescriptorSet w[1 + MAX_SAMPLERS];
        VkDescriptorBufferInfo ub;
        VkDescriptorSet set = NewSet();

        if (set == VK_NULL_HANDLE)
        {
            return;
        }
        ub.buffer = prog->gpu;
        ub.offset = 0;
        ub.range = prog->block_size;
        memset(w, 0, sizeof(w));
        w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = set;
        w[0].dstBinding = 0;
        w[0].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        w[0].pBufferInfo = &ub;
        for (i = 0; i < MAX_SAMPLERS; i++)
        {
            w[1 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[1 + i].dstSet = set;
            w[1 + i].dstBinding = 1 + i;
            w[1 + i].descriptorCount = 1;
            w[1 + i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[1 + i].pImageInfo = &images[i];
        }
        ivk.vkUpdateDescriptorSets(ivk.device, 1 + MAX_SAMPLERS, w, 0, NULL);
        bound_set = set;
        bound_set_program = current_program;
        bound_set_ubo = prog->gpu;
        memcpy(bound_set_images, images, sizeof(images));
    }
    dyn_offset = (uint32_t) prog->gpu_offset;
    ivk.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                pipeline_layout, 0, 1, &bound_set, 1, &dyn_offset);

    // OpenGL's viewport, flipped: the frame's first row is OpenGL's top
    viewport.x = (float) st_viewport[0];
    viewport.y = (float) (pass_h - st_viewport[1]);
    viewport.width = (float) st_viewport[2];
    viewport.height = (float) -st_viewport[3];
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    ivk.vkCmdSetViewport(cmd, 0, 1, &viewport);
    if (st_scissor_test)
    {
        GLRect(st_scissor, &scissor);
    }
    else
    {
        scissor.offset.x = 0;
        scissor.offset.y = 0;
        scissor.extent.width = pass_w;
        scissor.extent.height = pass_h;
    }
    ivk.vkCmdSetScissor(cmd, 0, 1, &scissor);
    if (bound_push_height != (float) pass_h)
    {
        bound_push_height = (float) pass_h;
        ivk.vkCmdPushConstants(cmd, pipeline_layout,
                               VK_SHADER_STAGE_VERTEX_BIT
                               | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(float), &bound_push_height);
    }
    if (nbufs > 0)
    {
        ivk.vkCmdBindVertexBuffers(cmd, 0, nbufs, vbufs, voffsets);
    }
    ivk.vkCmdDraw(cmd, count, 1, first, 0);
}

static void I_GL_APIENTRY vk_Finish(void)
{
    Flush();
}

// Fences: the frames already wait for the GPU (two in flight).
static i_gl_sync_t I_GL_APIENTRY vk_FenceSync(GLenum condition, GLbitfield flags)
{
    (void) condition; (void) flags;
    return NULL;
}

static GLenum I_GL_APIENTRY vk_ClientWaitSync(i_gl_sync_t sync, GLbitfield flags,
                                              unsigned long long timeout)
{
    (void) sync; (void) flags; (void) timeout;
    return 0x911A;  // GL_ALREADY_SIGNALED
}

static void I_GL_APIENTRY vk_DeleteSync(i_gl_sync_t sync)
{
    (void) sync;
}

static void I_GL_APIENTRY vk_BlitFramebuffer(GLint sx0, GLint sy0, GLint sx1,
                                             GLint sy1, GLint dx0, GLint dy0,
                                             GLint dx1, GLint dy1,
                                             GLbitfield mask, GLenum filter)
{
    // the frame goes to the window through I_VKGL_SwapBuffers
    (void) sx0; (void) sy0; (void) sx1; (void) sy1; (void) dx0; (void) dy0;
    (void) dx1; (void) dy1; (void) mask; (void) filter;
}

// Read the read framebuffer's colour back, rows bottom-up as OpenGL does.
static void I_GL_APIENTRY vk_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h,
                                        GLenum fmt, GLenum type, void *data)
{
    vkfbo_t *f = Fbo(read_fbo);
    vktex_t *c = f != NULL ? Renderbuffer(f->color) : NULL;
    VkBuffer buf;
    VkDeviceMemory mem;
    byte *ptr;
    VkBufferImageCopy copy;
    const int out_bpp = fmt == GL_RGB ? 3 : 4;
    size_t pitch;
    int row, i;

    (void) type;
    if (c == NULL || c->image == VK_NULL_HANDLE || w <= 0 || h <= 0)
    {
        return;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + w > c->w) w = c->w - x;
    if (y + h > c->h) h = c->h - y;
    if (w <= 0 || h <= 0
     || !HostBuffer((VkDeviceSize) w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    &buf, &mem, &ptr))
    {
        return;
    }
    Transition(c, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    memset(&copy, 0, sizeof(copy));
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageOffset.x = x;
    copy.imageOffset.y = c->h - (y + h);
    copy.imageExtent.width = w;
    copy.imageExtent.height = h;
    copy.imageExtent.depth = 1;
    ivk.vkCmdCopyImageToBuffer(Cmd(), c->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               buf, 1, &copy);
    Flush();

    pitch = ((size_t) w * out_bpp + pack_alignment - 1) / pack_alignment
            * pack_alignment;
    for (row = 0; row < h; row++)
    {
        const byte *s = ptr + (size_t) (h - 1 - row) * w * 4;
        byte *d = (byte *) data + row * pitch;

        for (i = 0; i < w; i++)
        {
            memcpy(d + i * out_bpp, s + i * 4, out_bpp);
        }
    }
    ivk.vkDestroyBuffer(ivk.device, buf, NULL);
    ivk.vkFreeMemory(ivk.device, mem, NULL);
}

// --- set-up ------------------------------------------------------------------

static VkFormat PickDepthFormat(void)
{
    static const VkFormat formats[] = {VK_FORMAT_D32_SFLOAT,
                                       VK_FORMAT_X8_D24_UNORM_PACK32,
                                       VK_FORMAT_D24_UNORM_S8_UINT,
                                       VK_FORMAT_D16_UNORM};
    unsigned int i;

    for (i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
    {
        VkFormatProperties p;

        ivk.vkGetPhysicalDeviceFormatProperties(ivk.gpu, formats[i], &p);
        if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
        {
            return formats[i];
        }
    }
    return VK_FORMAT_D16_UNORM;
}

static boolean CreateObjects(void)
{
    VkAttachmentDescription att[2];
    VkAttachmentReference color_ref, depth_ref;
    VkSubpassDescription sub;
    VkSubpassDependency dep;
    VkRenderPassCreateInfo rpci;
    VkDescriptorSetLayoutBinding b[1 + MAX_SAMPLERS];
    VkDescriptorSetLayoutCreateInfo lci;
    VkPushConstantRange pc;
    VkPipelineLayoutCreateInfo plci;
    VkCommandPoolCreateInfo cpci;
    int i;

    depth_format = PickDepthFormat();
    ubo_align = ivk.props.limits.minUniformBufferOffsetAlignment;
    if (ubo_align < 16)
    {
        ubo_align = 16;
    }

    // the frame: colour and depth, kept between passes
    memset(att, 0, sizeof(att));
    att[0].format = VK_FORMAT_R8G8B8A8_UNORM;
    att[0].samples = VK_SAMPLE_COUNT_1_BIT;
    att[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att[1] = att[0];
    att[1].format = depth_format;
    att[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    color_ref.attachment = 0;
    color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    depth_ref.attachment = 1;
    depth_ref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    memset(&sub, 0, sizeof(sub));
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &color_ref;
    sub.pDepthStencilAttachment = &depth_ref;
    // what came before (clears, earlier passes) is done before drawing
    memset(&dep, 0, sizeof(dep));
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT
                      | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                      | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    memset(&rpci, 0, sizeof(rpci));
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 2;
    rpci.pAttachments = att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    if (ivk.vkCreateRenderPass(ivk.device, &rpci, NULL, &render_pass) != VK_SUCCESS)
    {
        return false;
    }

    // set 0: the uniform block, then the samplers
    memset(b, 0, sizeof(b));
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    for (i = 1; i <= MAX_SAMPLERS; i++)
    {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    memset(&lci, 0, sizeof(lci));
    lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    lci.bindingCount = 1 + MAX_SAMPLERS;
    lci.pBindings = b;
    if (ivk.vkCreateDescriptorSetLayout(ivk.device, &lci, NULL, &set_layout)
        != VK_SUCCESS)
    {
        return false;
    }
    pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = 16;
    memset(&plci, 0, sizeof(plci));
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &set_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pc;
    if (ivk.vkCreatePipelineLayout(ivk.device, &plci, NULL, &pipeline_layout)
        != VK_SUCCESS)
    {
        return false;
    }

    memset(&cpci, 0, sizeof(cpci));
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = ivk.queue_family;
    if (ivk.vkCreateCommandPool(ivk.device, &cpci, NULL, &command_pool) != VK_SUCCESS)
    {
        return false;
    }
    for (i = 0; i < I_VK_FRAMES; i++)
    {
        VkCommandBufferAllocateInfo cai;
        VkFenceCreateInfo fci;

        memset(&frames[i], 0, sizeof(frames[i]));
        memset(&cai, 0, sizeof(cai));
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = command_pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        memset(&fci, 0, sizeof(fci));
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (ivk.vkAllocateCommandBuffers(ivk.device, &cai, &frames[i].cmd) != VK_SUCCESS
         || ivk.vkCreateFence(ivk.device, &fci, NULL, &frames[i].fence) != VK_SUCCESS)
        {
            return false;
        }
    }
    cur_frame = 0;
    recording = false;

    // a black texture for units with nothing bound
    InitTexture(&dummy);
    dummy.min_filter = GL_NEAREST;
    dummy.mag_filter = GL_NEAREST;
    if (!MakeImage(&dummy, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, 1,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT))
    {
        return false;
    }
    dummy.bpp = 4;
    ClearImage(&dummy);
    Transition(&dummy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

static void InstallFunctions(void)
{
#define VKGL_SET(name) qgl##name = vk_##name;
    VKGL_SET(GetString) VKGL_SET(GetError) VKGL_SET(Viewport)
    VKGL_SET(Scissor) VKGL_SET(Enable) VKGL_SET(Disable) VKGL_SET(Clear)
    VKGL_SET(ClearColor) VKGL_SET(BlendFunc) VKGL_SET(BlendEquation)
    VKGL_SET(DepthFunc) VKGL_SET(DepthMask) VKGL_SET(GenTextures)
    VKGL_SET(DeleteTextures) VKGL_SET(BindTexture) VKGL_SET(ActiveTexture)
    VKGL_SET(TexImage2D) VKGL_SET(TexSubImage2D) VKGL_SET(TexParameteri)
    VKGL_SET(PixelStorei) VKGL_SET(TexParameterf) VKGL_SET(GenerateMipmap)
    VKGL_SET(GetFloatv) VKGL_SET(ColorMask) VKGL_SET(CreateShader)
    VKGL_SET(ShaderSource) VKGL_SET(CompileShader) VKGL_SET(GetShaderiv)
    VKGL_SET(GetShaderInfoLog) VKGL_SET(DeleteShader) VKGL_SET(CreateProgram)
    VKGL_SET(AttachShader) VKGL_SET(BindAttribLocation) VKGL_SET(LinkProgram)
    VKGL_SET(GetProgramiv) VKGL_SET(GetProgramInfoLog) VKGL_SET(UseProgram)
    VKGL_SET(GetUniformLocation) VKGL_SET(Uniform1i) VKGL_SET(Uniform1f)
    VKGL_SET(Uniform2f) VKGL_SET(Uniform3f) VKGL_SET(Uniform1fv)
    VKGL_SET(Uniform4f) VKGL_SET(GenVertexArrays) VKGL_SET(BindVertexArray)
    VKGL_SET(GenBuffers) VKGL_SET(BindBuffer) VKGL_SET(BufferData)
    VKGL_SET(BufferSubData) VKGL_SET(VertexAttribPointer)
    VKGL_SET(EnableVertexAttribArray) VKGL_SET(DrawArrays) VKGL_SET(Finish)
    VKGL_SET(FenceSync) VKGL_SET(ClientWaitSync) VKGL_SET(DeleteSync)
    VKGL_SET(GenFramebuffers) VKGL_SET(DeleteFramebuffers)
    VKGL_SET(BindFramebuffer) VKGL_SET(FramebufferRenderbuffer)
    VKGL_SET(CheckFramebufferStatus) VKGL_SET(BlitFramebuffer)
    VKGL_SET(GenRenderbuffers) VKGL_SET(DeleteRenderbuffers)
    VKGL_SET(BindRenderbuffer) VKGL_SET(RenderbufferStorage)
    VKGL_SET(ReadPixels)
#undef VKGL_SET
}

// --- the public side ---------------------------------------------------------

boolean I_VKGL_Init(void)
{
    if (ivk.device == VK_NULL_HANDLE)
    {
        return false;
    }
    if (!CreateObjects())
    {
        I_VKGL_Shutdown();
        return false;
    }
    M_snprintf(renderer_string, sizeof(renderer_string), "%s",
               I_VK_RendererName());
    InstallFunctions();
    gl_error = 0;
    vkgl_active = true;
    return true;
}

boolean I_VKGL_Active(void)
{
    return vkgl_active;
}

GLuint I_VKGL_Program(const char *vs, const char *fs, const char **attribs,
                      int numattribs)
{
    unsigned long long h = 0xcbf29ce484222325ull;
    const unsigned char *p;
    const vkgl_shader_t *sh = NULL;
    vkprog_t *prog;
    VkShaderModuleCreateInfo ci;
    GLuint name;
    unsigned int i;
    int k;

    // the hash tools/gen-vkgl-shaders.py uses: FNV-1a of vs, NUL, fs
    for (p = (const unsigned char *) vs; *p; p++)
    {
        h = (h ^ *p) * 0x100000001b3ull;
    }
    h = (h ^ 0) * 0x100000001b3ull;
    for (p = (const unsigned char *) fs; *p; p++)
    {
        h = (h ^ *p) * 0x100000001b3ull;
    }
    for (i = 0; i < NUM_SHADERS; i++)
    {
        if (vkgl_shaders[i].hash == h)
        {
            sh = &vkgl_shaders[i];
        }
    }
    if (sh == NULL)
    {
        fprintf(stderr, "I_VKGL: no SPIR-V for shader %016llx; run "
                "tools/gen-vkgl-shaders.py\n", h);
        return 0;
    }

    for (name = 1; (int) name < num_programs; name++)
    {
        if (!programs[name].used)
        {
            break;
        }
    }
    if ((int) name >= num_programs)
    {
        int old = num_programs;

        num_programs = num_programs ? num_programs * 2 : 16;
        programs = realloc(programs, num_programs * sizeof(*programs));
        memset(programs + old, 0, (num_programs - old) * sizeof(*programs));
        if (name == 0)
        {
            name = 1;
        }
    }
    prog = &programs[name];
    memset(prog, 0, sizeof(*prog));
    prog->used = true;
    prog->shader = sh;
    prog->block_size = (sh->block_size + 15) & ~15;
    if (prog->block_size == 0)
    {
        prog->block_size = 16;
    }
    prog->block = calloc(1, prog->block_size);
    prog->dirty = true;
    // samplers start on unit 0, as in OpenGL
    for (k = 0; k <= MAX_SAMPLERS; k++)
    {
        prog->sampler_unit[k] = 0;
    }
    for (k = 0; k < MAX_ATTRIBS; k++)
    {
        int a;

        prog->attrib_location[k] = -1;
        if (k >= numattribs)
        {
            continue;
        }
        for (a = 0; sh->attribs[a].name != NULL; a++)
        {
            if (!strcmp(sh->attribs[a].name, attribs[k]))
            {
                prog->attrib_location[k] = sh->attribs[a].location;
            }
        }
    }

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = sh->vs_size;
    ci.pCode = sh->vs;
    if (ivk.vkCreateShaderModule(ivk.device, &ci, NULL, &prog->vs) != VK_SUCCESS)
    {
        prog->used = false;
        return 0;
    }
    ci.codeSize = sh->fs_size;
    ci.pCode = sh->fs;
    if (ivk.vkCreateShaderModule(ivk.device, &ci, NULL, &prog->fs) != VK_SUCCESS)
    {
        ivk.vkDestroyShaderModule(ivk.device, prog->vs, NULL);
        prog->used = false;
        return 0;
    }
    return name;
}

void I_VKGL_SwapBuffers(GLuint fbo)
{
    vkfbo_t *f = Fbo(fbo);
    vktex_t *c = f != NULL ? Renderbuffer(f->color) : NULL;
    frame_t *fr;

    if (!vkgl_active || c == NULL || c->image == VK_NULL_HANDLE)
    {
        return;
    }
    BeginRecording();
    EndPass();
    Transition(c, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    fr = &frames[cur_frame];
    I_VK_PresentImage(fr->cmd, c->view, fr->fence);
    recording = false;
    cur_frame = (cur_frame + 1) % I_VK_FRAMES;
    // Wait for the frame before this one now, at the end of the frame,
    // not when the next one first draws: the game then reads the clock
    // for its next frame at an even point, which keeps the motion smooth
    // where the driver cannot pace presents itself.
    ivk.vkWaitForFences(ivk.device, 1, &frames[cur_frame].fence, VK_TRUE,
                        UINT64_MAX);
}

void I_VKGL_Shutdown(void)
{
    int i, k;

    if (ivk.device == VK_NULL_HANDLE)
    {
        return;
    }
    if (recording)
    {
        EndPass();
        ivk.vkEndCommandBuffer(frames[cur_frame].cmd);
        recording = false;
    }
    ivk.vkDeviceWaitIdle(ivk.device);
    shutting_down = true;
    for (i = 0; i < num_textures; i++)
    {
        if (textures[i].used)
        {
            FreeImage(&textures[i]);
        }
    }
    for (i = 0; i < num_renderbuffers; i++)
    {
        if (renderbuffers[i].used)
        {
            FreeImage(&renderbuffers[i]);
        }
    }
    for (i = 0; i < num_fbos; i++)
    {
        if (fbos[i].used)
        {
            FreeFbo(&fbos[i]);
        }
    }
    FreeImage(&dummy);
    for (i = 0; i < I_VK_FRAMES; i++)
    {
        frame_t *f = &frames[i];

        EmptyGarbage(f);
        for (k = 0; k < f->num_chunks; k++)
        {
            ivk.vkDestroyBuffer(ivk.device, f->chunks[k].buffer, NULL);
            ivk.vkFreeMemory(ivk.device, f->chunks[k].memory, NULL);
        }
        for (k = 0; k < f->num_pools; k++)
        {
            ivk.vkDestroyDescriptorPool(ivk.device, f->pools[k], NULL);
        }
        if (f->fence)
        {
            ivk.vkDestroyFence(ivk.device, f->fence, NULL);
        }
        free(f->chunks);
        free(f->pools);
        free(f->garbage);
        memset(f, 0, sizeof(*f));
    }
    for (i = 0; i < num_programs; i++)
    {
        if (programs[i].used)
        {
            ivk.vkDestroyShaderModule(ivk.device, programs[i].vs, NULL);
            ivk.vkDestroyShaderModule(ivk.device, programs[i].fs, NULL);
            free(programs[i].block);
        }
    }
    for (i = 0; i < num_buffers; i++)
    {
        if (buffers[i].used)
        {
            free(buffers[i].data);
        }
    }
    for (i = 0; i < num_pipelines; i++)
    {
        if (pipelines[i].pipeline)
        {
            ivk.vkDestroyPipeline(ivk.device, pipelines[i].pipeline, NULL);
        }
    }
    for (i = 0; i < num_samplers; i++)
    {
        ivk.vkDestroySampler(ivk.device, samplers[i].sampler, NULL);
    }
    if (command_pool) ivk.vkDestroyCommandPool(ivk.device, command_pool, NULL);
    if (pipeline_layout) ivk.vkDestroyPipelineLayout(ivk.device, pipeline_layout, NULL);
    if (set_layout) ivk.vkDestroyDescriptorSetLayout(ivk.device, set_layout, NULL);
    if (render_pass) ivk.vkDestroyRenderPass(ivk.device, render_pass, NULL);
    command_pool = VK_NULL_HANDLE;
    pipeline_layout = VK_NULL_HANDLE;
    set_layout = VK_NULL_HANDLE;
    render_pass = VK_NULL_HANDLE;
    free(textures); textures = NULL; num_textures = 0;
    free(renderbuffers); renderbuffers = NULL; num_renderbuffers = 0;
    free(buffers); buffers = NULL; num_buffers = 0;
    free(vaos); vaos = NULL; num_vaos = 0;
    free(fbos); fbos = NULL; num_fbos = 0;
    free(programs); programs = NULL; num_programs = 0;
    free(pipelines); pipelines = NULL; num_pipelines = max_pipelines = 0;
    free(samplers); samplers = NULL; num_samplers = 0;
    memset(&dummy, 0, sizeof(dummy));
    vkgl_active = false;
    shutting_down = false;
}
