// The scene renderer (--renderer scene, docs/SCENE_RENDERER.md): the GS's work drawn the way a PC game draws, on
// Vulkan 1.3's graphics pipeline. The front end (port/gs/native/gs_front.c) reads the GIF packets; the builder
// (scn_build.cpp) makes a vblank's scn::Scene of them; this file records the scene at the vblank: surfaces as images
// drawn into by the GPU's rasteriser with its depth test and blending, textures as images, the GPU's copy of the GS's
// memory (a buffer in the GS's layout, the native renderer's) only for the blocks moved between surfaces.
//
// Pacing as the native renderer's: work recorded at each vblank into one of three slots, the picture of two vblanks
// before given at each (PORT_GS_PICTURE_LATER) or the vblank's own (PORT_GS_PICTURE_SAME_VBLANK).
//
// Each slot's picture is an image of its own, which the window draws from where it is (PORT_GS_IMAGE: the device is
// shared, port/include/port/gs_backend.h). Pixels are read back to the CPU only when asked: recorded with the
// vblank's work when its vsync asks for them (so a caller that asks every vblank never waits), else read late, with
// a wait. PORT_GS_SMALL reads the picture back at the GS's own size.
//
// One instance, on the game's thread.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#include "volk.h"

extern "C" {
#include "gs_front.h"
#include "gs_gpu_time.h"
#include "gs_swizzle.h"
#include "port/gs_backend.h"
#include "port/profile.h"
}
#include "scn_between.h"
#include "scn_build.h"

#include "copy_spv.h"
#include "scn_decode_comp_spv.h"
#include "scn_draw_frag_spv.h"
#include "scn_draw_vert_spv.h"
#include "scn_mesh_vert_spv.h"
#include "scn_fill_frag_spv.h"
#include "scn_fill_vert_spv.h"
#include "scn_scan_comp_spv.h"
#include "scn_spill_comp_spv.h"
#include "upload_spv.h"

namespace scn {
namespace {

constexpr int slot_count = 3;
constexpr VkDeviceSize arena_align = 256;
constexpr uint32_t sets_per_slot = 4096;
constexpr VkFormat colour_format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t mask_words = block_count / 32;
constexpr uint32_t picture_side = 2048; // each slot's picture image, square: a picture is less on both sides

struct VkState; // (below)
VkState *g = nullptr;

bool check(VkResult result, const char *what) {
    if (result != VK_SUCCESS) {
        std::fprintf(stderr, "[port] scene renderer: %s failed (VkResult %d)\n", what, static_cast<int>(result));
        return false;
    }
    return true;
}

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    VkDeviceSize size = 0;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint32_t width = 0, height = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    bool depth = false;
};

struct SurfaceImages {
    SurfaceDesc desc;
    Image image;
    Image copy; // (the feedback copy, made at its first use)
};

// What of a slot's picture is in its readback buffer
enum class Readback { none, small, full };

struct Slot {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkDescriptorPool sets = VK_NULL_HANDLE;
    Buffer arena;   // vertices, texels, block bytes, masks: written by the CPU, read by the GPU
    Image picture;  // the picture (picture_side square): shader-read-only between vblanks, for the window
    Image small;    // the picture at the GS's own size, on its way to the CPU (scale > 1 only)
    Buffer pixels;  // the picture read back
    bool in_flight = false, has_picture = false;
    uint32_t width = 0, height = 0; // the picture's
    Readback readback = Readback::none;
    uint32_t read_width = 0, read_height = 0; // the pixels'
    std::vector<Image> garbage; // let go of in its scene: destroyed when it is taken back
};

// What a scene let go of: its images destroyed once the work that uses them is done
struct Drops {
    std::vector<uint32_t> textures, surfaces;

    void add(const Scene &s) {
        textures.insert(textures.end(), s.textures_dropped.begin(), s.textures_dropped.end());
        surfaces.insert(surfaces.end(), s.surfaces_dropped.begin(), s.surfaces_dropped.end());
    }
};

// Stand-ins: what a picture between draws into. A picture between draws the kept frame's steps again
// (scn_between.h); everything they write goes into a stand-in instead: each surface's image and feedback copy, the textures decoded on the GPU, the GPU's copy of GS memory. A
// surface's stand-in starts as the frame left the surface, so the frame's own surfaces, textures and memory are
// never drawn into. The images are pooled by size and format: kept for the next picture between, let go of when it
// does not use them.
struct StandIns {
    std::unordered_map<uint32_t, SurfaceImages> surfaces; // by the surface they stand in for
    std::unordered_map<uint32_t, Image> textures;         // by the texture
    Buffer vram;
    std::vector<Image> spare; // the last picture between's images, not yet taken by this one
    std::vector<Image> taken; // this one's
};

struct PipelineKeyHash {
    size_t operator()(const std::pair<PipelineKey, VkFormat> &k) const {
        const PipelineKey &p = k.first;
        size_t h = static_cast<size_t>(k.second);
        h = h * 31 + (p.blend.enable ? 1 : 0);
        h = h * 31 + static_cast<size_t>(p.blend.dest);
        h = h * 31 + static_cast<size_t>(p.blend.op);
        h = h * 31 + (p.depth_test ? 1 : 0) + (p.depth_write ? 2 : 0) + p.depth_compare * 4u;
        h = h * 31 + p.colour_mask;
        h = h * 31 + (p.mesh ? 1 : 0);
        return h;
    }
};
struct PipelineKeyEq {
    bool operator()(const std::pair<PipelineKey, VkFormat> &a, const std::pair<PipelineKey, VkFormat> &b) const {
        // the blend's source scale and C are the shader's: they make no pipeline of their own
        const PipelineKey &x = a.first, &y = b.first;
        return a.second == b.second && x.blend.enable == y.blend.enable && x.blend.dest == y.blend.dest &&
               x.blend.op == y.blend.op && x.depth_test == y.depth_test && x.depth_write == y.depth_write &&
               x.depth_compare == y.depth_compare && x.colour_mask == y.colour_mask && x.mesh == y.mesh;
    }
};

struct VkState {
    VolkDeviceTable vt{};
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkPhysicalDeviceMemoryProperties memory_props{};
    bool surface_extensions = false, swapchain = false; // the instance's surface extensions, the device's VK_KHR_swapchain
    PortGsDevice shared{};
    PortGsPacing pacing = PORT_GS_PICTURE_LATER;
    uint32_t scale = 1;

    Slot slots[slot_count];
    int current = 0;
    int given = -1; // the slot whose picture the next vsync gives (its work done); -1: none new
    // a picture read back late (its slot's pixels not recorded with its work)
    VkCommandPool late_pool = VK_NULL_HANDLE;
    VkCommandBuffer late_cmd = VK_NULL_HANDLE;
    VkFence late_fence = VK_NULL_HANDLE;

    Buffer vram, tables;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkSampler samplers[8] = {}; // linear 4, clamp U 2, clamp V 1
    VkPipeline fill_colour = VK_NULL_HANDLE, fill_d16 = VK_NULL_HANDLE, fill_d32 = VK_NULL_HANDLE;
    VkPipeline spill = VK_NULL_HANDLE, decode = VK_NULL_HANDLE, scan = VK_NULL_HANDLE, upload = VK_NULL_HANDLE,
               copy = VK_NULL_HANDLE;
    VkShaderModule draw_vert = VK_NULL_HANDLE, mesh_vert = VK_NULL_HANDLE, draw_frag = VK_NULL_HANDLE;
    std::unordered_map<std::pair<PipelineKey, VkFormat>, VkPipeline, PipelineKeyHash, PipelineKeyEq> draw_pipelines;
    Image dummy; // a 1x1 texture for draws that sample none

    std::unordered_map<uint32_t, SurfaceImages> surfaces;
    std::unordered_map<uint32_t, Image> textures;

    GsFront *front = nullptr;
    std::unique_ptr<Builder> builder;
    Scene scene;
    Scanout scanout;
    GsGpuTime *gpu_time = nullptr;
    uint64_t vblanks = 0;

    // Pictures between game frames (scn_between.h)
    int frame_rate = 30;
    Scene frame;                 // the last game frame's scene (one with mesh draws), kept to be drawn again
    uint64_t frame_vblank = 0;   // the vblank it came at; 0: none kept
    uint64_t frame_interval = 0; // vblanks from the frame before's to it; 0: no frame before
    FrameMeshes before;          // the frame before's batches
    Drops frame_drops;           // what the frame (and the vblanks after it) let go of: dropped with it
    uint32_t shown = no_surface, shown_before = no_surface; // the buffer the PCRTC reads out, and the one before it
    StandIns stand_ins;
    uint64_t pictures_between = 0;
    BetweenCount between_count;
};

const VolkDeviceTable &vt() {
    return g->vt;
}

// ---- Device ---------------------------------------------------------------------------------------
// The surface extensions the loader offers (for the window, which draws on this device): whichever the window system
// is, SDL finds its own among them
std::vector<const char *> offered_surface_extensions() {
    static const char *const wanted[] = {"VK_KHR_surface",         "VK_KHR_xlib_surface",  "VK_KHR_xcb_surface",
                                         "VK_KHR_wayland_surface", "VK_KHR_win32_surface", "VK_EXT_metal_surface"};
    std::vector<const char *> found;
    uint32_t count = 0;

    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS) {
        return found;
    }
    std::vector<VkExtensionProperties> offered(count);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, offered.data()) != VK_SUCCESS) {
        return found;
    }
    for (const char *name : wanted) {
        for (uint32_t i = 0; i < count; i++) {
            if (std::strcmp(offered[i].extensionName, name) == 0) {
                found.push_back(name);
                break;
            }
        }
    }
    if (found.empty() || std::strcmp(found[0], "VK_KHR_surface") != 0) {
        found.clear(); // (a platform's surface without VK_KHR_surface is no use)
    }
    return found;
}

bool create_instance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};

    if (!check(volkInitialize(), "loading Vulkan")) {
        return false;
    }
    std::vector<const char *> extensions = offered_surface_extensions();
    if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
        std::fprintf(stderr, "[port] scene renderer: Vulkan 1.3 is needed\n");
        return false;
    }
    app.pApplicationName = "citadel";
    app.apiVersion = VK_API_VERSION_1_3;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (!check(vkCreateInstance(&info, nullptr, &g->instance), "vkCreateInstance")) {
        return false;
    }
    g->surface_extensions = !extensions.empty();
    volkLoadInstanceOnly(g->instance);
    return true;
}

