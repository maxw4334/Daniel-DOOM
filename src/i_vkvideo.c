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
//  [Daniel DOOM] Vulkan presenter.
//
//  Each frame the game's 8-bit buffer and its palette are copied to the
//  GPU and drawn into the swapchain by one fragment shader
//  (vkshaders/present.frag), which also encodes for the display: SDR as
//  it is; HDR10 (PQ, BT.2020) or scRGB (linear, BT.709), with the
//  palette's white at the paper-white level the player sets.
//
//  The Vulkan functions come from SDL's loader (SDL_Vulkan_*), so nothing
//  links against Vulkan: where there is no driver, the game falls back to
//  the other presenters.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#include "SDL_vulkan.h"

#include "doomtype.h"
#include "i_vkvideo.h"
#include "i_vkinternal.h"
#include "i_touch.h"
#include "m_misc.h"

#include "i_vkshaders.h"

int vid_vulkan = 1;
int vid_hdr = 0;
int vid_hdr_paperwhite = 200;
int vid_hdr_peak = 1000;
int vid_saturation = 100;
int vid_hdr_black = 0;          // tenths of a nit at black (HDR)
int vid_hud_brightness = 100;   // percent, the status bar's
int i_vk_calibration = 0;       // the HDR calibration page shown, 0 none
float i_vk_hud_top = 2.0f;      // the 8-bit buffer's status bar, 0..1
float i_vk_hud_top_window = 2.0f; // the same in the hardware frame

#define FRAMES I_VK_FRAMES  // frames the CPU may get ahead of the GPU
#define MAX_IMAGES 8        // swapchain images

#define DECLARE(name) static PFN_##name name;
VK_GLOBAL_FUNCS(DECLARE)
VK_INSTANCE_FUNCS(DECLARE)
VK_DEVICE_FUNCS(DECLARE)
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr_;
static PFN_vkSetHdrMetadataEXT vkSetHdrMetadataEXT_;
static PFN_vkWaitForPresentKHR vkWaitForPresentKHR_;

// [Daniel DOOM] frame pacing with vsync: each present has an id, and the
// next frame starts once the one before it is on the screen
static boolean have_present_wait;
static uint64_t present_id;         // the last one given
static uint64_t first_present_id;   // the first on this swapchain

// --- state -----------------------------------------------------------------

typedef struct
{
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    int w, h;
} vkimage_t;

typedef struct
{
    VkCommandBuffer cmd;
    VkFence done;
    VkSemaphore acquired;
    VkBuffer staging;
    VkDeviceMemory staging_mem;
    byte *staging_ptr;
    size_t staging_size;
    vkimage_t screen;       // the 8-bit buffer
    vkimage_t palette;      // 256 x 1 RGBA
    VkDescriptorSet set;
    boolean set_written;
    VkDescriptorSet blit_set;   // the hardware renderer's frame
    VkBuffer overlay;           // the touch controls' triangles
    VkDeviceMemory overlay_mem;
    byte *overlay_ptr;
    size_t overlay_size;
} vkframe_t;

i_vk_t ivk;

static SDL_Window *window;
static VkInstance instance;
static VkSurfaceKHR surface;
static VkPhysicalDevice gpu;
static VkDevice device;
static VkQueue queue;
static uint32_t queue_family;
static VkPhysicalDeviceMemoryProperties memprops;
static boolean have_colorspace_ext, have_hdr_metadata;

static VkSwapchainKHR swapchain;
static VkFormat swap_format;
static VkColorSpaceKHR swap_colorspace;
static VkExtent2D swap_extent;
static uint32_t num_images;
static VkImage images[MAX_IMAGES];
static VkImageView image_views[MAX_IMAGES];
static VkFramebuffer framebuffers[MAX_IMAGES];
static VkSemaphore rendered[MAX_IMAGES];
static VkRenderPass render_pass;
static VkFormat render_pass_format;

static VkDescriptorSetLayout set_layout;
static VkDescriptorPool descriptor_pool;
static VkPipelineLayout pipeline_layout;
static VkPipeline pipeline;
static VkPipeline blit_pipeline;   // the hardware renderer's frame
static VkPipeline overlay_pipeline; // the touch controls
static VkSampler sampler;
static VkSampler linear_sampler;
static VkCommandPool command_pool;
static vkframe_t frames[FRAMES];
static int frame_index;

static boolean active;
static boolean vsync_on;
static boolean rebuild_swapchain;
static int output_mode;     // 0 SDR, 1 HDR10, 2 scRGB (the shader's modes)
static boolean hdr_formats; // the surface offers an HDR format
static char device_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE + 16];
static char fail_reason[160];

typedef struct
{
    int32_t mode;
    float paper_white;
    float peak;
    float gamma;
    float saturation;
    float black;        // nits at black
    float hud;          // status bar brightness
    float hud_top;      // where the status bar starts, 0..1 (>1 none)
    int32_t calib;      // HDR calibration page, 0 none
} pushconst_t;

// [Daniel DOOM] black level, status bar brightness and calibration page
static void SetCommonParams(pushconst_t *pc, float hud_top)
{
    pc->black = vid_hdr_black / 10.0f;
    pc->hud = vid_hud_brightness / 100.0f;
    pc->hud_top = vid_hud_brightness == 100 ? 2.0f : hud_top;
    pc->calib = i_vk_calibration;
}

static boolean Fail(const char *why, VkResult r)
{
    M_snprintf(fail_reason, sizeof(fail_reason), "%s (VkResult %d)", why, (int) r);
    fprintf(stderr, "I_VK: %s\n", fail_reason);
    return false;
}

// --- set-up ----------------------------------------------------------------

static boolean HasExtension(const VkExtensionProperties *list, uint32_t n,
                            const char *name)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        if (!strcmp(list[i].extensionName, name))
        {
            return true;
        }
    }
    return false;
}