// A Vulkan 1.3 device with graphics and the features the draws need; a discrete GPU first
bool pick_device() {
    VkPhysicalDevice devices[16];
    uint32_t count = 16;
    int best_score = -1;

    if (vkEnumeratePhysicalDevices(g->instance, &count, devices) < 0 || count == 0) {
        std::fprintf(stderr, "[port] scene renderer: no Vulkan device\n");
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties props;
        VkPhysicalDeviceFeatures features;
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkQueueFamilyProperties families[16];
        uint32_t family_count = 16;

        vkGetPhysicalDeviceProperties(devices[i], &props);
        vkGetPhysicalDeviceFeatures(devices[i], &features);
        f2.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(devices[i], &f2);
        if (props.apiVersion < VK_API_VERSION_1_3 || !f13.dynamicRendering || !f13.shaderDemoteToHelperInvocation ||
            !features.dualSrcBlend || !features.depthClamp || !features.fragmentStoresAndAtomics ||
            !features.shaderClipDistance) {
            continue;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &family_count, families);
        for (uint32_t f = 0; f < family_count; f++) {
            uint32_t need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((families[f].queueFlags & need) != need) {
                continue;
            }
            int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                        : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                     : 1;
            if (score > best_score) {
                best_score = score;
                g->physical = devices[i];
                g->family = f;
            }
            break;
        }
    }
    if (best_score < 0) {
        std::fprintf(stderr, "[port] scene renderer: no Vulkan 1.3 device with dynamic rendering, dual-source "
                             "blending, depth clamp and clip distances\n");
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(g->physical, &g->memory_props);
    return true;
}

bool device_offers(const char *name) {
    uint32_t count = 0;

    if (vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> offered(count);
    if (vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &count, offered.data()) != VK_SUCCESS) {
        return false;
    }
    for (const VkExtensionProperties &e : offered) {
        if (std::strcmp(e.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

bool create_device() {
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceProperties props;
    const char *calibrated = gs_gpu_time_extension(g->physical);
    std::vector<const char *> extensions;

    queue.queueFamilyIndex = g->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    f13.dynamicRendering = VK_TRUE;
    f13.shaderDemoteToHelperInvocation = VK_TRUE; // (discard, as glslang makes it for Vulkan 1.3)
    f2.features.dualSrcBlend = VK_TRUE;
    f2.features.fragmentStoresAndAtomics = VK_TRUE; // (the fill's shader sees the GS's memory as writable)
    f2.features.depthClamp = VK_TRUE;
    f2.features.shaderClipDistance = VK_TRUE; // (the meshes' clipping: scn_mesh.vert)
    f2.pNext = &f13;
    info.pNext = &f2;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    if (calibrated != nullptr) {
        extensions.push_back(calibrated);
    }
    g->swapchain = g->surface_extensions && device_offers(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (g->swapchain) {
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (!check(vkCreateDevice(g->physical, &info, nullptr, &g->device), "vkCreateDevice")) {
        return false;
    }
    volkLoadDeviceTable(&g->vt, g->device);
    vt().vkGetDeviceQueue(g->device, g->family, 0, &g->queue);
    vkGetPhysicalDeviceProperties(g->physical, &props);
    std::fprintf(stderr, "[port] scene renderer on %s, at %ux the GS's size\n", props.deviceName, g->scale);
    g->gpu_time = gs_gpu_time_create(&g->vt, g->physical, g->device, g->family, slot_count, calibrated, "GPU scene");
    return true;
}

bool find_memory(uint32_t type_bits, VkMemoryPropertyFlags want, uint32_t &index) {
    for (uint32_t i = 0; i < g->memory_props.memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) && (g->memory_props.memoryTypes[i].propertyFlags & want) == want) {
            index = i;
            return true;
        }
    }
    return false;
}

enum class Host { none, writes, reads };

bool create_buffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, Host host) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryRequirements req;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkMemoryPropertyFlags want = host == Host::none     ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
                                 : host == Host::writes ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                                        : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

    info.size = size;
    info.usage = usage;
    if (!check(vt().vkCreateBuffer(g->device, &info, nullptr, &b.buffer), "vkCreateBuffer")) {
        return false;
    }
    vt().vkGetBufferMemoryRequirements(g->device, b.buffer, &req);
    alloc.allocationSize = req.size;
    if (!find_memory(req.memoryTypeBits, want, alloc.memoryTypeIndex) &&
        (host != Host::reads || !find_memory(req.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                             alloc.memoryTypeIndex))) {
        std::fprintf(stderr, "[port] scene renderer: no memory for a buffer\n");
        return false;
    }
    if (!check(vt().vkAllocateMemory(g->device, &alloc, nullptr, &b.memory), "vkAllocateMemory") ||
        !check(vt().vkBindBufferMemory(g->device, b.buffer, b.memory, 0), "vkBindBufferMemory")) {
        return false;
    }
    if (host != Host::none &&
        !check(vt().vkMapMemory(g->device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped), "vkMapMemory")) {
        return false;
    }
    b.size = size;
    return true;
}

void destroy_buffer(Buffer &b) {
    if (b.buffer != VK_NULL_HANDLE) {
        vt().vkDestroyBuffer(g->device, b.buffer, nullptr);
    }
    if (b.memory != VK_NULL_HANDLE) {
        vt().vkFreeMemory(g->device, b.memory, nullptr);
    }
    b = Buffer();
}

bool create_image(Image &im, uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkMemoryRequirements req;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bool depth = format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D32_SFLOAT;

    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!check(vt().vkCreateImage(g->device, &info, nullptr, &im.image), "vkCreateImage")) {
        return false;
    }
    vt().vkGetImageMemoryRequirements(g->device, im.image, &req);
    alloc.allocationSize = req.size;
    if (!find_memory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, alloc.memoryTypeIndex) ||
        !check(vt().vkAllocateMemory(g->device, &alloc, nullptr, &im.memory), "vkAllocateMemory") ||
        !check(vt().vkBindImageMemory(g->device, im.image, im.memory, 0), "vkBindImageMemory")) {
        return false;
    }
    im.width = width;
    im.height = height;
    im.format = format;
    im.depth = depth;
    const VkImageUsageFlags viewed = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if ((usage & viewed) == 0) {
        return true; // (copied to and from only: no view)
    }
    view.image = im.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                             0, 1, 0, 1};
    return check(vt().vkCreateImageView(g->device, &view, nullptr, &im.view), "vkCreateImageView");
}

void destroy_image(Image &im) {
    if (im.view != VK_NULL_HANDLE) {
        vt().vkDestroyImageView(g->device, im.view, nullptr);
    }
    if (im.image != VK_NULL_HANDLE) {
        vt().vkDestroyImage(g->device, im.image, nullptr);
    }
    if (im.memory != VK_NULL_HANDLE) {
        vt().vkFreeMemory(g->device, im.memory, nullptr);
    }
    im = Image();
}

VkCommandBuffer cmd() {
    return g->slots[g->current].cmd;
}

// Everything before done (and its writes seen) before anything after: the steps' own order
void barrier() {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};

    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vt().vkCmdPipelineBarrier(cmd(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b,
                              0, nullptr, 0, nullptr);
}

// One colour image's layout changed, the work before (src) done before the work after (dst)
void image_barrier(VkCommandBuffer c, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src,
                   VkAccessFlags src_access, VkPipelineStageFlags dst, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};

    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vt().vkCmdPipelineBarrier(c, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// A buffer's transfer writes seen by the CPU once the fence is waited for
void to_host(VkCommandBuffer c) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};

    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vt().vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, nullptr, 0,
                              nullptr);
}

// width x height of image (general layout, or transfer source) into a buffer, packed
void copy_to_buffer(VkCommandBuffer c, const Image &image, VkImageLayout layout, uint32_t width, uint32_t height,
                    VkBuffer buffer) {
    VkBufferImageCopy region{};

    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vt().vkCmdCopyImageToBuffer(c, image.image, layout, buffer, 1, &region);
}

// A new image to the general layout (cleared: a surface starts as zeros, as the GS's memory is taken to)
void to_general(const Image &im, bool clear) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkImageSubresourceRange range = {
        static_cast<VkImageAspectFlags>(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, 1, 0, 1};

    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = range;
    vt().vkCmdPipelineBarrier(cmd(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                              nullptr, 0, nullptr, 1, &b);
    if (!clear) {
        return;
    }
    if (im.depth) {
        VkClearDepthStencilValue v{0.0f, 0};
        vt().vkCmdClearDepthStencilImage(cmd(), im.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &range);
    } else {
        VkClearColorValue v{};
        vt().vkCmdClearColorImage(cmd(), im.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &range);
    }
}

// ---- Pipelines ------------------------------------------------------------------------------------
VkShaderModule module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule m = VK_NULL_HANDLE;

    info.codeSize = bytes;
    info.pCode = code;
    check(vt().vkCreateShaderModule(g->device, &info, nullptr, &m), "vkCreateShaderModule");
    return m;
}