static boolean CreateInstance(void)
{
    const char *exts[16];
    unsigned int n = 0;
    VkExtensionProperties *avail;
    uint32_t navail = 0;
    VkApplicationInfo app;
    VkInstanceCreateInfo ci;
    VkResult r;

    vkGetInstanceProcAddr_ = (PFN_vkGetInstanceProcAddr)
                             SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (vkGetInstanceProcAddr_ == NULL)
    {
        M_StringCopy(fail_reason, "no Vulkan loader", sizeof(fail_reason));
        return false;
    }
#define LOAD_GLOBAL(name) \
    name = (PFN_##name) vkGetInstanceProcAddr_(NULL, #name); \
    if (name == NULL) { M_StringCopy(fail_reason, "missing " #name, sizeof(fail_reason)); return false; }
    VK_GLOBAL_FUNCS(LOAD_GLOBAL)

    if (!SDL_Vulkan_GetInstanceExtensions(window, &n, NULL) || n > 12
     || !SDL_Vulkan_GetInstanceExtensions(window, &n, exts))
    {
        M_StringCopy(fail_reason, "no Vulkan surface for this window",
                     sizeof(fail_reason));
        return false;
    }

    // HDR swapchain colour spaces
    vkEnumerateInstanceExtensionProperties(NULL, &navail, NULL);
    avail = calloc(navail + 1, sizeof(*avail));
    vkEnumerateInstanceExtensionProperties(NULL, &navail, avail);
    have_colorspace_ext = HasExtension(avail, navail,
                                       VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    if (have_colorspace_ext)
    {
        exts[n++] = VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
    }
    free(avail);

    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Daniel DOOM";
    app.pEngineName = "Daniel DOOM";
    app.apiVersion = VK_API_VERSION_1_1;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = n;
    ci.ppEnabledExtensionNames = exts;
    r = vkCreateInstance(&ci, NULL, &instance);
    if (r != VK_SUCCESS)
    {
        return Fail("vkCreateInstance failed", r);
    }

#define LOAD_INSTANCE(name) \
    name = (PFN_##name) vkGetInstanceProcAddr_(instance, #name); \
    if (name == NULL) { M_StringCopy(fail_reason, "missing " #name, sizeof(fail_reason)); return false; }
    VK_INSTANCE_FUNCS(LOAD_INSTANCE)

    if (!SDL_Vulkan_CreateSurface(window, (SDL_vulkanInstance) instance,
                                  (SDL_vulkanSurface *) &surface))
    {
        M_snprintf(fail_reason, sizeof(fail_reason), "no surface: %s",
                   SDL_GetError());
        return false;
    }
    return true;
}

// The first GPU that can draw to the window, preferring a discrete one.
static boolean PickDevice(void)
{
    VkPhysicalDevice list[16];
    uint32_t n = 16, i, best_score = 0;

    if (vkEnumeratePhysicalDevices(instance, &n, list) < 0 || n == 0)
    {
        M_StringCopy(fail_reason, "no Vulkan GPU", sizeof(fail_reason));
        return false;
    }
    gpu = VK_NULL_HANDLE;
    for (i = 0; i < n; i++)
    {
        VkPhysicalDeviceProperties props;
        VkQueueFamilyProperties fam[16];
        uint32_t nf = 16, f, score;

        vkGetPhysicalDeviceProperties(list[i], &props);
        vkGetPhysicalDeviceQueueFamilyProperties(list[i], &nf, fam);
        for (f = 0; f < nf; f++)
        {
            VkBool32 present = VK_FALSE;

            vkGetPhysicalDeviceSurfaceSupportKHR(list[i], f, surface, &present);
            if ((fam[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present)
            {
                break;
            }
        }
        if (f == nf)
        {
            continue;
        }
        score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
              : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
              : 1;
        if (score > best_score)
        {
            best_score = score;
            gpu = list[i];
            queue_family = f;
            M_StringCopy(device_name, props.deviceName, sizeof(device_name));
        }
    }
    if (gpu == VK_NULL_HANDLE)
    {
        M_StringCopy(fail_reason, "no Vulkan GPU can draw to the window",
                     sizeof(fail_reason));
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(gpu, &memprops);
    return true;
}

static boolean CreateDevice(void)
{
    const float priority = 1.0f;
    const char *exts[8];
    VkPhysicalDevicePresentIdFeaturesKHR pid_have, pid_want;
    VkPhysicalDevicePresentWaitFeaturesKHR pw_have, pw_want;
    PFN_vkGetPhysicalDeviceFeatures2 get_features2;
    uint32_t n = 0, navail = 0;
    VkExtensionProperties *avail;
    VkDeviceQueueCreateInfo qci;
    VkDeviceCreateInfo ci;
    VkPhysicalDeviceFeatures have, want;
    VkResult r;

    vkEnumerateDeviceExtensionProperties(gpu, NULL, &navail, NULL);
    avail = calloc(navail + 1, sizeof(*avail));
    vkEnumerateDeviceExtensionProperties(gpu, NULL, &navail, avail);
    exts[n++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    have_hdr_metadata = HasExtension(avail, navail,
                                     VK_EXT_HDR_METADATA_EXTENSION_NAME);
    if (have_hdr_metadata)
    {
        exts[n++] = VK_EXT_HDR_METADATA_EXTENSION_NAME;
    }
    // present_wait needs present_id; both, and their features, or neither
    have_present_wait = false;
    get_features2 = (PFN_vkGetPhysicalDeviceFeatures2)
                    vkGetInstanceProcAddr_(instance, "vkGetPhysicalDeviceFeatures2");
    if (get_features2 != NULL
     && HasExtension(avail, navail, VK_KHR_PRESENT_ID_EXTENSION_NAME)
     && HasExtension(avail, navail, VK_KHR_PRESENT_WAIT_EXTENSION_NAME))
    {
        VkPhysicalDeviceFeatures2 f2;

        memset(&pid_have, 0, sizeof(pid_have));
        pid_have.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
        memset(&pw_have, 0, sizeof(pw_have));
        pw_have.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
        pid_have.pNext = &pw_have;
        memset(&f2, 0, sizeof(f2));
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &pid_have;
        get_features2(gpu, &f2);
        if (pid_have.presentId && pw_have.presentWait)
        {
            have_present_wait = true;
            exts[n++] = VK_KHR_PRESENT_ID_EXTENSION_NAME;
            exts[n++] = VK_KHR_PRESENT_WAIT_EXTENSION_NAME;
        }
    }
    free(avail);

    memset(&qci, 0, sizeof(qci));
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    // the hardware renderer filters textures anisotropically where it can
    vkGetPhysicalDeviceFeatures(gpu, &have);
    memset(&want, 0, sizeof(want));
    want.samplerAnisotropy = have.samplerAnisotropy;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pEnabledFeatures = &want;
    if (have_present_wait)
    {
        memset(&pid_want, 0, sizeof(pid_want));
        pid_want.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
        pid_want.presentId = VK_TRUE;
        memset(&pw_want, 0, sizeof(pw_want));
        pw_want.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
        pw_want.presentWait = VK_TRUE;
        pid_want.pNext = &pw_want;
        ci.pNext = &pid_want;
    }
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qci;
    ci.enabledExtensionCount = n;
    ci.ppEnabledExtensionNames = exts;
    r = vkCreateDevice(gpu, &ci, NULL, &device);
    if (r != VK_SUCCESS)
    {
        return Fail("vkCreateDevice failed", r);
    }

#define LOAD_DEVICE(name) \
    name = (PFN_##name) vkGetDeviceProcAddr(device, #name); \
    if (name == NULL) { M_StringCopy(fail_reason, "missing " #name, sizeof(fail_reason)); return false; }
    VK_DEVICE_FUNCS(LOAD_DEVICE)
    vkSetHdrMetadataEXT_ = have_hdr_metadata
        ? (PFN_vkSetHdrMetadataEXT) vkGetDeviceProcAddr(device, "vkSetHdrMetadataEXT")
        : NULL;
    vkWaitForPresentKHR_ = have_present_wait
        ? (PFN_vkWaitForPresentKHR) vkGetDeviceProcAddr(device, "vkWaitForPresentKHR")
        : NULL;
    have_present_wait = vkWaitForPresentKHR_ != NULL;

    vkGetDeviceQueue(device, queue_family, 0, &queue);

    // what the hardware renderer's backend uses
#define COPY_FUNC(name) ivk.name = name;
    VK_INSTANCE_FUNCS(COPY_FUNC)
    VK_DEVICE_FUNCS(COPY_FUNC)
    ivk.instance = instance;
    ivk.gpu = gpu;
    ivk.device = device;
    ivk.queue = queue;
    ivk.queue_family = queue_family;
    ivk.memprops = memprops;
    vkGetPhysicalDeviceProperties(gpu, &ivk.props);
    ivk.anisotropy = want.samplerAnisotropy == VK_TRUE;
    return true;
}

static int MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    uint32_t i;

    for (i = 0; i < memprops.memoryTypeCount; i++)
    {
        if ((bits & (1u << i))
         && (memprops.memoryTypes[i].propertyFlags & want) == want)
        {
            return (int) i;
        }
    }
    return -1;
}

static boolean CreateImage(vkimage_t *img, int w, int h, VkFormat format)
{
    VkImageCreateInfo ci;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vci;
    int type;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = w;
    ci.extent.height = h;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(device, &ci, NULL, &img->image) != VK_SUCCESS)
    {
        return false;
    }
    vkGetImageMemoryRequirements(device, img->image, &req);
    type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type < 0)
    {
        type = MemoryType(req.memoryTypeBits, 0);
    }
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type < 0 || vkAllocateMemory(device, &ai, NULL, &img->memory) != VK_SUCCESS)
    {
        return false;
    }
    vkBindImageMemory(device, img->image, img->memory, 0);

    memset(&vci, 0, sizeof(vci));
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = img->image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = format;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device, &vci, NULL, &img->view) != VK_SUCCESS)
    {
        return false;
    }
    img->w = w;
    img->h = h;
    return true;
}

static void DestroyImage(vkimage_t *img)
{
    if (img->view)
    {
        vkDestroyImageView(device, img->view, NULL);
    }
    if (img->image)
    {
        vkDestroyImage(device, img->image, NULL);
    }
    if (img->memory)
    {
        vkFreeMemory(device, img->memory, NULL);
    }
    memset(img, 0, sizeof(*img));
}

static boolean CreateStaging(vkframe_t *f, size_t size)
{
    VkBufferCreateInfo ci;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    int type;

    if (f->staging)
    {
        vkDestroyBuffer(device, f->staging, NULL);
        vkFreeMemory(device, f->staging_mem, NULL);
        f->staging = VK_NULL_HANDLE;
    }
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.size = size;
    ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vkCreateBuffer(device, &ci, NULL, &f->staging) != VK_SUCCESS)
    {
        return false;
    }
    vkGetBufferMemoryRequirements(device, f->staging, &req);
    type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                        | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type < 0 || vkAllocateMemory(device, &ai, NULL, &f->staging_mem) != VK_SUCCESS)
    {
        return false;
    }
    vkBindBufferMemory(device, f->staging, f->staging_mem, 0);
    vkMapMemory(device, f->staging_mem, 0, size, 0, (void **) &f->staging_ptr);
    f->staging_size = size;
    return true;
}

static VkShaderModule Shader(const unsigned int *code, size_t size)
{
    VkShaderModuleCreateInfo ci;
    VkShaderModule m = VK_NULL_HANDLE;

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = size;
    ci.pCode = code;
    vkCreateShaderModule(device, &ci, NULL, &m);
    return m;
}

static boolean CreateRenderPass(VkFormat format)
{
    VkAttachmentDescription att;
    VkAttachmentReference ref;
    VkSubpassDescription sub;
    VkRenderPassCreateInfo ci;

    if (render_pass && render_pass_format == format)
    {
        return true;
    }
    if (render_pass)
    {
        vkDestroyRenderPass(device, render_pass, NULL);
        vkDestroyPipeline(device, pipeline, NULL);
        vkDestroyPipeline(device, blit_pipeline, NULL);
        if (overlay_pipeline) vkDestroyPipeline(device, overlay_pipeline, NULL);
        render_pass = VK_NULL_HANDLE;
        pipeline = VK_NULL_HANDLE;
        blit_pipeline = VK_NULL_HANDLE;
        overlay_pipeline = VK_NULL_HANDLE;
    }
    memset(&att, 0, sizeof(att));
    att.format = format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // the borders black
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    memset(&sub, 0, sizeof(sub));
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    ci.attachmentCount = 1;
    ci.pAttachments = &att;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    if (vkCreateRenderPass(device, &ci, NULL, &render_pass) != VK_SUCCESS)
    {
        return false;
    }
    render_pass_format = format;
    return true;
}

static boolean CreatePipelineWith(const unsigned int *frag, size_t frag_size,
                                  VkPipeline *out)
{
    VkShaderModule vs, fs;
    VkPipelineShaderStageCreateInfo stages[2];
    VkPipelineVertexInputStateCreateInfo vin;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                                          VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn;
    VkGraphicsPipelineCreateInfo ci;
    VkResult r;

    if (*out)
    {
        return true;
    }
    vs = Shader(vk_present_vert, sizeof(vk_present_vert));
    fs = Shader(frag, frag_size);
    if (!vs || !fs)
    {
        return false;
    }
    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";
    memset(&vin, 0, sizeof(vin));
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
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
    memset(&cba, 0, sizeof(cba));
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
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dyn;
    ci.layout = pipeline_layout;
    ci.renderPass = render_pass;
    r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, NULL, out);
    vkDestroyShaderModule(device, vs, NULL);
    vkDestroyShaderModule(device, fs, NULL);
    return r == VK_SUCCESS;
}

// [Daniel DOOM] The touch controls: coloured triangles blended over the
// frame.
static boolean CreateOverlayPipeline(void)
{
    VkShaderModule vs, fs;
    VkPipelineShaderStageCreateInfo stages[2];
    VkVertexInputBindingDescription vb;
    VkVertexInputAttributeDescription va[2];
    VkPipelineVertexInputStateCreateInfo vin;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                                          VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn;
    VkGraphicsPipelineCreateInfo ci;
    VkResult r;

    if (overlay_pipeline)
    {
        return true;
    }
    vs = Shader(vk_overlay_vert, sizeof(vk_overlay_vert));
    fs = Shader(vk_overlay_frag, sizeof(vk_overlay_frag));
    if (!vs || !fs)
    {
        return false;
    }
    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";
    vb.binding = 0;
    vb.stride = 12;
    vb.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    va[0].location = 0;
    va[0].binding = 0;
    va[0].format = VK_FORMAT_R32G32_SFLOAT;
    va[0].offset = 0;
    va[1].location = 1;
    va[1].binding = 0;
    va[1].format = VK_FORMAT_R8G8B8A8_UNORM;
    va[1].offset = 8;
    memset(&vin, 0, sizeof(vin));
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &vb;
    vin.vertexAttributeDescriptionCount = 2;
    vin.pVertexAttributeDescriptions = va;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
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
    memset(&cba, 0, sizeof(cba));
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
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
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dyn;
    ci.layout = pipeline_layout;
    ci.renderPass = render_pass;
    r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, NULL,
                                  &overlay_pipeline);
    vkDestroyShaderModule(device, vs, NULL);
    vkDestroyShaderModule(device, fs, NULL);
    return r == VK_SUCCESS;
}

static boolean CreatePipeline(void)
{
    return CreatePipelineWith(vk_present_frag, sizeof(vk_present_frag), &pipeline)
        && CreatePipelineWith(vk_blit_frag, sizeof(vk_blit_frag), &blit_pipeline)
        && CreateOverlayPipeline();
}

static boolean CreateStatic(void)
{
    VkDescriptorSetLayoutBinding b[2];
    VkDescriptorSetLayoutCreateInfo lci;
    VkPushConstantRange pc;
    VkPipelineLayoutCreateInfo pci;
    VkDescriptorPoolSize ps;
    VkDescriptorPoolCreateInfo dpci;
    VkSamplerCreateInfo sci;
    VkCommandPoolCreateInfo cpci;
    int i;

    memset(b, 0, sizeof(b));
    for (i = 0; i < 2; i++)
    {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    memset(&lci, 0, sizeof(lci));
    lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    lci.bindingCount = 2;
    lci.pBindings = b;
    if (vkCreateDescriptorSetLayout(device, &lci, NULL, &set_layout) != VK_SUCCESS)
    {
        return false;
    }
    pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = sizeof(pushconst_t);
    memset(&pci, 0, sizeof(pci));
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pci.setLayoutCount = 1;
    pci.pSetLayouts = &set_layout;
    pci.pushConstantRangeCount = 1;
    pci.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(device, &pci, NULL, &pipeline_layout) != VK_SUCCESS)
    {
        return false;
    }

    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = 4 * FRAMES;
    memset(&dpci, 0, sizeof(dpci));
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 2 * FRAMES;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(device, &dpci, NULL, &descriptor_pool) != VK_SUCCESS)
    {
        return false;
    }

    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW
                     = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(device, &sci, NULL, &sampler) != VK_SUCCESS)
    {
        return false;
    }
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    if (vkCreateSampler(device, &sci, NULL, &linear_sampler) != VK_SUCCESS)
    {
        return false;
    }

    memset(&cpci, 0, sizeof(cpci));
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = queue_family;
    if (vkCreateCommandPool(device, &cpci, NULL, &command_pool) != VK_SUCCESS)
    {
        return false;
    }

    for (i = 0; i < FRAMES; i++)
    {
        vkframe_t *f = &frames[i];
        VkCommandBufferAllocateInfo cai;
        VkFenceCreateInfo fci;
        VkSemaphoreCreateInfo semci;
        VkDescriptorSetAllocateInfo dai;

        memset(&cai, 0, sizeof(cai));
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = command_pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        memset(&fci, 0, sizeof(fci));
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        memset(&semci, 0, sizeof(semci));
        semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        memset(&dai, 0, sizeof(dai));
        dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dai.descriptorPool = descriptor_pool;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &set_layout;
        if (vkAllocateCommandBuffers(device, &cai, &f->cmd) != VK_SUCCESS
         || vkCreateFence(device, &fci, NULL, &f->done) != VK_SUCCESS
         || vkCreateSemaphore(device, &semci, NULL, &f->acquired) != VK_SUCCESS
         || vkAllocateDescriptorSets(device, &dai, &f->set) != VK_SUCCESS
         || vkAllocateDescriptorSets(device, &dai, &f->blit_set) != VK_SUCCESS
         || !CreateImage(&f->palette, 256, 1, VK_FORMAT_R8G8B8A8_UNORM))
        {
            return false;
        }
    }
    return true;
}

// --- the swapchain ---------------------------------------------------------

// What the swapchain shows: an HDR format when HDR is on and the display
// offers one (Windows: "Use HDR" switched on), else plain 8-bit SDR.
static void PickFormat(VkSurfaceFormatKHR *out)
{
    VkSurfaceFormatKHR list[64];
    uint32_t n = 64, i;
    int hdr10 = -1, scrgb = -1, sdr = -1;

    vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, list);
    for (i = 0; i < n; i++)
    {
        const VkFormat f = list[i].format;
        const VkColorSpaceKHR cs = list[i].colorSpace;

        if (cs == VK_COLOR_SPACE_HDR10_ST2084_EXT
         && (f == VK_FORMAT_A2B10G10R10_UNORM_PACK32
          || f == VK_FORMAT_A2R10G10B10_UNORM_PACK32) && hdr10 < 0)
        {
            hdr10 = i;
        }
        else if (cs == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT
              && f == VK_FORMAT_R16G16B16A16_SFLOAT && scrgb < 0)
        {
            scrgb = i;
        }
        else if (cs == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR
              && (f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_R8G8B8A8_UNORM)
              && sdr < 0)
        {
            sdr = i;
        }
    }
    hdr_formats = hdr10 >= 0 || scrgb >= 0;
    if (vid_hdr && hdr10 >= 0)
    {
        *out = list[hdr10];
        output_mode = 1;
    }
    else if (vid_hdr && scrgb >= 0)
    {
        *out = list[scrgb];
        output_mode = 2;
    }
    else
    {
        *out = list[sdr >= 0 ? sdr : 0];
        output_mode = 0;
    }
}

static void DestroySwapchainParts(void)
{
    uint32_t i;

    for (i = 0; i < num_images; i++)
    {
        vkDestroyFramebuffer(device, framebuffers[i], NULL);
        vkDestroyImageView(device, image_views[i], NULL);
        vkDestroySemaphore(device, rendered[i], NULL);
    }
    num_images = 0;
}

static void SetHdrMetadata(void)
{
    VkHdrMetadataEXT md;

    if (vkSetHdrMetadataEXT_ == NULL || output_mode == 0)
    {
        return;
    }
    memset(&md, 0, sizeof(md));
    md.sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT;
    // BT.2020 primaries, D65 white
    md.displayPrimaryRed.x = 0.708f;
    md.displayPrimaryRed.y = 0.292f;
    md.displayPrimaryGreen.x = 0.170f;
    md.displayPrimaryGreen.y = 0.797f;
    md.displayPrimaryBlue.x = 0.131f;
    md.displayPrimaryBlue.y = 0.046f;
    md.whitePoint.x = 0.3127f;
    md.whitePoint.y = 0.3290f;
    md.maxLuminance = (float) vid_hdr_peak;
    md.minLuminance = 0.0f;
    md.maxContentLightLevel = (float) vid_hdr_peak;
    md.maxFrameAverageLightLevel = (float) vid_hdr_paperwhite;
    vkSetHdrMetadataEXT_(device, 1, &swapchain, &md);
}

static boolean CreateSwapchain(void)
{
    VkSurfaceCapabilitiesKHR caps;
    VkSurfaceFormatKHR fmt;
    VkPresentModeKHR modes[8];
    uint32_t nmodes = 8, i;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainCreateInfoKHR ci;
    VkSwapchainKHR old = swapchain;
    int dw, dh;
    VkResult r;

    vkDeviceWaitIdle(device);
    DestroySwapchainParts();

    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps);
    SDL_Vulkan_GetDrawableSize(window, &dw, &dh);
    if (caps.currentExtent.width != 0xFFFFFFFFu)
    {
        swap_extent = caps.currentExtent;
    }
    else
    {
        swap_extent.width = dw;
        swap_extent.height = dh;
    }
    if (swap_extent.width == 0 || swap_extent.height == 0)
    {
        return false;   // minimised: try again later
    }

    PickFormat(&fmt);
    swap_format = fmt.format;
    swap_colorspace = fmt.colorSpace;

    // vsync: FIFO; without: immediate, as fast as it goes (mailbox is
    // held to the refresh rate by some drivers, NVIDIA's on Windows among
    // them), else mailbox
    if (!vsync_on)
    {
        vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &nmodes, modes);
        for (i = 0; i < nmodes; i++)
        {
            if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR)
            {
                mode = modes[i];
            }
            else if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR
                  && mode != VK_PRESENT_MODE_IMMEDIATE_KHR)
            {
                mode = modes[i];
            }
        }
    }

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surface;
    ci.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && ci.minImageCount > caps.maxImageCount)
    {
        ci.minImageCount = caps.maxImageCount;
    }
    ci.imageFormat = fmt.format;
    ci.imageColorSpace = fmt.colorSpace;
    ci.imageExtent = swap_extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                    ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    r = vkCreateSwapchainKHR(device, &ci, NULL, &swapchain);
    if (old)
    {
        vkDestroySwapchainKHR(device, old, NULL);
    }
    if (r != VK_SUCCESS)
    {
        swapchain = VK_NULL_HANDLE;
        return Fail("vkCreateSwapchainKHR failed", r);
    }

    if (!CreateRenderPass(swap_format) || !CreatePipeline())
    {
        return Fail("could not make the render pass or pipeline", VK_ERROR_UNKNOWN);
    }

    num_images = MAX_IMAGES;
    vkGetSwapchainImagesKHR(device, swapchain, &num_images, images);
    for (i = 0; i < num_images; i++)
    {
        VkImageViewCreateInfo vci;
        VkFramebufferCreateInfo fci;
        VkSemaphoreCreateInfo semci;

        memset(&vci, 0, sizeof(vci));
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = images[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = swap_format;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;
        vkCreateImageView(device, &vci, NULL, &image_views[i]);

        memset(&fci, 0, sizeof(fci));
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = render_pass;
        fci.attachmentCount = 1;
        fci.pAttachments = &image_views[i];
        fci.width = swap_extent.width;
        fci.height = swap_extent.height;
        fci.layers = 1;
        vkCreateFramebuffer(device, &fci, NULL, &framebuffers[i]);

        memset(&semci, 0, sizeof(semci));
        semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(device, &semci, NULL, &rendered[i]);
    }

    SetHdrMetadata();
    first_present_id = present_id + 1;
    printf("I_VK: %ux%u %s swapchain (format %d, colour space %d, %s)\n",
           swap_extent.width, swap_extent.height, I_VK_OutputName(),
           (int) swap_format, (int) swap_colorspace,
           mode == VK_PRESENT_MODE_FIFO_KHR
           ? (have_present_wait ? "vsync, paced" : "vsync")
           : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "immediate");
    rebuild_swapchain = false;
    return true;
}