bool create_layout() {
    VkDescriptorSetLayoutBinding b[9] = {};
    const VkDescriptorType types[9] = {
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPushConstantRange push{VK_SHADER_STAGE_ALL, 0, 128};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

    for (uint32_t i = 0; i < 9; i++) {
        b[i].binding = i;
        b[i].descriptorType = types[i];
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_ALL;
    }
    info.bindingCount = 9;
    info.pBindings = b;
    if (!check(vt().vkCreateDescriptorSetLayout(g->device, &info, nullptr, &g->set_layout),
               "vkCreateDescriptorSetLayout")) {
        return false;
    }
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &g->set_layout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &push;
    return check(vt().vkCreatePipelineLayout(g->device, &pl, nullptr, &g->layout), "vkCreatePipelineLayout");
}

VkPipeline compute_pipeline(const uint32_t *code, size_t bytes) {
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    VkPipeline p = VK_NULL_HANDLE;
    VkShaderModule m = module(code, bytes);

    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = m;
    info.stage.pName = "main";
    info.layout = g->layout;
    check(vt().vkCreateComputePipelines(g->device, VK_NULL_HANDLE, 1, &info, nullptr, &p), "vkCreateComputePipelines");
    vt().vkDestroyShaderModule(g->device, m, nullptr);
    return p;
}

// A graphics pipeline: the draws' (key) or a fill's (fill: no vertices, the colour or depth written whole)
VkPipeline graphics_pipeline(VkShaderModule vert, VkShaderModule frag, const PipelineKey &key, VkFormat depth_format,
                             bool has_colour, bool vertices) {
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[3] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                  {1, 0, VK_FORMAT_R8G8B8A8_UINT, 12},
                                                  {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState att{};
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    VkFormat colour = colour_format;
    VkPipeline p = VK_NULL_HANDLE;

    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";
    if (vertices) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;
    }
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    rs.depthClampEnable = VK_TRUE;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ds.depthTestEnable = key.depth_test ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = key.depth_write ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = key.depth_compare == 3   ? VK_COMPARE_OP_GREATER
                        : key.depth_compare == 2 ? VK_COMPARE_OP_GREATER_OR_EQUAL
                        : key.depth_compare == 0 ? VK_COMPARE_OP_NEVER
                                                 : VK_COMPARE_OP_ALWAYS;
    if (key.blend.enable) {
        static const VkBlendFactor dest[] = {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC1_ALPHA,
                                             VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
        static const VkBlendOp ops[] = {VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT};
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = dest[static_cast<int>(key.blend.dest)];
        att.colorBlendOp = ops[static_cast<int>(key.blend.op)];
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    att.colorWriteMask = key.colour_mask;
    cb.attachmentCount = has_colour ? 1 : 0;
    cb.pAttachments = &att;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    rendering.colorAttachmentCount = has_colour ? 1 : 0;
    rendering.pColorAttachmentFormats = &colour;
    rendering.depthAttachmentFormat = depth_format;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vi;
    info.pInputAssemblyState = &ia;
    info.pViewportState = &vp;
    info.pRasterizationState = &rs;
    info.pMultisampleState = &ms;
    info.pDepthStencilState = &ds;
    info.pColorBlendState = &cb;
    info.pDynamicState = &dy;
    info.layout = g->layout;
    check(vt().vkCreateGraphicsPipelines(g->device, VK_NULL_HANDLE, 1, &info, nullptr, &p),
          "vkCreateGraphicsPipelines");
    return p;
}

VkPipeline draw_pipeline(const PipelineKey &key, VkFormat depth_format) {
    auto k = std::make_pair(key, depth_format);
    auto it = g->draw_pipelines.find(k);

    if (it != g->draw_pipelines.end()) {
        return it->second;
    }
    VkPipeline p = graphics_pipeline(key.mesh ? g->mesh_vert : g->draw_vert, g->draw_frag, key, depth_format, true, true);
    g->draw_pipelines.emplace(k, p);
    return p;
}

bool create_pipelines() {
    VkShaderModule fill_vert = module(scn_fill_vert_spv, sizeof(scn_fill_vert_spv));
    VkShaderModule fill_frag = module(scn_fill_frag_spv, sizeof(scn_fill_frag_spv));
    PipelineKey colour_fill, depth_fill;

    g->draw_vert = module(scn_draw_vert_spv, sizeof(scn_draw_vert_spv));
    g->mesh_vert = module(scn_mesh_vert_spv, sizeof(scn_mesh_vert_spv));
    g->draw_frag = module(scn_draw_frag_spv, sizeof(scn_draw_frag_spv));
    colour_fill.colour_mask = 0xF;
    depth_fill.depth_test = true;
    depth_fill.depth_write = true;
    depth_fill.depth_compare = 1;
    g->fill_colour = graphics_pipeline(fill_vert, fill_frag, colour_fill, VK_FORMAT_UNDEFINED, true, false);
    g->fill_d16 = graphics_pipeline(fill_vert, fill_frag, depth_fill, VK_FORMAT_D16_UNORM, false, false);
    g->fill_d32 = graphics_pipeline(fill_vert, fill_frag, depth_fill, VK_FORMAT_D32_SFLOAT, false, false);
    vt().vkDestroyShaderModule(g->device, fill_vert, nullptr);
    vt().vkDestroyShaderModule(g->device, fill_frag, nullptr);
    g->spill = compute_pipeline(scn_spill_comp_spv, sizeof(scn_spill_comp_spv));
    g->decode = compute_pipeline(scn_decode_comp_spv, sizeof(scn_decode_comp_spv));
    g->scan = compute_pipeline(scn_scan_comp_spv, sizeof(scn_scan_comp_spv));
    g->upload = compute_pipeline(upload_spv, sizeof(upload_spv));
    g->copy = compute_pipeline(copy_spv, sizeof(copy_spv));
    return g->fill_colour && g->fill_d16 && g->fill_d32 && g->spill && g->decode && g->scan && g->upload && g->copy &&
           g->draw_vert && g->mesh_vert && g->draw_frag;
}

bool create_samplers() {
    for (int i = 0; i < 8; i++) {
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VkFilter f = (i & 4) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

        info.magFilter = info.minFilter = f;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeV = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.maxLod = 0.0f;
        if (!check(vt().vkCreateSampler(g->device, &info, nullptr, &g->samplers[i]), "vkCreateSampler")) {
            return false;
        }
    }
    return true;
}

// ---- Descriptor sets ------------------------------------------------------------------------------
struct SetWrites {
    VkDescriptorBufferInfo buffers[6] = {};
    bool has_buffer[6] = {};
    VkDescriptorImageInfo images[3] = {};
    bool has_image[3] = {};

    void buffer(int binding, VkBuffer b, VkDeviceSize offset, VkDeviceSize range) {
        buffers[binding] = {b, offset, range};
        has_buffer[binding] = true;
    }
    void sampled(int binding, VkImageView view, VkSampler sampler) {
        images[binding - 6] = {sampler, view, VK_IMAGE_LAYOUT_GENERAL};
        has_image[binding - 6] = true;
    }
    void storage(VkImageView view) {
        images[2] = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
        has_image[2] = true;
    }
};

VkDescriptorSet make_set(const SetWrites &w) {
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkWriteDescriptorSet writes[9];
    uint32_t n = 0;

    alloc.descriptorPool = g->slots[g->current].sets;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &g->set_layout;
    if (!check(vt().vkAllocateDescriptorSets(g->device, &alloc, &set), "vkAllocateDescriptorSets")) {
        return VK_NULL_HANDLE;
    }
    for (int i = 0; i < 6; i++) {
        if (w.has_buffer[i]) {
            writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[n].dstSet = set;
            writes[n].dstBinding = static_cast<uint32_t>(i);
            writes[n].descriptorCount = 1;
            writes[n].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[n].pBufferInfo = &w.buffers[i];
            n++;
        }
    }
    for (int i = 0; i < 3; i++) {
        if (w.has_image[i]) {
            writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[n].dstSet = set;
            writes[n].dstBinding = static_cast<uint32_t>(6 + i);
            writes[n].descriptorCount = 1;
            writes[n].descriptorType =
                i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[n].pImageInfo = &w.images[i];
            n++;
        }
    }
    vt().vkUpdateDescriptorSets(g->device, n, writes, 0, nullptr);
    return set;
}

void bind_set(VkPipelineBindPoint point, VkDescriptorSet set) {
    vt().vkCmdBindDescriptorSets(cmd(), point, g->layout, 0, 1, &set, 0, nullptr);
}

// ---- Slots ----------------------------------------------------------------------------------------
bool begin() {
    Slot &slot = g->slots[g->current];
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};

    if (g->given == g->current) {
        g->given = -1; // (not taken: its picture is about to be drawn over)
    }
    slot.has_picture = false;
    slot.readback = Readback::none;

    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vt().vkResetCommandPool(g->device, slot.pool, 0), "vkResetCommandPool") ||
        !check(vt().vkResetDescriptorPool(g->device, slot.sets, 0), "vkResetDescriptorPool") ||
        !check(vt().vkBeginCommandBuffer(slot.cmd, &info), "vkBeginCommandBuffer")) {
        return false;
    }
    gs_gpu_time_begin(g->gpu_time, g->current, slot.cmd);
    return true;
}

// The slot's work done: its picture the one to give, what it let go of destroyed
void retire(Slot &slot, int index) {
    if (!slot.in_flight) {
        return;
    }
    check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    slot.in_flight = false;
    gs_gpu_time_collect(g->gpu_time, index);
    for (Image &im : slot.garbage) {
        destroy_image(im);
    }
    slot.garbage.clear();
    if (slot.has_picture) {
        g->given = index;
    }
}

void submit() {
    Slot &slot = g->slots[g->current];
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};

    gs_gpu_time_end(g->gpu_time, g->current, slot.cmd);
    if (!check(vt().vkEndCommandBuffer(slot.cmd), "vkEndCommandBuffer")) {
        return;
    }
    info.commandBufferCount = 1;
    info.pCommandBuffers = &slot.cmd;
    check(vt().vkResetFences(g->device, 1, &slot.fence), "vkResetFences");
    if (check(vt().vkQueueSubmit(g->queue, 1, &info, slot.fence), "vkQueueSubmit")) {
        slot.in_flight = true;
    }
    g->current = (g->current + 1) % slot_count;
    retire(g->slots[g->current], g->current);
}

// ---- The arena: the slot's host-written buffer --------------------------------------------------------
struct Arena {
    Buffer *buffer;
    VkDeviceSize used = 0;

    VkDeviceSize put(const void *data, VkDeviceSize bytes) {
        VkDeviceSize at = (used + arena_align - 1) / arena_align * arena_align;
        if (bytes != 0) {
            std::memcpy(static_cast<uint8_t *>(buffer->mapped) + at, data, bytes);
        }
        used = at + bytes;
        return at;
    }
};

VkDeviceSize align_up(VkDeviceSize v) {
    return (v + arena_align - 1) / arena_align * arena_align;
}

// What the scene puts in the arena, at most
VkDeviceSize arena_bytes(const Scene &s) {
    VkDeviceSize n = align_up(s.vertices.size() * sizeof(Vertex)) + align_up(s.block_bytes.size()) +
                     align_up(s.mesh_matrices.size() * sizeof(MeshMatrices));
    for (const TextureMake &t : s.textures) {
        n += align_up(t.rgba.size() * 4) + align_up(512 * 4);
    }
    for (const GpuUpload &u : s.uploads) {
        n += align_up(u.data.size() + 8);
    }
    n += (s.block_lists.size() + 1) * align_up(mask_words * 4);
    return n + arena_align * 8;
}

bool ensure_arena(Slot &slot, VkDeviceSize bytes) {
    if (slot.arena.size >= bytes) {
        return true;
    }
    destroy_buffer(slot.arena);
    VkDeviceSize size = 1u << 20;
    while (size < bytes) {
        size *= 2;
    }
    return create_buffer(slot.arena, size,
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                             VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         Host::writes);
}

// ---- Stand-ins (StandIns, above) ------------------------------------------------------------------

VkImageUsageFlags stand_in_usage(VkFormat format) {
    const VkImageUsageFlags both = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return format == colour_format ? both | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                                   : both | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
}

// An image of that size and format in the general layout, its content any: from the spares, else made. Its image is
// VK_NULL_HANDLE when none could be made.
Image take_stand_in(StandIns &s, uint32_t width, uint32_t height, VkFormat format) {
    for (size_t i = 0; i < s.spare.size(); i++) {
        const Image &im = s.spare[i];
        if (im.width == width && im.height == height && im.format == format) {
            Image found = im;
            s.spare.erase(s.spare.begin() + static_cast<std::ptrdiff_t>(i));
            s.taken.push_back(found);
            return found;
        }
    }
    Image im;
    if (!create_image(im, width, height, format, stand_in_usage(format))) {
        destroy_image(im);
        return Image();
    }
    to_general(im, false);
    s.taken.push_back(im);
    return im;
}

// The whole of one image into another of the same size and format (both general)
void copy_whole(const Image &from, const Image &to) {
    VkImageCopy region{};
    VkImageAspectFlags aspect = from.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource = {aspect, 0, 0, 1};
    region.dstSubresource = {aspect, 0, 0, 1};
    region.extent = {from.width, from.height, 1};
    vt().vkCmdCopyImage(cmd(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
}

// A stand-in for each surface the frame's steps write (draws' targets, fills), as the frame left it, and for the GPU's
// copy of GS memory; false when one could not be made
bool make_stand_ins(StandIns &s, const Scene &frame) {
    std::vector<uint32_t> written;
    for (const Step &step : frame.steps) {
        if (step.kind == Step::Kind::draw) {
            written.push_back(frame.draws[step.index].colour);
            written.push_back(frame.draws[step.index].depth);
        } else if (step.kind == Step::Kind::fill) {
            written.push_back(step.surface);
        }
    }
    if (s.vram.buffer == VK_NULL_HANDLE &&
        !create_buffer(s.vram, GS_VRAM_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       Host::none)) {
        destroy_buffer(s.vram);
        return false;
    }
    VkBufferCopy whole{0, 0, GS_VRAM_BYTES};
    vt().vkCmdCopyBuffer(cmd(), g->vram.buffer, s.vram.buffer, 1, &whole);
    for (uint32_t id : written) {
        auto live = g->surfaces.find(id);
        if (live == g->surfaces.end() || s.surfaces.count(id) != 0) {
            continue;
        }
        SurfaceImages stand_in;
        stand_in.desc = live->second.desc;
        stand_in.image = take_stand_in(s, live->second.image.width, live->second.image.height, live->second.image.format);
        if (stand_in.image.image == VK_NULL_HANDLE) {
            return false;
        }
        copy_whole(live->second.image, stand_in.image);
        s.surfaces.emplace(id, stand_in);
    }
    return true;
}

// The picture between recorded: its images kept for the next one, the spares it did not take let go of
void put_back_stand_ins(StandIns &s) {
    Slot &slot = g->slots[g->current];
    slot.garbage.insert(slot.garbage.end(), s.spare.begin(), s.spare.end());
    s.spare = std::move(s.taken);
    s.taken.clear();
    s.surfaces.clear();
    s.textures.clear();
}

void destroy_stand_ins(StandIns &s) {
    for (Image &im : s.spare) {
        destroy_image(im);
    }
    for (Image &im : s.taken) {
        destroy_image(im);
    }
    destroy_buffer(s.vram);
    s = StandIns();
}

// ---- Recording a scene --------------------------------------------------------------------------
struct Recorder {
    Arena arena;
    StandIns *stand_ins = nullptr; // drawing a picture between: what the steps write goes into these
    VkDeviceSize vertices_at = 0, block_bytes_at = 0, matrices_at = 0, matrices_bytes = 0;
    size_t block_bytes_used = 0;
    bool in_pass = false;
    uint32_t pass_colour = no_surface, pass_depth = no_surface;
    GpuWork work = GPU_WORK_KINDS;
    std::unordered_map<uint64_t, VkDescriptorSet> draw_sets;
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet bound_set = VK_NULL_HANDLE;

    // a surface's images: its stand-in's in a picture between, else the surface's own; nullptr when there are none
    SurfaceImages *surface(uint32_t id) {
        if (stand_ins != nullptr) {
            auto it = stand_ins->surfaces.find(id);
            if (it != stand_ins->surfaces.end()) {
                return &it->second;
            }
        }
        auto it = g->surfaces.find(id);
        return it != g->surfaces.end() ? &it->second : nullptr;
    }

    const Image *texture(uint32_t id) {
        if (stand_ins != nullptr) {
            auto it = stand_ins->textures.find(id);
            if (it != stand_ins->textures.end()) {
                return &it->second;
            }
        }
        auto it = g->textures.find(id);
        return it != g->textures.end() ? &it->second : nullptr;
    }

    VkBuffer vram() const {
        return stand_ins != nullptr ? stand_ins->vram.buffer : g->vram.buffer;
    }

    void kind(GpuWork w) {
        if (w != work) {
            gs_gpu_time_work(g->gpu_time, g->current, cmd(), w);
            work = w;
        }
    }

    void end_pass() {
        if (in_pass) {
            vt().vkCmdEndRendering(cmd());
            in_pass = false;
            barrier();
        }
    }

    void begin_pass(uint32_t colour, uint32_t depth) {
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        VkRenderingAttachmentInfo c{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingAttachmentInfo d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        SurfaceImages &cs = *surface(colour);

        c.imageView = cs.image.view;
        c.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        c.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.renderArea = {{0, 0}, {cs.image.width, cs.image.height}};
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &c;
        if (depth != no_surface) {
            SurfaceImages &zs = *surface(depth);
            d.imageView = zs.image.view;
            d.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            d.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            info.pDepthAttachment = &d;
            info.renderArea.extent.width = std::min(info.renderArea.extent.width, zs.image.width);
            info.renderArea.extent.height = std::min(info.renderArea.extent.height, zs.image.height);
        }
        kind(GPU_WORK_DRAW);
        vt().vkCmdBeginRendering(cmd(), &info);
        VkViewport vp{0, 0, static_cast<float>(cs.image.width), static_cast<float>(cs.image.height), 0.0f, 1.0f};
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        VkBuffer vb = g->slots[g->current].arena.buffer;
        vt().vkCmdBindVertexBuffers(cmd(), 0, 1, &vb, &vertices_at);
        in_pass = true;
        pass_colour = colour;
        pass_depth = depth;
        bound = VK_NULL_HANDLE;
        bound_set = VK_NULL_HANDLE;
    }

    VkDescriptorSet texture_set(const Draw &d) {
        VkImageView view = g->dummy.view;
        if (d.source == TextureSource::texture) {
            const Image *im = texture(d.texture);
            view = im != nullptr ? im->view : g->dummy.view;
        } else if (d.source == TextureSource::surface || d.source == TextureSource::copy) {
            if (const SurfaceImages *si = surface(d.texture)) {
                const Image &im = d.source == TextureSource::copy ? si->copy : si->image;
                view = im.view != VK_NULL_HANDLE && !im.depth ? im.view : g->dummy.view;
            }
        }
        int sampler = (d.filter == Filter::linear ? 4 : 0) | (d.clamp_u ? 2 : 0) | (d.clamp_v ? 1 : 0);
        uint64_t key = reinterpret_cast<uint64_t>(view) * 8 + static_cast<uint64_t>(sampler);
        auto it = draw_sets.find(key);
        if (it != draw_sets.end()) {
            return it->second;
        }
        SetWrites w;
        w.sampled(6, view, g->samplers[sampler]);
        if (matrices_bytes != 0) {
            w.buffer(0, arena.buffer->buffer, matrices_at, matrices_bytes); // (the meshes': scn_mesh.vert)
        }
        VkDescriptorSet set = make_set(w);
        draw_sets.emplace(key, set);
        return set;
    }

    void draw(const Scene &s, size_t step_index) {
        const Draw &d = s.draws[s.steps[step_index].index];
        const SurfaceImages *colour = surface(d.colour);

        if (colour == nullptr || d.vertex_count == 0 || (d.depth != no_surface && surface(d.depth) == nullptr)) {
            return;
        }
        if (!in_pass || pass_colour != d.colour || (d.depth != no_surface && d.depth != pass_depth)) {
            end_pass();
            // the pass's depth: the first one its run of draws into this colour surface uses
            uint32_t depth = d.depth;
            for (size_t i = step_index; depth == no_surface && i < s.steps.size(); i++) {
                if (s.steps[i].kind != Step::Kind::draw || s.draws[s.steps[i].index].colour != d.colour) {
                    break;
                }
                depth = s.draws[s.steps[i].index].depth;
            }
            begin_pass(d.colour, surface(depth) != nullptr ? depth : no_surface);
        }
        VkFormat depth_format = pass_depth != no_surface ? surface(pass_depth)->image.format : VK_FORMAT_UNDEFINED;
        VkPipeline p = draw_pipeline(d.pipeline, depth_format);
        if (p != bound) {
            vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, p);
            bound = p;
        }
        VkDescriptorSet set = texture_set(d);
        if (set != bound_set) {
            bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, set);
            bound_set = set;
        }
        const Image &target = colour->image;
        int32_t x0 = d.scissor[0] * static_cast<int32_t>(g->scale), y0 = d.scissor[1] * static_cast<int32_t>(g->scale);
        int32_t x1 = (d.scissor[2] + 1) * static_cast<int32_t>(g->scale);
        int32_t y1 = (d.scissor[3] + 1) * static_cast<int32_t>(g->scale);
        x1 = std::min(x1, static_cast<int32_t>(target.width));
        y1 = std::min(y1, static_cast<int32_t>(target.height));
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        VkRect2D sc{{x0, y0}, {static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)}};
        vt().vkCmdSetScissor(cmd(), 0, 1, &sc);
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(DrawConstants), &d.constants);
        vt().vkCmdDraw(cmd(), d.vertex_count, 1, d.first_vertex, 0);
    }

    VkDeviceSize put_mask(std::span<const uint32_t> blocks) {
        uint32_t mask[mask_words] = {};
        for (uint32_t b : blocks) {
            mask[(b % block_count) >> 5] |= 1u << (b & 31u);
        }
        return arena.put(mask, sizeof(mask));
    }

    void blocks_to_gpu(const Scene &s, const Step &step) {
        const std::vector<uint32_t> &blocks = s.block_lists[step.index];
        std::vector<VkBufferCopy> regions;

        for (size_t i = 0; i < blocks.size(); i++) {
            VkDeviceSize src = block_bytes_at + (block_bytes_used + i) * GS_BLOCK_BYTES;
            VkDeviceSize dst = static_cast<VkDeviceSize>(blocks[i]) * GS_BLOCK_BYTES;
            if (!regions.empty() && regions.back().srcOffset + regions.back().size == src &&
                regions.back().dstOffset + regions.back().size == dst) {
                regions.back().size += GS_BLOCK_BYTES;
            } else {
                regions.push_back({src, dst, GS_BLOCK_BYTES});
            }
        }
        block_bytes_used += blocks.size();
        kind(GPU_WORK_UPLOAD);
        vt().vkCmdCopyBuffer(cmd(), g->slots[g->current].arena.buffer, vram(),
                             static_cast<uint32_t>(regions.size()), regions.data());
        barrier();
    }

    void fill(const Scene &s, const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        VkDeviceSize mask_at = put_mask(s.block_lists[step.index]);
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(3, g->slots[g->current].arena.buffer, mask_at, mask_words * 4);
        VkDescriptorSet set = make_set(w);
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = si.image.view;
        a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.renderArea = {{0, 0}, {si.image.width, si.image.height}};
        info.layerCount = 1;
        if (si.image.depth) {
            info.pDepthAttachment = &a;
        } else {
            info.colorAttachmentCount = 1;
            info.pColorAttachments = &a;
        }
        struct {
            uint32_t base, width_64, psm, scale;
            float depth_scale;
            uint32_t depth;
        } c{si.desc.base, si.desc.width_64, si.desc.psm, g->scale,
            1.0f / static_cast<float>(si.desc.psm == GS_PSMZ32 ? 4294967295.0 : si.desc.psm == GS_PSMZ24 ? 16777215.0 : 65535.0),
            si.image.depth ? 1u : 0u};
        kind(GPU_WORK_COPY);
        vt().vkCmdBeginRendering(cmd(), &info);
        VkViewport vp{0, 0, static_cast<float>(si.image.width), static_cast<float>(si.image.height), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, {si.image.width, si.image.height}};
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        vt().vkCmdSetScissor(cmd(), 0, 1, &sc);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                               !si.image.depth                              ? g->fill_colour
                               : si.image.format == VK_FORMAT_D16_UNORM ? g->fill_d16
                                                                        : g->fill_d32);
        bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, set);
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
        vt().vkCmdDraw(cmd(), 3, 1, 0, 0);
        vt().vkCmdEndRendering(cmd());
        barrier();
    }

    void spill(const Scene &s, const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        VkDeviceSize mask_at = put_mask(s.block_lists[step.index]);
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(3, g->slots[g->current].arena.buffer, mask_at, mask_words * 4);
        w.sampled(6, si.image.view, g->samplers[3]);
        struct {
            uint32_t base, width_64, psm, scale;
            float depth_max;
            uint32_t depth, width, height;
        } c{si.desc.base, si.desc.width_64, si.desc.psm, g->scale,
            static_cast<float>(si.desc.psm == GS_PSMZ32 ? 4294967295.0 : si.desc.psm == GS_PSMZ24 ? 16777215.0 : 65535.0),
            si.image.depth ? 1u : 0u, si.desc.width, si.desc.height};
        kind(GPU_WORK_COPY);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->spill);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
        vt().vkCmdDispatch(cmd(), (si.desc.width + 7) / 8, (si.desc.height + 7) / 8, 1);
        barrier();
    }

    void gpu_upload(const Scene &s, const Step &step) {
        const GpuUpload &u = s.uploads[step.index];
        VkDeviceSize at = arena.put(u.data.data(), u.data.size());
        static const uint8_t past_end[8] = {};
        arena.put(past_end, sizeof(past_end)); // (the shader may read a word past the end)
        auto field = [](uint64_t v, int lo, int bits) { return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1)); };
        uint32_t c[8] = {field(u.bitbltbuf, 32, 14), field(u.bitbltbuf, 48, 6), field(u.bitbltbuf, 56, 6),
                         field(u.trxpos, 32, 11),   field(u.trxpos, 48, 11),   field(u.trxreg, 0, 12),
                         field(u.trxreg, 0, 12) * field(u.trxreg, 32, 12), 0};
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(4, g->slots[g->current].arena.buffer, at, align_up(u.data.size() + 8));
        if (c[5] == 0) {
            return;
        }
        kind(GPU_WORK_UPLOAD);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->upload);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (c[6] + 63) / 64, 1, 1);
        barrier();
    }

    void local_copy(const Scene &s, const Step &step) {
        const LocalCopy &l = s.copies[step.index];
        auto field = [](uint64_t v, int lo, int bits) { return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1)); };
        uint32_t c[12] = {field(l.bitbltbuf, 0, 14),  field(l.bitbltbuf, 16, 6), field(l.bitbltbuf, 24, 6),
                          field(l.trxpos, 0, 11),     field(l.trxpos, 16, 11),   field(l.bitbltbuf, 32, 14),
                          field(l.bitbltbuf, 48, 6),  field(l.bitbltbuf, 56, 6), field(l.trxpos, 32, 11),
                          field(l.trxpos, 48, 11),    field(l.trxreg, 0, 12),    field(l.trxreg, 32, 12)};
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        kind(GPU_WORK_COPY);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->copy);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (c[10] + 7) / 8, (c[11] + 7) / 8, 1);
        barrier();
    }

    // where a texture is decoded to: in a picture between a stand-in of it
    const Image *decode_target(const TextureMake &t) {
        if (stand_ins == nullptr || g->textures.count(t.texture) == 0) {
            return texture(t.texture);
        }
        auto it = stand_ins->textures.find(t.texture);
        if (it == stand_ins->textures.end()) {
            Image im = take_stand_in(*stand_ins, t.width, t.height, colour_format);
            if (im.image == VK_NULL_HANDLE) {
                return nullptr;
            }
            it = stand_ins->textures.emplace(t.texture, im).first;
        }
        return &it->second;
    }

    void texture_decode(const Scene &s, const Step &step) {
        const TextureMake &t = s.textures[step.index];
        const Image *target = decode_target(t);
        if (target == nullptr) {
            return;
        }
        uint32_t clut[512];
        for (int i = 0; i < 512; i++) {
            clut[i] = t.clut[static_cast<size_t>(i)];
        }
        VkDeviceSize at = arena.put(clut, sizeof(clut));
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(2, g->slots[g->current].arena.buffer, at, sizeof(clut));
        w.storage(target->view);
        const TextureFormat &f = t.format;
        uint32_t c[8] = {f.tbp, f.tbw, f.psm, t.width, t.height, f.cpsm, f.csa,
                         f.ta0 | f.ta1 << 8 | (f.aem ? 1u << 16 : 0u)};
        kind(GPU_WORK_CLUT);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->decode);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (t.width + 7) / 8, (t.height + 7) / 8, 1);
        barrier();
    }

    void feedback_copy(const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        if (si.copy.image == VK_NULL_HANDLE && stand_ins != nullptr && stand_ins->surfaces.count(step.surface) != 0) {
            si.copy = take_stand_in(*stand_ins, si.image.width, si.image.height, si.image.format);
            if (si.copy.image == VK_NULL_HANDLE) {
                return;
            }
        } else if (si.copy.image == VK_NULL_HANDLE) {
            if (!create_image(si.copy, si.image.width, si.image.height, si.image.format,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
                destroy_image(si.copy);
                return;
            }
            to_general(si.copy, false);
        }
        VkImageCopy region{};
        VkImageAspectFlags aspect = si.image.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        region.srcSubresource = {aspect, 0, 0, 1};
        region.dstSubresource = {aspect, 0, 0, 1};
        region.extent = {si.image.width, si.image.height, 1};
        kind(GPU_WORK_COPY);
        vt().vkCmdCopyImage(cmd(), si.image.image, VK_IMAGE_LAYOUT_GENERAL, si.copy.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                            &region);
        barrier();
    }
};