// --- the public side -------------------------------------------------------

int I_VK_WindowFlags(void)
{
    return SDL_WINDOW_VULKAN;
}

boolean I_VK_Init(SDL_Window *win, boolean vsync)
{
    window = win;
    vsync_on = vsync;
    fail_reason[0] = '\0';

    if (SDL_Vulkan_LoadLibrary(NULL) != 0)
    {
        M_snprintf(fail_reason, sizeof(fail_reason), "no Vulkan: %s",
                   SDL_GetError());
        fprintf(stderr, "I_VK: %s\n", fail_reason);
        return false;
    }
    if (!CreateInstance() || !PickDevice() || !CreateDevice()
     || !CreateStatic() || !CreateSwapchain())
    {
        fprintf(stderr, "I_VK: not using Vulkan: %s\n", fail_reason);
        I_VK_Shutdown();
        return false;
    }
    active = true;
    printf("I_VK: %s, %s\n", device_name, I_VK_OutputName());
    return true;
}

void I_VK_Shutdown(void)
{
    int i;

    if (device)
    {
        vkDeviceWaitIdle(device);
        DestroySwapchainParts();
        for (i = 0; i < FRAMES; i++)
        {
            vkframe_t *f = &frames[i];

            DestroyImage(&f->screen);
            DestroyImage(&f->palette);
            if (f->staging)
            {
                vkDestroyBuffer(device, f->staging, NULL);
                vkFreeMemory(device, f->staging_mem, NULL);
            }
            if (f->overlay)
            {
                vkDestroyBuffer(device, f->overlay, NULL);
                vkFreeMemory(device, f->overlay_mem, NULL);
            }
            if (f->done)
            {
                vkDestroyFence(device, f->done, NULL);
            }
            if (f->acquired)
            {
                vkDestroySemaphore(device, f->acquired, NULL);
            }
            memset(f, 0, sizeof(*f));
        }
        if (swapchain) vkDestroySwapchainKHR(device, swapchain, NULL);
        if (pipeline) vkDestroyPipeline(device, pipeline, NULL);
        if (blit_pipeline) vkDestroyPipeline(device, blit_pipeline, NULL);
        if (overlay_pipeline) vkDestroyPipeline(device, overlay_pipeline, NULL);
        if (linear_sampler) vkDestroySampler(device, linear_sampler, NULL);
        if (render_pass) vkDestroyRenderPass(device, render_pass, NULL);
        if (pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, NULL);
        if (set_layout) vkDestroyDescriptorSetLayout(device, set_layout, NULL);
        if (descriptor_pool) vkDestroyDescriptorPool(device, descriptor_pool, NULL);
        if (sampler) vkDestroySampler(device, sampler, NULL);
        if (command_pool) vkDestroyCommandPool(device, command_pool, NULL);
        vkDestroyDevice(device, NULL);
    }
    if (surface && vkDestroySurfaceKHR)
    {
        vkDestroySurfaceKHR(instance, surface, NULL);
    }
    if (instance && vkDestroyInstance)
    {
        vkDestroyInstance(instance, NULL);
    }
    swapchain = VK_NULL_HANDLE;
    pipeline = VK_NULL_HANDLE;
    blit_pipeline = VK_NULL_HANDLE;
    overlay_pipeline = VK_NULL_HANDLE;
    linear_sampler = VK_NULL_HANDLE;
    memset(&ivk, 0, sizeof(ivk));
    render_pass = VK_NULL_HANDLE;
    pipeline_layout = VK_NULL_HANDLE;
    set_layout = VK_NULL_HANDLE;
    descriptor_pool = VK_NULL_HANDLE;
    sampler = VK_NULL_HANDLE;
    command_pool = VK_NULL_HANDLE;
    device = VK_NULL_HANDLE;
    surface = VK_NULL_HANDLE;
    instance = VK_NULL_HANDLE;
    active = false;
}