void make_surface(uint32_t id, const SurfaceDesc &desc) {
    SurfaceImages si;
    VkFormat format = !desc.depth                                           ? colour_format
                      : (desc.psm == GS_PSMZ16 || desc.psm == GS_PSMZ16S) ? VK_FORMAT_D16_UNORM
                                                                          : VK_FORMAT_D32_SFLOAT;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              (desc.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                          : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);

    si.desc = desc;
    if (!create_image(si.image, desc.width * g->scale, desc.height * g->scale, format, usage)) {
        destroy_image(si.image);
        return;
    }
    to_general(si.image, true);
    g->surfaces[id] = si;
}

void drop_surface(uint32_t id) {
    auto it = g->surfaces.find(id);
    if (it == g->surfaces.end()) {
        return;
    }
    Slot &slot = g->slots[g->current];
    slot.garbage.push_back(it->second.image);
    if (it->second.copy.image != VK_NULL_HANDLE) {
        slot.garbage.push_back(it->second.copy);
    }
    g->surfaces.erase(it);
}

// The textures the scene makes: images, the CPU's texels copied in
void make_textures(Recorder &r, const Scene &s) {
    std::vector<VkImageMemoryBarrier> none;
    bool any_copy = false;

    for (const TextureMake &t : s.textures) {
        Image im;
        VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  (t.rgba.empty() ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
        if (!create_image(im, t.width, t.height, colour_format, usage)) {
            destroy_image(im);
            continue;
        }
        to_general(im, false);
        if (!t.rgba.empty()) {
            VkDeviceSize at = r.arena.put(t.rgba.data(), t.rgba.size() * 4);
            VkBufferImageCopy region{};
            region.bufferOffset = at;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {t.width, t.height, 1};
            r.kind(GPU_WORK_UPLOAD);
            vt().vkCmdCopyBufferToImage(cmd(), g->slots[g->current].arena.buffer, im.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                                        &region);
            any_copy = true;
        }
        g->textures[t.texture] = im;
    }
    if (any_copy) {
        barrier();
    }
}

// What a slot reads back with its work, for what its vsync asked
Readback planned_readback(unsigned want) {
    if (want & PORT_GS_PIXELS) {
        return Readback::full;
    }
    if (want & PORT_GS_SMALL) {
        return g->scale > 1 ? Readback::small : Readback::full;
    }
    return Readback::none;
}

// The slot's pixels read back after its picture is drawn (the picture in the general layout, written by the scanout)
void record_readback(Slot &slot) {
    if (slot.readback == Readback::none) {
        return;
    }
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_TRANSFER_READ_BIT);
    if (slot.readback == Readback::full) {
        slot.read_width = slot.width;
        slot.read_height = slot.height;
        copy_to_buffer(cmd(), slot.picture, VK_IMAGE_LAYOUT_GENERAL, slot.width, slot.height, slot.pixels.buffer);
    } else {
        VkImageBlit blit{};
        slot.read_width = slot.width / g->scale;
        slot.read_height = slot.height / g->scale;
        blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(slot.width), static_cast<int32_t>(slot.height), 1};
        blit.dstOffsets[1] = {static_cast<int32_t>(slot.read_width), static_cast<int32_t>(slot.read_height), 1};
        vt().vkCmdBlitImage(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, slot.small.image,
                            VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
        image_barrier(cmd(), slot.small.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_ACCESS_TRANSFER_READ_BIT);
        copy_to_buffer(cmd(), slot.small, VK_IMAGE_LAYOUT_GENERAL, slot.read_width, slot.read_height,
                       slot.pixels.buffer);
    }
    to_host(cmd());
}

// The picture as the PCRTC reads it out, into the slot's picture image (and its pixels, when asked for)
void record_picture(Recorder &r, Slot &slot, const Scanout &scan, unsigned want) {
    static bool said_too_big = false;
    uint32_t w = scan.width * g->scale, h = scan.height * g->scale;

    if (w == 0 || h == 0) {
        return;
    }
    if (w >= picture_side || h >= picture_side) {
        if (!said_too_big) {
            std::fprintf(stderr, "[port] scene renderer: a %ux%u picture is more than it shows (%u): none shown\n", w,
                         h, picture_side - 1);
            said_too_big = true;
        }
        return;
    }
    struct {
        uint32_t width, height, pmode, bgcolor, scale, pad[3];
        uint32_t c[2][8];
    } c{};
    SetWrites wr;
    c.width = w;
    c.height = h;
    c.pmode = scan.pmode;
    c.bgcolor = scan.bgcolor;
    c.scale = g->scale;
    for (int i = 0; i < 2; i++) {
        const Scanout::Circuit &sc = scan.c[i];
        VkImageView view = g->dummy.view;
        const SurfaceImages *si = r.surface(sc.surface);
        if (sc.enabled && si != nullptr) {
            view = si->image.view;
            c.c[i][0] = 1;
        }
        c.c[i][1] = sc.dbx;
        c.c[i][2] = sc.dby;
        c.c[i][3] = sc.out_x;
        c.c[i][4] = sc.out_y;
        c.c[i][5] = sc.y_shift ? 1 : 0;
        c.c[i][6] = sc.ct24 ? 1 : sc.ct16 ? 2 : 0;
        wr.sampled(6 + i, view, g->samplers[3]);
    }
    wr.storage(slot.picture.view);
    r.kind(GPU_WORK_SCANOUT);
    // (its last picture's readers, the window's draws and a late readback, done first; what it held is not kept)
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->scan);
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
    vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
    vt().vkCmdDispatch(cmd(), (w + 1 + 7) / 8, (h + 1 + 7) / 8, 1); // (the edge repeated: a column and a row more)
    slot.has_picture = true;
    slot.width = w;
    slot.height = h;
    slot.readback = planned_readback(want);
    record_readback(slot);
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

// The scene's steps (put_scene first)
void record_steps(Recorder &r, const Scene &s) {
    // STA_SCENE_STEPS=N (developers): each scene's first N steps only, to see what a step does to the picture
    static const char *steps_env = std::getenv("STA_SCENE_STEPS");
    size_t step_count = steps_env != nullptr ? std::min<size_t>(s.steps.size(), std::strtoull(steps_env, nullptr, 10))
                                             : s.steps.size();
    for (size_t i = 0; i < step_count; i++) {
        const Step &step = s.steps[i];
        if (step.kind == Step::Kind::draw) {
            r.draw(s, i);
            continue;
        }
        r.end_pass();
        switch (step.kind) {
        case Step::Kind::blocks_to_gpu: r.blocks_to_gpu(s, step); break;
        case Step::Kind::gpu_upload: r.gpu_upload(s, step); break;
        case Step::Kind::spill: r.spill(s, step); break;
        case Step::Kind::fill: r.fill(s, step); break;
        case Step::Kind::local_copy: r.local_copy(s, step); break;
        case Step::Kind::texture_decode: r.texture_decode(s, step); break;
        case Step::Kind::feedback_copy: r.feedback_copy(step); break;
        case Step::Kind::draw: break;
        }
    }
    r.end_pass();
}

// The arena's part every recording of the scene puts there first, its meshes placed by `matrices` (the scene's own,
// or moved for a picture between)
void put_scene(Recorder &r, const Scene &s, const std::vector<MeshMatrices> &matrices) {
    r.vertices_at = r.arena.put(s.vertices.data(), s.vertices.size() * sizeof(Vertex));
    r.matrices_bytes = matrices.size() * sizeof(MeshMatrices);
    r.matrices_at = r.arena.put(matrices.data(), r.matrices_bytes);
    r.block_bytes_at = r.arena.put(s.block_bytes.data(), s.block_bytes.size());
}

void record_scene(const Scene &s, const Scanout &scan, unsigned want) {
    Slot &slot = g->slots[g->current];
    Recorder r;

    r.arena.buffer = &slot.arena;
    for (const auto &[id, desc] : s.surfaces_made) {
        make_surface(id, desc);
    }
    if (!s.surfaces_made.empty()) {
        barrier();
    }
    put_scene(r, s, s.mesh_matrices);
    make_textures(r, s);
    record_steps(r, s);
    record_picture(r, slot, scan, want);
}

// What was let go of, destroyed once the current slot's work is done
void drop(const Drops &drops) {
    Slot &slot = g->slots[g->current];
    for (uint32_t id : drops.textures) {
        auto it = g->textures.find(id);
        if (it != g->textures.end()) {
            slot.garbage.push_back(it->second);
            g->textures.erase(it);
        }
    }
    for (uint32_t id : drops.surfaces) {
        drop_surface(id);
    }
}

// STA_SCENE_TRACE=V (developers): vblank V's scene's steps on stderr
void trace(const Scene &s, const Scanout &scan) {
    static const char *const kinds[] = {"draw", "blocks_to_gpu", "gpu_upload", "spill", "fill", "local_copy",
                                        "texture_decode", "feedback_copy"};
    static const char *const sources[] = {"-", "texture", "surface", "copy"};
    for (const auto &[id, si] : g->surfaces) {
        const SurfaceDesc &d = si.desc;
        std::fprintf(stderr, "surface %u: base %u fbw %u psm %02x %ux%u%s\n", id, d.base, d.width_64, d.psm, d.width,
                     d.height, d.depth ? " depth" : "");
    }
    for (const auto &[id, d] : s.surfaces_made) {
        std::fprintf(stderr, "made surface %u: base %u fbw %u psm %02x %ux%u%s\n", id, d.base, d.width_64, d.psm, d.width,
                     d.height, d.depth ? " depth" : "");
    }
    for (const Step &st : s.steps) {
        if (st.kind != Step::Kind::draw) {
            size_t n = st.kind == Step::Kind::blocks_to_gpu || st.kind == Step::Kind::spill || st.kind == Step::Kind::fill
                           ? s.block_lists[st.index].size()
                           : 0;
            std::fprintf(stderr, "%s surface %d blocks %zu (first %u)", kinds[static_cast<int>(st.kind)],
                         static_cast<int>(st.surface), n, n ? s.block_lists[st.index][0] : 0);
            if (st.kind == Step::Kind::texture_decode) {
                const TextureFormat &f = s.textures[st.index].format;
                std::fprintf(stderr, ": tbp %u tbw %u psm %02x %ux%u", f.tbp, f.tbw, f.psm, f.width, f.height);
            }
            std::fprintf(stderr, "\n");
            continue;
        }
        const Draw &d = s.draws[st.index];
        std::fprintf(stderr,
                     "draw c%d z%d verts %u flags %03x tex %08x src %s %d blend %d/%d/%d zt %d zw %d zc %d mask %x "
                     "sc %d,%d-%d,%d\n",
                     static_cast<int>(d.colour), static_cast<int>(d.depth), d.vertex_count, d.constants.flags,
                     d.constants.tex, sources[static_cast<int>(d.source)], static_cast<int>(d.texture),
                     d.pipeline.blend.enable, static_cast<int>(d.pipeline.blend.dest),
                     static_cast<int>(d.pipeline.blend.op), d.pipeline.depth_test, d.pipeline.depth_write,
                     d.pipeline.depth_compare, d.pipeline.colour_mask, d.scissor[0], d.scissor[1], d.scissor[2],
                     d.scissor[3]);
    }
    const BuildStats &b = g->builder->stats();
    std::fprintf(stderr,
                 "totals: prims %llu (meshes' %llu, %llu of them clipped) draws %llu fills %llu spills %llu to_gpu %llu gpu_uploads %llu textures cpu %llu "
                 "gpu %llu reused %llu feedback %llu uploads skipped %llu done %llu (%llu KB)\n",
                 (unsigned long long)b.prims, (unsigned long long)b.mesh_prims,
                 (unsigned long long)b.mesh_prims_clipped, (unsigned long long)b.draws, (unsigned long long)b.fills,
                 (unsigned long long)b.spills, (unsigned long long)b.blocks_to_gpu, (unsigned long long)b.gpu_uploads,
                 (unsigned long long)b.textures_cpu, (unsigned long long)b.textures_gpu,
                 (unsigned long long)b.textures_reused, (unsigned long long)b.feedback_copies,
                 (unsigned long long)b.uploads_skipped, (unsigned long long)b.uploads_done,
                 (unsigned long long)(b.upload_bytes / 1024));
    std::fprintf(stderr, "scanout %ux%u: circuit 2 surface %d (%u,%u)\n", scan.width, scan.height,
                 static_cast<int>(scan.c[1].surface), scan.c[1].dbx, scan.c[1].dby);
}

// ---- The front end's calls -------------------------------------------------------------------------
void back_draw(void *, const GsPrim *prim) {
    g->builder->draw(*prim);
}
void back_upload(void *, const GsUpload *u) {
    g->builder->upload(*u);
}
void back_copy(void *, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    g->builder->copy(bitbltbuf, trxpos, trxreg);
}
void back_load_clut(void *, uint64_t tex0, uint64_t texclut) {
    g->builder->load_clut(tex0, texclut);
}

void scene_close();