boolean I_VK_Active(void)
{
    return active;
}

const char *I_VK_RendererName(void)
{
    static char name[sizeof(device_name) + 32];

    M_snprintf(name, sizeof(name), "Vulkan, %s", device_name);
    return name;
}

const char *I_VK_FailReason(void)
{
    return fail_reason;
}

const char *I_VK_OutputName(void)
{
    return output_mode == 1 ? "HDR10" : output_mode == 2 ? "scRGB" : "SDR";
}

boolean I_VK_HDRAvailable(void)
{
    return hdr_formats;
}

void I_VK_SetVsync(boolean vsync)
{
    if (vsync != vsync_on)
    {
        vsync_on = vsync;
        rebuild_swapchain = true;
    }
}

void I_VK_SettingsChanged(void)
{
    rebuild_swapchain = true;
}

// The frame's place in the window: the buffer's aspect (w x display_h)
// kept, centred.
static void DisplayRect(int w, int display_h, VkViewport *vp)
{
    const float sw = (float) swap_extent.width, sh = (float) swap_extent.height;
    const float aspect = (float) w / (float) display_h;

    if (sw / sh > aspect)
    {
        vp->height = sh;
        vp->width = sh * aspect;
    }
    else
    {
        vp->width = sw;
        vp->height = sw / aspect;
    }
    vp->x = (sw - vp->width) / 2.0f;
    vp->y = (sh - vp->height) / 2.0f;
    vp->minDepth = 0.0f;
    vp->maxDepth = 1.0f;
}