// A slot's picture image, the smaller one for readback at the GS's size, and the buffer read back into
bool create_picture(Slot &slot) {
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const uint32_t small_side = (picture_side + g->scale - 1) / g->scale;

    return create_image(slot.picture, picture_side, picture_side, colour_format, usage) &&
           (g->scale == 1 || create_image(slot.small, small_side, small_side, colour_format,
                                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) &&
           create_buffer(slot.pixels, static_cast<VkDeviceSize>(PORT_GS_FRAME_PIXELS) * 4,
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT, Host::reads);
}

// (at open) the picture black, in the layout it has between vblanks; the smaller one general
void clear_picture(Slot &slot) {
    VkClearColorValue black{};
    VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    black.float32[3] = 1.0f;
    vt().vkCmdClearColorImage(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_SHADER_READ_BIT);
    if (slot.small.image != VK_NULL_HANDLE) {
        to_general(slot.small, false);
    }
}

bool create_late() {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};

    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool.queueFamilyIndex = g->family;
    if (!check(vt().vkCreateCommandPool(g->device, &pool, nullptr, &g->late_pool), "vkCreateCommandPool") ||
        !check(vt().vkCreateFence(g->device, &fence, nullptr, &g->late_fence), "vkCreateFence")) {
        return false;
    }
    alloc.commandPool = g->late_pool;
    alloc.commandBufferCount = 1;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    return check(vt().vkAllocateCommandBuffers(g->device, &alloc, &g->late_cmd), "vkAllocateCommandBuffers");
}

// A slot's whole picture read back now, its work done but its pixels not read with it: waits for the GPU (all the
// work submitted so far)
bool read_late(Slot &slot) {
    VkCommandBufferBeginInfo begin_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VkSubmitInfo submit_info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkCommandBuffer c = g->late_cmd;

    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vt().vkResetCommandPool(g->device, g->late_pool, 0), "vkResetCommandPool") ||
        !check(vt().vkBeginCommandBuffer(c, &begin_info), "vkBeginCommandBuffer")) {
        return false;
    }
    image_barrier(c, slot.picture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    copy_to_buffer(c, slot.picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot.width, slot.height, slot.pixels.buffer);
    image_barrier(c, slot.picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    to_host(c);
    if (!check(vt().vkEndCommandBuffer(c), "vkEndCommandBuffer") ||
        !check(vt().vkResetFences(g->device, 1, &g->late_fence), "vkResetFences")) {
        return false;
    }
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &c;
    if (!check(vt().vkQueueSubmit(g->queue, 1, &submit_info, g->late_fence), "vkQueueSubmit") ||
        !check(vt().vkWaitForFences(g->device, 1, &g->late_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences")) {
        return false;
    }
    slot.readback = Readback::full;
    slot.read_width = slot.width;
    slot.read_height = slot.height;
    return true;
}

// The given slot's picture as frame->want asks: the PORT_GS_* bits given
int give(Slot &slot, PortGsFrame *frame) {
    int gave = 0;

    if ((frame->want & PORT_GS_IMAGE) && g->swapchain) {
        frame->image.handle = reinterpret_cast<uint64_t>(slot.picture.image);
        frame->image.width = slot.width;
        frame->image.height = slot.height;
        frame->image.image_width = frame->image.image_height = picture_side;
        gave |= PORT_GS_IMAGE;
    }
    // (a renderer that cannot leave the picture on the GPU gives pixels instead)
    bool pixels = (frame->want & (PORT_GS_PIXELS | PORT_GS_SMALL)) || gave == 0;
    if (!pixels) {
        return gave;
    }
    bool need_full = (frame->want & PORT_GS_PIXELS) || gave == 0;
    if ((slot.readback == Readback::none || (need_full && slot.readback != Readback::full)) && !read_late(slot)) {
        return gave;
    }
    frame->width = slot.read_width;
    frame->height = slot.read_height;
    std::memcpy(frame->rgba, slot.pixels.mapped, static_cast<size_t>(frame->width) * frame->height * 4);
    return gave | (slot.readback == Readback::full ? PORT_GS_PIXELS : PORT_GS_SMALL);
}

int scene_open(PortGsPacing pacing, uint32_t scale) {
    static const GsBackEnd back = {nullptr, back_draw, back_upload, back_copy, back_load_clut};

    g = new VkState();
    g->pacing = pacing;
    g->scale = std::clamp(scale, 1u, 3u);
    if (!create_instance() || !pick_device() || !create_device() || !create_layout() || !create_pipelines() ||
        !create_samplers()) {
        std::fprintf(stderr, "[port] scene renderer: did not start\n");
        scene_close();
        return 0;
    }
    if (!create_buffer(g->vram, GS_VRAM_BYTES,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                           VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       Host::none) ||
        !create_buffer(g->tables, (32 + GS_SWIZZLE_TABLE_ENTRIES) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                       Host::writes)) {
        scene_close();
        return 0;
    }
    {
        auto *t = static_cast<uint32_t *>(g->tables.mapped);
        for (int l = 0; l < GS_LAYOUT_COUNT; l++) {
            const GsLayoutInfo *info = gs_layout_info(static_cast<GsLayout>(l));
            t[l * 4 + 0] = info->page_width;
            t[l * 4 + 1] = info->page_height;
            t[l * 4 + 2] = info->units_per_block;
            t[l * 4 + 3] = info->table_offset;
        }
        std::memcpy(t + 32, gs_swizzle_tables(), static_cast<size_t>(GS_SWIZZLE_TABLE_ENTRIES) * 4);
    }
    for (int i = 0; i < slot_count; i++) {
        Slot &slot = g->slots[i];
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets_per_slot * 2},
                                         {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets_per_slot * 2},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets_per_slot / 4}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};

        pool.queueFamilyIndex = g->family;
        alloc.commandBufferCount = 1;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        dp.maxSets = sets_per_slot;
        dp.poolSizeCount = 3;
        dp.pPoolSizes = sizes;
        if (!check(vt().vkCreateCommandPool(g->device, &pool, nullptr, &slot.pool), "vkCreateCommandPool") ||
            !check(vt().vkCreateFence(g->device, &fence, nullptr, &slot.fence), "vkCreateFence") ||
            !check(vt().vkCreateDescriptorPool(g->device, &dp, nullptr, &slot.sets), "vkCreateDescriptorPool")) {
            scene_close();
            return 0;
        }
        alloc.commandPool = slot.pool;
        if (!check(vt().vkAllocateCommandBuffers(g->device, &alloc, &slot.cmd), "vkAllocateCommandBuffers") ||
            !create_picture(slot) || !ensure_arena(slot, 4u << 20)) {
            scene_close();
            return 0;
        }
    }
    if (!create_late()) {
        scene_close();
        return 0;
    }
    g->front = gs_front_create(&back);
    g->builder = std::make_unique<Builder>(g->scale);
    if (g->front == nullptr) {
        scene_close();
        return 0;
    }
    // the GPU's copy of the GS's memory starts zeroed, and the dummy texture made
    if (!create_image(g->dummy, 1, 1, colour_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !begin()) {
        scene_close();
        return 0;
    }
    to_general(g->dummy, true);
    for (Slot &slot : g->slots) {
        clear_picture(slot);
    }
    vt().vkCmdFillBuffer(cmd(), g->vram.buffer, 0, VK_WHOLE_SIZE, 0);
    barrier();
    submit();
    if (g->swapchain) {
        g->shared.instance = g->instance;
        g->shared.physical_device = g->physical;
        g->shared.device = g->device;
        g->shared.queue_family = g->family;
    }
    return 1;
}

void scene_close() {
    if (g == nullptr) {
        return;
    }
    if (g->device != VK_NULL_HANDLE) {
        vt().vkDeviceWaitIdle(g->device);
        gs_gpu_time_destroy(g->gpu_time);
        if (g->pictures_between != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: %llu pictures between; batches moved %llu, cut %llu, not in the "
                         "frame before %llu\n",
                         static_cast<unsigned long long>(g->pictures_between),
                         static_cast<unsigned long long>(g->between_count.moved),
                         static_cast<unsigned long long>(g->between_count.cut),
                         static_cast<unsigned long long>(g->between_count.unpaired));
        }
        destroy_stand_ins(g->stand_ins);
        for (auto &[id, si] : g->surfaces) {
            destroy_image(si.image);
            destroy_image(si.copy);
        }
        for (auto &[id, im] : g->textures) {
            destroy_image(im);
        }
        destroy_image(g->dummy);
        for (Slot &slot : g->slots) {
            for (Image &im : slot.garbage) {
                destroy_image(im);
            }
            destroy_buffer(slot.arena);
            destroy_image(slot.picture);
            destroy_image(slot.small);
            destroy_buffer(slot.pixels);
            if (slot.sets != VK_NULL_HANDLE) {
                vt().vkDestroyDescriptorPool(g->device, slot.sets, nullptr);
            }
            if (slot.fence != VK_NULL_HANDLE) {
                vt().vkDestroyFence(g->device, slot.fence, nullptr);
            }
            if (slot.pool != VK_NULL_HANDLE) {
                vt().vkDestroyCommandPool(g->device, slot.pool, nullptr);
            }
        }
        if (g->late_fence != VK_NULL_HANDLE) {
            vt().vkDestroyFence(g->device, g->late_fence, nullptr);
        }
        if (g->late_pool != VK_NULL_HANDLE) {
            vt().vkDestroyCommandPool(g->device, g->late_pool, nullptr);
        }
        for (auto &[key, p] : g->draw_pipelines) {
            vt().vkDestroyPipeline(g->device, p, nullptr);
        }
        for (VkPipeline p : {g->fill_colour, g->fill_d16, g->fill_d32, g->spill, g->decode, g->scan, g->upload, g->copy}) {
            if (p != VK_NULL_HANDLE) {
                vt().vkDestroyPipeline(g->device, p, nullptr);
            }
        }
        for (VkShaderModule m : {g->draw_vert, g->mesh_vert, g->draw_frag}) {
            if (m != VK_NULL_HANDLE) {
                vt().vkDestroyShaderModule(g->device, m, nullptr);
            }
        }
        for (VkSampler s : g->samplers) {
            if (s != VK_NULL_HANDLE) {
                vt().vkDestroySampler(g->device, s, nullptr);
            }
        }
        if (g->layout != VK_NULL_HANDLE) {
            vt().vkDestroyPipelineLayout(g->device, g->layout, nullptr);
        }
        if (g->set_layout != VK_NULL_HANDLE) {
            vt().vkDestroyDescriptorSetLayout(g->device, g->set_layout, nullptr);
        }
        destroy_buffer(g->vram);
        destroy_buffer(g->tables);
        vt().vkDestroyDevice(g->device, nullptr);
    }
    if (g->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(g->instance, nullptr);
    }
    gs_front_destroy(g->front);
    delete g;
    g = nullptr;
}

void scene_gif(int path, const void *data, size_t bytes) {
    gs_front_gif(g->front, path, data, bytes);
}