static void Barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from,
                    VkImageLayout to, VkAccessFlags src_access,
                    VkAccessFlags dst_access, VkPipelineStageFlags src_stage,
                    VkPipelineStageFlags dst_stage)
{
    VkImageMemoryBarrier b;

    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static void Upload(VkCommandBuffer cmd, VkBuffer buf, VkDeviceSize offset,
                   vkimage_t *img)
{
    VkBufferImageCopy copy;

    Barrier(cmd, img->image, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    memset(&copy, 0, sizeof(copy));
    copy.bufferOffset = offset;
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent.width = img->w;
    copy.imageExtent.height = img->h;
    copy.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, buf, img->image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    Barrier(cmd, img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

static void WriteSet(vkframe_t *f)
{
    VkDescriptorImageInfo info[2];
    VkWriteDescriptorSet w[2];
    int i;

    info[0].sampler = sampler;
    info[0].imageView = f->screen.view;
    info[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    info[1].sampler = sampler;
    info[1].imageView = f->palette.view;
    info[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(w, 0, sizeof(w));
    for (i = 0; i < 2; i++)
    {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = f->set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &info[i];
    }
    vkUpdateDescriptorSets(device, 2, w, 0, NULL);
    f->set_written = true;
}

// [Daniel DOOM] The touch controls (Android, or -touch), over the frame:
// the overlay's triangles, from window pixels to clip space, in this
// frame's own buffer.
static void DrawOverlay(VkCommandBuffer cmd, vkframe_t *f, const pushconst_t *pc)
{
    const i_touch_vertex_t *v;
    const int n = I_Touch_Vertices(&v);
    const size_t need = (size_t) n * 12;
    VkViewport vp;
    VkRect2D scissor;
    VkDeviceSize zero = 0;
    int i;

    if (n <= 0 || overlay_pipeline == VK_NULL_HANDLE)
    {
        return;
    }
    if (f->overlay_size < need)
    {
        VkBufferCreateInfo ci;
        VkMemoryRequirements req;
        VkMemoryAllocateInfo ai;
        int type;
        const size_t size = need * 2;

        if (f->overlay)
        {
            vkDestroyBuffer(device, f->overlay, NULL);
            vkFreeMemory(device, f->overlay_mem, NULL);
            f->overlay = VK_NULL_HANDLE;
            f->overlay_size = 0;
        }
        memset(&ci, 0, sizeof(ci));
        ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        ci.size = size;
        ci.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        if (vkCreateBuffer(device, &ci, NULL, &f->overlay) != VK_SUCCESS)
        {
            f->overlay = VK_NULL_HANDLE;
            return;
        }
        vkGetBufferMemoryRequirements(device, f->overlay, &req);
        type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        memset(&ai, 0, sizeof(ai));
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = type;
        if (type < 0 || vkAllocateMemory(device, &ai, NULL, &f->overlay_mem) != VK_SUCCESS)
        {
            vkDestroyBuffer(device, f->overlay, NULL);
            f->overlay = VK_NULL_HANDLE;
            return;
        }
        vkBindBufferMemory(device, f->overlay, f->overlay_mem, 0);
        vkMapMemory(device, f->overlay_mem, 0, size, 0, (void **) &f->overlay_ptr);
        f->overlay_size = size;
    }
    for (i = 0; i < n; i++)
    {
        float xy[2];
        byte *d = f->overlay_ptr + i * 12;

        xy[0] = v[i].x / (float) swap_extent.width * 2.0f - 1.0f;
        xy[1] = v[i].y / (float) swap_extent.height * 2.0f - 1.0f;
        memcpy(d, xy, 8);
        d[8] = v[i].r;
        d[9] = v[i].g;
        d[10] = v[i].b;
        d[11] = v[i].a;
    }
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = (float) swap_extent.width;
    vp.height = (float) swap_extent.height;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    scissor.offset.x = 0;
    scissor.offset.y = 0;
    scissor.extent = swap_extent;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_pipeline);
    vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(*pc), pc);
    vkCmdBindVertexBuffers(cmd, 0, 1, &f->overlay, &zero);
    vkCmdDraw(cmd, n, 1, 0, 0);
}

// Show the image, and with vsync wait until the frame before this one is
// on the screen: the game then starts its next frame one refresh ahead,
// at an even pace, instead of running ahead until the swapchain blocks
// at an uneven point in the frame.
static void QueuePresent(uint32_t image_index)
{
    VkPresentInfoKHR pi;
    VkPresentIdKHR pid;
    uint64_t id = ++present_id;
    VkResult r;

    memset(&pi, 0, sizeof(pi));
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered[image_index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain;
    pi.pImageIndices = &image_index;
    if (have_present_wait)
    {
        memset(&pid, 0, sizeof(pid));
        pid.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR;
        pid.swapchainCount = 1;
        pid.pPresentIds = &id;
        pi.pNext = &pid;
    }
    r = vkQueuePresentKHR(queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
    {
        rebuild_swapchain = true;
    }
    if (have_present_wait && vsync_on && r == VK_SUCCESS && id > first_present_id)
    {
        vkWaitForPresentKHR_(device, swapchain, id - 1, 100000000ull);   // 100 ms
    }
}

void I_VK_Present(const byte *buffer, int w, int h, int display_h,
                  const SDL_Color *palette)
{
    vkframe_t *f = &frames[frame_index];
    const size_t pixels = (size_t) w * h;
    uint32_t image_index;
    VkCommandBufferBeginInfo bi;
    VkClearValue clear;
    VkRenderPassBeginInfo rpi;
    VkViewport vp;
    VkRect2D scissor;
    pushconst_t pc;
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si;
    VkResult r;
    int i;

    if (!active)
    {
        return;
    }
    if (rebuild_swapchain || swapchain == VK_NULL_HANDLE)
    {
        if (!CreateSwapchain())
        {
            return;
        }
    }

    vkWaitForFences(device, 1, &f->done, VK_TRUE, UINT64_MAX);

    r = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, f->acquired,
                              VK_NULL_HANDLE, &image_index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR)
    {
        rebuild_swapchain = true;
        return;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
    {
        return;
    }
    vkResetFences(device, 1, &f->done);

    // this frame's copies of the buffer and the palette
    if (f->screen.w != w || f->screen.h != h)
    {
        DestroyImage(&f->screen);
        if (!CreateImage(&f->screen, w, h, VK_FORMAT_R8_UNORM))
        {
            return;
        }
        f->set_written = false;
    }
    if (f->staging_size < pixels + 1024)
    {
        if (!CreateStaging(f, pixels + 1024))
        {
            return;
        }
    }
    if (!f->set_written)
    {
        WriteSet(f);
    }
    memcpy(f->staging_ptr, buffer, pixels);
    for (i = 0; i < 256; i++)
    {
        byte *p = f->staging_ptr + pixels + i * 4;

        p[0] = palette[i].r;
        p[1] = palette[i].g;
        p[2] = palette[i].b;
        p[3] = 255;
    }

    vkResetCommandBuffer(f->cmd, 0);
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f->cmd, &bi);
    Upload(f->cmd, f->staging, 0, &f->screen);
    Upload(f->cmd, f->staging, pixels, &f->palette);

    memset(&clear, 0, sizeof(clear));
    memset(&rpi, 0, sizeof(rpi));
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = render_pass;
    rpi.framebuffer = framebuffers[image_index];
    rpi.renderArea.extent = swap_extent;
    rpi.clearValueCount = 1;
    rpi.pClearValues = &clear;
    vkCmdBeginRenderPass(f->cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    DisplayRect(w, display_h, &vp);
    scissor.offset.x = 0;
    scissor.offset.y = 0;
    scissor.extent = swap_extent;
    vkCmdSetViewport(f->cmd, 0, 1, &vp);
    vkCmdSetScissor(f->cmd, 0, 1, &scissor);
    vkCmdBindPipeline(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_layout, 0, 1, &f->set, 0, NULL);
    pc.mode = output_mode;
    pc.paper_white = (float) vid_hdr_paperwhite;
    pc.peak = (float) vid_hdr_peak;
    pc.gamma = 2.2f;
    pc.saturation = vid_saturation / 100.0f;
    SetCommonParams(&pc, i_vk_hud_top);
    vkCmdPushConstants(f->cmd, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(f->cmd, 3, 1, 0, 0);
    DrawOverlay(f->cmd, f, &pc);
    vkCmdEndRenderPass(f->cmd);
    vkEndCommandBuffer(f->cmd);

    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &f->acquired;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f->cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &rendered[image_index];
    if (vkQueueSubmit(queue, 1, &si, f->done) != VK_SUCCESS)
    {
        return;
    }

    QueuePresent(image_index);
    frame_index = (frame_index + 1) % FRAMES;
}

// [Daniel DOOM] the hardware renderer's frame: see i_vkinternal.h
boolean I_VK_PresentImage(VkCommandBuffer cmd, VkImageView view, VkFence fence)
{
    vkframe_t *f = &frames[frame_index];
    uint32_t image_index;
    VkDescriptorImageInfo info[2];
    VkWriteDescriptorSet w[2];
    VkClearValue clear;
    VkRenderPassBeginInfo rpi;
    VkViewport vp;
    VkRect2D scissor;
    pushconst_t pc;
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si;
    boolean have_image = false;
    VkResult r;
    int i;

    frame_index = (frame_index + 1) % FRAMES;

    if (rebuild_swapchain || swapchain == VK_NULL_HANDLE)
    {
        CreateSwapchain();
    }
    if (swapchain != VK_NULL_HANDLE)
    {
        r = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, f->acquired,
                                  VK_NULL_HANDLE, &image_index);
        if (r == VK_ERROR_OUT_OF_DATE_KHR)
        {
            rebuild_swapchain = true;
        }
        have_image = r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR;
    }

    if (have_image)
    {
        // The set was last used two frames ago, which the caller waited
        // for before it started recording this one.
        for (i = 0; i < 2; i++)
        {
            info[i].sampler = linear_sampler;
            info[i].imageView = view;
            info[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        memset(w, 0, sizeof(w));
        for (i = 0; i < 2; i++)
        {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = f->blit_set;
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[i].pImageInfo = &info[i];
        }
        vkUpdateDescriptorSets(device, 2, w, 0, NULL);

        memset(&clear, 0, sizeof(clear));
        memset(&rpi, 0, sizeof(rpi));
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = render_pass;
        rpi.framebuffer = framebuffers[image_index];
        rpi.renderArea.extent = swap_extent;
        rpi.clearValueCount = 1;
        rpi.pClearValues = &clear;
        vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        // the frame already has the window's shape: it fills the window
        vp.x = 0.0f;
        vp.y = 0.0f;
        vp.width = (float) swap_extent.width;
        vp.height = (float) swap_extent.height;
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        scissor.offset.x = 0;
        scissor.offset.y = 0;
        scissor.extent = swap_extent;
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, blit_pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                pipeline_layout, 0, 1, &f->blit_set, 0, NULL);
        pc.mode = output_mode;
        pc.paper_white = (float) vid_hdr_paperwhite;
        pc.peak = (float) vid_hdr_peak;
        pc.gamma = 2.2f;
        pc.saturation = vid_saturation / 100.0f;
        SetCommonParams(&pc, i_vk_hud_top_window);
        vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        DrawOverlay(cmd, f, &pc);
        vkCmdEndRenderPass(cmd);
    }
    vkEndCommandBuffer(cmd);

    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    if (have_image)
    {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f->acquired;
        si.pWaitDstStageMask = &wait_stage;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &rendered[image_index];
    }
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(queue, 1, &si, fence) != VK_SUCCESS)
    {
        return false;
    }
    if (have_image)
    {
        QueuePresent(image_index);
    }
    return true;
}