// ---- Pictures between game frames (scn_between.h) ------------------------------------------------------------------
// In play the game draws a frame every second vblank into the buffer not shown (two buffers, swapped): the scene of
// vblank V draws frame B while A is shown, at V and V + 1; B is shown from V + 2. So at V + 1 the next picture is
// already drawn, and the picture between shows B moved half way back toward A: nothing is shown later than on the
// PS2. Holyland's frame_interp.c works out the same, for KF4.

bool has_mesh_draw(const Scene &s) {
    return std::any_of(s.draws.begin(), s.draws.end(), [](const Draw &d) { return d.pipeline.mesh; });
}

// A scene with nothing drawn or moved (what it lets go of aside: the builder lets go of textures at a vblank too)
bool sends_nothing(const Scene &s) {
    return s.steps.empty() && s.surfaces_made.empty() && s.textures.empty();
}

// The buffer the PCRTC reads out (circuit 2's, else circuit 1's)
uint32_t shown_surface(const Scanout &scan) {
    return scan.c[1].enabled ? scan.c[1].surface : scan.c[0].enabled ? scan.c[0].surface : no_surface;
}

void note_shown(const Scanout &scan) {
    uint32_t now = shown_surface(scan);
    if (now != g->shown) {
        g->shown_before = g->shown;
        g->shown = now;
    }
}

// The kept frame let go of (a scene that is no game frame came): what it dropped, dropped now
void release_frame() {
    drop(g->frame_drops);
    g->frame_drops = Drops();
    g->frame_vblank = 0;
    g->frame_interval = 0;
    g->before.instances.clear();
    g->before.matrices.clear();
}

// The scene just recorded (a game frame) kept, to be drawn again before the next; the kept one's batches become the
// frame before's. What the scene drops waits until it is let go of.
void keep_frame(uint64_t vblank) {
    drop(g->frame_drops);
    if (g->frame_vblank != 0) {
        g->before.instances = g->frame.mesh_instances;
        g->before.matrices = g->frame.mesh_matrices;
        g->frame_interval = vblank - g->frame_vblank;
    } else {
        g->before.instances.clear();
        g->before.matrices.clear();
        g->frame_interval = 0;
    }
    g->frame_drops = Drops();
    g->frame_drops.add(g->scene);
    std::swap(g->scene, g->frame);
    g->frame_vblank = vblank;
}

// The time of a vblank's picture between, from the frame shown (0) to the kept frame (1); 0 when it has none: under
// --frame-rate 60, a vblank after the kept frame and before the next is due (by the frames' own interval, 2 to 4
// vblanks), with a frame before it to move from
float between_time(uint64_t vblank) {
    if (g->frame_rate < 60 || g->frame_vblank == 0 || g->frame_interval < 2 || g->frame_interval > 4 ||
        g->before.instances.empty()) {
        return 0.0f;
    }
    uint64_t since = vblank - g->frame_vblank;
    if (since == 0 || since >= g->frame_interval) {
        return 0.0f;
    }
    return static_cast<float>(since) / static_cast<float>(g->frame_interval);
}

// The surface the kept frame's world went into, to be shown next: the buffer shown before the one shown now, drawn
// into by the frame's meshes; no_surface when there is none such
uint32_t frame_target() {
    uint32_t target = g->shown_before;
    if (target == no_surface || target == g->shown || g->surfaces.count(target) == 0) {
        return no_surface;
    }
    bool drawn = std::any_of(g->frame.draws.begin(), g->frame.draws.end(),
                             [&](const Draw &d) { return d.pipeline.mesh && d.colour == target; });
    return drawn ? target : no_surface;
}

// The kept frame drawn again with its meshes placed by `matrices`, everything it writes into stand-ins, and the
// picture made from the frame's buffer (`target`'s stand-in) where the PCRTC reads out the buffer shown now. False
// when the stand-ins could not be made.
bool record_between(Slot &slot, const Scanout &scan, unsigned want, const std::vector<MeshMatrices> &matrices,
                    uint32_t target) {
    Recorder r;
    r.arena.buffer = &slot.arena;
    r.stand_ins = &g->stand_ins;
    barrier(); // (the work before done first: the last picture between's use of the stand-ins too)
    if (!make_stand_ins(g->stand_ins, g->frame)) {
        put_back_stand_ins(g->stand_ins);
        return false;
    }
    barrier();
    put_scene(r, g->frame, matrices);
    record_steps(r, g->frame);
    Scanout shows = scan;
    for (Scanout::Circuit &c : shows.c) {
        if (c.enabled && c.surface == g->shown) {
            c.surface = target;
        }
    }
    record_picture(r, slot, shows, want);
    put_back_stand_ins(g->stand_ins);
    return true;
}

// The kept frame's matrices moved to time t, when its batches can be: empty when they cannot (no target to show, or
// a cut: more batches jumped than moved)
std::vector<MeshMatrices> moved_matrices(float t, uint32_t &target) {
    target = frame_target();
    if (target == no_surface) {
        if (std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr) {
            std::fprintf(stderr, "[port] between at vblank %llu: the frame's buffer not found (shown %d, before %d)\n",
                         static_cast<unsigned long long>(g->vblanks), static_cast<int>(g->shown),
                         static_cast<int>(g->shown_before));
        }
        return {};
    }
    BetweenCount count;
    std::vector<MeshMatrices> moved = matrices_between(g->before, g->frame, t, count);
    // STA_SCENE_BETWEEN_LOG=1 (developers): each picture between's batches
    static const bool log = std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr;
    if (log) {
        std::fprintf(stderr, "[port] between at vblank %llu, t %.2f: moved %u, cut %u, not in the frame before %u%s\n",
                     static_cast<unsigned long long>(g->vblanks), static_cast<double>(t), count.moved, count.cut,
                     count.unpaired, count.cut > count.moved ? ": a cut, none drawn" : "");
    }
    if (count.cut > count.moved) {
        return {};
    }
    g->between_count.moved += count.moved;
    g->between_count.cut += count.cut;
    g->between_count.unpaired += count.unpaired;
    return moved;
}

int scene_vsync(const uint64_t *privileged, int field_parity, PortGsFrame *frame) {
    (void)field_parity;
    port_profile_picture();
    g->builder->vblank(privileged, g->scene, g->scanout);
    if (const char *t = std::getenv("STA_SCENE_TRACE"); t != nullptr && std::strtoull(t, nullptr, 10) == g->vblanks) {
        trace(g->scene, g->scanout);
    }
    uint64_t vblank = ++g->vblanks;
    note_shown(g->scanout);
    bool game_frame = g->frame_rate >= 60 && has_mesh_draw(g->scene);
    bool nothing = sends_nothing(g->scene);
    if (!game_frame && !nothing) {
        release_frame();
    }
    float t = nothing ? between_time(vblank) : 0.0f;
    if (std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr && t == 0.0f && !game_frame) {
        std::fprintf(stderr, "[port] no between at vblank %llu: %s, kept frame %llu, interval %llu, batches before %zu\n",
                     static_cast<unsigned long long>(vblank), nothing ? "nothing sent" : "a scene that is no frame",
                     static_cast<unsigned long long>(g->frame_vblank), static_cast<unsigned long long>(g->frame_interval),
                     g->before.instances.size());
    }
    uint32_t target = no_surface;
    std::vector<MeshMatrices> moved = t > 0.0f ? moved_matrices(t, target) : std::vector<MeshMatrices>();
    unsigned want = frame != nullptr ? frame->want : 0u;
    Slot &slot = g->slots[g->current];
    VkDeviceSize arena = std::max(arena_bytes(g->scene), moved.empty() ? 0 : arena_bytes(g->frame));
    if (ensure_arena(slot, arena) && begin()) {
        if (!moved.empty() && record_between(slot, g->scanout, want, moved, target)) {
            g->pictures_between++;
        } else {
            record_scene(g->scene, g->scanout, want);
        }
        if (g->pacing == PORT_GS_PICTURE_SAME_VBLANK) {
            g->given = -1; // (only this vblank's)
            submit();
            for (int i = 0; i < slot_count; i++) {
                retire(g->slots[i], i);
            }
        } else {
            submit();
        }
    }
    if (game_frame) {
        keep_frame(vblank);
    } else if (nothing && g->frame_vblank != 0) {
        g->frame_drops.add(g->scene); // (the kept frame may still draw with them)
    } else {
        Drops drops;
        drops.add(g->scene);
        drop(drops);
    }
    if (frame == nullptr || g->given < 0) {
        return 0;
    }
    int gave = give(g->slots[g->given], frame);
    g->given = -1;
    return gave;
}

void scene_set_frame_rate(int pictures_a_second) {
    int rate = pictures_a_second >= 60 ? 60 : 30;
    if (rate != g->frame_rate) {
        std::fprintf(stderr, "[port] scene renderer: %s\n",
                     rate == 60 ? "pictures between the game's frames (60 a second)"
                                : "no pictures between the game's frames (30 a second, as the PS2)");
    }
    g->frame_rate = rate;
}

// A mesh batch: its strip to the front end as VU1 kicks it, except that the triangles VU1 leaves to its clipper are
// drawn too (the GPU clips them), and the builder told whose vertices the strip's are
void scene_mesh(const PortGsMesh *mesh) {
    static std::vector<uint8_t> strip;

    if (mesh->strip_bytes != 16 * (1 + 3 * static_cast<size_t>(mesh->count))) {
        gs_front_gif(g->front, 1, mesh->strip, mesh->strip_bytes); // (not a strip of three registers: as it is)
        return;
    }
    strip.assign(static_cast<const uint8_t *>(mesh->strip), static_cast<const uint8_t *>(mesh->strip) + mesh->strip_bytes);
    for (uint32_t i = 0; i < mesh->count; i++) {
        uint8_t *adc_byte = strip.data() + (3 + 3 * static_cast<size_t>(i)) * 16 + 13; // XYZF2's bit 111
        if (mesh->vertices[i].flags & PORT_GS_MESH_DRAWN) {
            *adc_byte &= 0x7F;
        } else {
            *adc_byte |= 0x80;
        }
    }
    g->builder->begin_mesh(*mesh, gs_front_vertex_serial(g->front));
    gs_front_gif(g->front, 1, strip.data(), strip.size());
    g->builder->end_mesh();
}

const PortGsDevice *scene_device() {
    return g != nullptr && g->swapchain ? &g->shared : nullptr;
}

} // namespace
} // namespace scn

extern "C" const PortGsRenderer port_gs_scene = {"scene",          scn::scene_open,   scn::scene_close,
                                                 scn::scene_gif,   scn::scene_vsync,  scn::scene_device,
                                                 scn::scene_mesh,  scn::scene_set_frame_rate};
