/* The native renderer (--renderer native, port/include/port/gs_backend.h): the GS on Vulkan 1.1 compute, with no
   Granite. The front end (gs_front.c) turns GIF packets into work; this file records it as compute dispatches on
   the GS's 4 MB local memory, kept as a storage buffer in the GS's own layout (gs_swizzle.c), and reads the
   picture out at each vblank (shaders/scanout.comp).

   Primitives are drawn in batches (shaders/raster.comp): one invocation a pixel of the batch's rectangle goes
   through the batch's primitives in order, so each pixel sees them in the GS's order. A batch ends before a
   primitive that draws to other buffers, or whose texture lies where the batch draws, and before every transfer,
   copy and CLUT load. A barrier separates each dispatch from the next. Everything recorded since the last vblank is
   submitted at the vblank, with its picture read out.

   Work is recorded in three slots, each with its own command buffer, fence and third of the primitive, staging and
   picture buffers (bound by its own descriptor set, so the shaders see only their slot's). A submit hands the
   slot to the GPU and takes the oldest one back, waiting for its work if it is still running, and keeps its
   picture. The game draws a frame every two vblanks, nearly all of it in one; with three slots the GPU draws a
   frame while the game makes the next one, and each vsync gives the picture of two vblanks before
   (PORT_GS_PICTURE_LATER: one game frame late, 33 ms). With two, the GPU's work overlapped only the next vblank's
   little and the run was no faster. With PORT_GS_PICTURE_SAME_VBLANK vsync also waits for what it has just
   submitted.

   One instance, on the game's thread. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "volk.h"

#include "gs_front.h"
#include "gs_gpu_time.h"
#include "gs_swizzle.h"
#include "port/gs_backend.h"
#include "port/profile.h"
#include "port/zones.h"

#include "clut_spv.h"
#include "copy_spv.h"
#include "raster_spv.h"
#include "scanout_spv.h"
#include "upload_spv.h"

#define PRIM_WORDS 64
#define PRIM_CAPACITY 65536u
#define STAGING_BYTES (32u << 20)
#define PICTURE_BYTES ((size_t)2048 * 2048 * 4u) /* this renderer clamps both scanout axes to 2048 */
#define BATCH_MAX_PRIMS 512u
#define SLOTS 3 /* see above */
#define LAYOUT_INFO_WORDS 32u
#define CLUT_WORDS 512u

_Static_assert(sizeof(GsPrim) == (size_t)PRIM_WORDS * 4, "GsPrim is the shaders' 64 words");

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped; /* host-visible ones */
    VkDeviceSize size;
} Buffer;

enum { BIND_VRAM, BIND_TABLES, BIND_CLUT, BIND_PRIMS, BIND_STAGING, BIND_PICTURE, BIND_COUNT };
/* Who reads and writes a buffer, which decides its memory */
typedef enum { BUFFER_GPU, BUFFER_HOST_WRITES, BUFFER_HOST_READS } BufferUse;

enum { PIPE_RASTER, PIPE_UPLOAD, PIPE_COPY, PIPE_CLUT, PIPE_SCANOUT, PIPE_COUNT };

/* a range of local memory, in blocks */
typedef struct {
    uint32_t first, end;
} Blocks;

typedef struct {
    uint32_t first_prim, count;
    uint32_t x0, y0, x1, y1; /* pixels, inclusive */
    uint64_t frame, zbuf;   /* the buffers drawn to (FRAME and ZBUF without their masks) */
    Blocks fb, z;
} Batch;

typedef struct {
    uint32_t enabled, fbp, fbw, psm, dbx, dby, out_x, out_y, y_shift, pad[3];
} ScanCircuit;

typedef struct {
    uint32_t width, height, pmode, bgcolor;
    ScanCircuit c[2];
} ScanConstants;

/* A slot: what one submit needs while the GPU runs it */
typedef struct {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkDescriptorSet set;     /* its parts of the primitive, staging and picture buffers */
    int in_flight;           /* submitted and not yet taken back */
    int has_picture;         /* its work reads a picture out */
    uint32_t width, height;  /* that picture's */
} Slot;

/* The last picture read out, kept for the next vsync */
typedef struct {
    uint32_t *rgba; /* PICTURE_BYTES */
    uint32_t width, height;
    int fresh; /* not yet given to a vsync */
} Picture;

static struct VolkDeviceTable vt; /* the device's functions: paraLLEl-GS keeps its own device in volk's globals */

static struct {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    Slot slots[SLOTS];
    int current; /* the slot being recorded */
    int recording;
    PortGsPacing pacing;

    Buffer buffers[BIND_COUNT];
    VkDescriptorSetLayout set_layout;
    VkDescriptorPool descriptor_pool;
    VkPipelineLayout pipeline_layout;
    VkPipeline pipelines[PIPE_COUNT];

    GsFront *front;
    Batch batch;
    uint32_t prims_used;     /* since the last submit */
    uint32_t staging_used;   /* bytes, since the last submit */
    uint32_t upload_start;   /* the transfer being received: its first byte in staging */
    Picture picture;
    GsGpuTime *gpu_time; /* (NULL: the queue has no timestamps) */
} vk;

/* each pipeline's kind of work, for the GPU's time (gs_gpu_time.h) */
static const GpuWork pipeline_work[PIPE_COUNT] = {GPU_WORK_DRAW, GPU_WORK_UPLOAD, GPU_WORK_COPY, GPU_WORK_CLUT,
                                                  GPU_WORK_SCANOUT};

static int check(VkResult result, const char *what) {
    if (result != VK_SUCCESS) {
        fprintf(stderr, "[port] native renderer: %s failed (VkResult %d)\n", what, (int)result);
        return 0;
    }
    return 1;
}

/* ---- Device and memory ----------------------------------------------------------------------- */
static int create_instance(void) {
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};

    if (!check(volkInitialize(), "loading Vulkan")) {
        return 0;
    }
    if (volkGetInstanceVersion() < VK_API_VERSION_1_1) {
        fprintf(stderr, "[port] native renderer: Vulkan 1.1 is needed\n");
        return 0;
    }
    app.pApplicationName = "citadel";
    app.apiVersion = VK_API_VERSION_1_1;
    info.pApplicationInfo = &app;
    if (!check(vkCreateInstance(&info, NULL, &vk.instance), "vkCreateInstance")) {
        return 0;
    }
    volkLoadInstanceOnly(vk.instance);
    return 1;
}

/* A device with Vulkan 1.1 and a compute queue; a discrete GPU first. */
static int pick_device(void) {
    VkPhysicalDevice devices[16];
    uint32_t count = 16;
    int best = -1, best_score = -1;

    if (!check(vkEnumeratePhysicalDevices(vk.instance, &count, devices), "vkEnumeratePhysicalDevices") &&
        count == 0) {
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties props;
        VkQueueFamilyProperties families[16];
        uint32_t family_count = 16;
        int score;

        vkGetPhysicalDeviceProperties(devices[i], &props);
        if (props.apiVersion < VK_API_VERSION_1_1) {
            continue;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &family_count, families);
        for (uint32_t f = 0; f < family_count; f++) {
            if (!(families[f].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                continue;
            }
            score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                 : 1;
            if (score > best_score) {
                best = (int)i;
                best_score = score;
                vk.family = f;
            }
            break;
        }
    }
    if (best < 0) {
        fprintf(stderr, "[port] native renderer: no Vulkan 1.1 device with compute\n");
        return 0;
    }
    vk.physical = devices[best];
    return 1;
}

/* The device, with calibrated timestamps when it has them (the profiler's GPU lane: gs_gpu_time.h) */
static int create_device(void) {
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceProperties props;
    const char *calibrated = gs_gpu_time_extension(vk.physical);

    queue.queueFamilyIndex = vk.family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    info.enabledExtensionCount = calibrated != NULL ? 1 : 0;
    info.ppEnabledExtensionNames = &calibrated;
    if (!check(vkCreateDevice(vk.physical, &info, NULL, &vk.device), "vkCreateDevice")) {
        return 0;
    }
    volkLoadDeviceTable(&vt, vk.device);
    vt.vkGetDeviceQueue(vk.device, vk.family, 0, &vk.queue);
    vkGetPhysicalDeviceProperties(vk.physical, &props);
    fprintf(stderr, "[port] native renderer on %s\n", props.deviceName);
    vk.gpu_time = gs_gpu_time_create(&vt, vk.physical, vk.device, vk.family, SLOTS, calibrated, "GPU native");
    return 1;
}

static int find_memory(uint32_t type_bits, VkMemoryPropertyFlags want, uint32_t *index) {
    VkPhysicalDeviceMemoryProperties mem;

    vkGetPhysicalDeviceMemoryProperties(vk.physical, &mem);
    for (uint32_t i = 0; i < mem.memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & want) == want) {
            *index = i;
            return 1;
        }
    }
    return 0;
}

static int create_buffer(Buffer *b, VkDeviceSize size, BufferUse use) {
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryAllocateInfo alloc = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkMemoryRequirements req;
    const VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    int found;

    info.size = size;
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (!check(vt.vkCreateBuffer(vk.device, &info, NULL, &b->buffer), "vkCreateBuffer")) {
        return 0;
    }
    vt.vkGetBufferMemoryRequirements(vk.device, b->buffer, &req);
    alloc.allocationSize = req.size;
    switch (use) {
    case BUFFER_GPU: found = find_memory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &alloc.memoryTypeIndex); break;
    case BUFFER_HOST_WRITES: found = find_memory(req.memoryTypeBits, host, &alloc.memoryTypeIndex); break;
    default: /* the CPU reads it: cached memory if there is any (uncached reads are many times slower) */
        found = find_memory(req.memoryTypeBits, host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &alloc.memoryTypeIndex) ||
                find_memory(req.memoryTypeBits, host, &alloc.memoryTypeIndex);
        break;
    }
    if (!found) {
        fprintf(stderr, "[port] native renderer: no memory type for a buffer\n");
        return 0;
    }
    if (!check(vt.vkAllocateMemory(vk.device, &alloc, NULL, &b->memory), "vkAllocateMemory") ||
        !check(vt.vkBindBufferMemory(vk.device, b->buffer, b->memory, 0), "vkBindBufferMemory")) {
        return 0;
    }
    b->size = size;
    if (use != BUFFER_GPU && !check(vt.vkMapMemory(vk.device, b->memory, 0, size, 0, &b->mapped), "vkMapMemory")) {
        return 0;
    }
    return 1;
}

static void destroy_buffer(Buffer *b) {
    if (b->buffer != VK_NULL_HANDLE) {
        vt.vkDestroyBuffer(vk.device, b->buffer, NULL);
    }
    if (b->memory != VK_NULL_HANDLE) {
        vt.vkFreeMemory(vk.device, b->memory, NULL);
    }
    memset(b, 0, sizeof(*b));
}

/* ---- Pipelines ------------------------------------------------------------------------------- */
/* A binding's bytes for each slot: 0 for the bindings the slots share */
static VkDeviceSize slot_bytes(int binding) {
    switch (binding) {
    case BIND_PRIMS: return (VkDeviceSize)PRIM_CAPACITY * PRIM_WORDS * 4;
    case BIND_STAGING: return STAGING_BYTES;
    case BIND_PICTURE: return PICTURE_BYTES;
    default: return 0;
    }
}

/* A slot's part of a host-visible binding */
static uint8_t *slot_mapped(int binding, int slot) {
    return (uint8_t *)vk.buffers[binding].mapped + slot_bytes(binding) * (VkDeviceSize)slot;
}

static VkCommandBuffer current_cmd(void) {
    return vk.slots[vk.current].cmd;
}

static int create_descriptors(void) {
    VkDescriptorSetLayoutBinding bindings[BIND_COUNT];
    VkDescriptorSetLayoutCreateInfo layout = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkDescriptorPoolSize pool_size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, BIND_COUNT};
    VkDescriptorPoolCreateInfo pool = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    VkDescriptorSetAllocateInfo alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    VkDescriptorBufferInfo infos[BIND_COUNT];
    VkWriteDescriptorSet writes[BIND_COUNT];
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
    VkPipelineLayoutCreateInfo pipeline_layout = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

    for (uint32_t i = 0; i < BIND_COUNT; i++) {
        bindings[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                                     VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    }
    layout.bindingCount = BIND_COUNT;
    layout.pBindings = bindings;
    if (!check(vt.vkCreateDescriptorSetLayout(vk.device, &layout, NULL, &vk.set_layout), "a descriptor set layout")) {
        return 0;
    }
    pool.maxSets = SLOTS;
    pool_size.descriptorCount = BIND_COUNT * SLOTS;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &pool_size;
    if (!check(vt.vkCreateDescriptorPool(vk.device, &pool, NULL, &vk.descriptor_pool), "a descriptor pool")) {
        return 0;
    }
    alloc.descriptorPool = vk.descriptor_pool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &vk.set_layout;
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!check(vt.vkAllocateDescriptorSets(vk.device, &alloc, &vk.slots[slot].set), "a descriptor set")) {
            return 0;
        }
        for (uint32_t i = 0; i < BIND_COUNT; i++) {
            VkDeviceSize part = slot_bytes((int)i);

            infos[i] = (VkDescriptorBufferInfo){vk.buffers[i].buffer, part * (VkDeviceSize)slot,
                                                part != 0 ? part : VK_WHOLE_SIZE};
            writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstSet = vk.slots[slot].set;
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo = &infos[i];
        }
        vt.vkUpdateDescriptorSets(vk.device, BIND_COUNT, writes, 0, NULL);
    }
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &vk.set_layout;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &push;
    return check(vt.vkCreatePipelineLayout(vk.device, &pipeline_layout, NULL, &vk.pipeline_layout), "a pipeline layout");
}

static int create_pipeline(VkPipeline *out, const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo module_info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    VkShaderModule module;
    int ok;

    module_info.codeSize = bytes;
    module_info.pCode = code;
    if (!check(vt.vkCreateShaderModule(vk.device, &module_info, NULL, &module), "a shader module")) {
        return 0;
    }
    info.stage = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0,
                                                   VK_SHADER_STAGE_COMPUTE_BIT};
    info.stage.module = module;
    info.stage.pName = "main";
    info.layout = vk.pipeline_layout;
    ok = check(vt.vkCreateComputePipelines(vk.device, VK_NULL_HANDLE, 1, &info, NULL, out), "a compute pipeline");
    vt.vkDestroyShaderModule(vk.device, module, NULL);
    return ok;
}

static int create_pipelines(void) {
    return create_pipeline(&vk.pipelines[PIPE_RASTER], raster_spv, sizeof(raster_spv)) &&
           create_pipeline(&vk.pipelines[PIPE_UPLOAD], upload_spv, sizeof(upload_spv)) &&
           create_pipeline(&vk.pipelines[PIPE_COPY], copy_spv, sizeof(copy_spv)) &&
           create_pipeline(&vk.pipelines[PIPE_CLUT], clut_spv, sizeof(clut_spv)) &&
           create_pipeline(&vk.pipelines[PIPE_SCANOUT], scanout_spv, sizeof(scanout_spv));
}

/* ---- Recording ------------------------------------------------------------------------------- */
static int begin(void) {
    VkCommandBufferBeginInfo info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};

    if (vk.recording) {
        return 1;
    }
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vt.vkBeginCommandBuffer(current_cmd(), &info), "vkBeginCommandBuffer")) {
        return 0;
    }
    vt.vkCmdBindDescriptorSets(current_cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, vk.pipeline_layout, 0, 1,
                               &vk.slots[vk.current].set, 0, NULL);
    gs_gpu_time_begin(vk.gpu_time, vk.current, current_cmd());
    vk.recording = 1;
    return 1;
}

/* Each dispatch sees what the one before it wrote. */
static void barrier(void) {
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};

    b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vt.vkCmdPipelineBarrier(current_cmd(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b,
                         0, NULL, 0, NULL);
}

static void dispatch(int pipeline, const void *constants, uint32_t bytes, uint32_t x, uint32_t y) {
    if (!begin() || x == 0 || y == 0) {
        return;
    }
    gs_gpu_time_work(vk.gpu_time, vk.current, current_cmd(), pipeline_work[pipeline]);
    vt.vkCmdBindPipeline(current_cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, vk.pipelines[pipeline]);
    vt.vkCmdPushConstants(current_cmd(), vk.pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, bytes, constants);
    vt.vkCmdDispatch(current_cmd(), x, y, 1);
    barrier();
}

/* Takes a slot back from the GPU: waits for its work if it is still running, keeps its picture and reads its
   timestamps. */
static void retire(Slot *slot) {
    static ZoneId wait_zone, copy_zone;

    if (wait_zone == ZONE_NONE) {
        wait_zone = port_zone_id("native: wait for the GPU", ZONE_WAIT);
        copy_zone = port_zone_id("native: picture copied out", ZONE_WORK);
    }
    if (slot->in_flight) {
        int waited = port_zone_begin(wait_zone);

        check(vt.vkWaitForFences(vk.device, 1, &slot->fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        if (waited) {
            port_zone_end(wait_zone);
        }
        check(vt.vkResetFences(vk.device, 1, &slot->fence), "vkResetFences");
        slot->in_flight = 0;
        gs_gpu_time_collect(vk.gpu_time, (int)(slot - vk.slots));
    }
    if (slot->has_picture) {
        int copying = port_zone_begin(copy_zone);

        memcpy(vk.picture.rgba, slot_mapped(BIND_PICTURE, (int)(slot - vk.slots)),
               (size_t)slot->width * slot->height * 4);
        vk.picture.width = slot->width;
        vk.picture.height = slot->height;
        vk.picture.fresh = 1;
        slot->has_picture = 0;
        if (copying) {
            port_zone_end(copy_zone);
        }
    }
    check(vt.vkResetCommandPool(vk.device, slot->pool, 0), "vkResetCommandPool");
}

/* Hands what is recorded to the GPU and goes on in the oldest slot, taken back; the rings start again. */
static void submit(void) {
    VkSubmitInfo info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    Slot *slot = &vk.slots[vk.current];

    if (!vk.recording) {
        return;
    }
    vk.recording = 0;
    gs_gpu_time_end(vk.gpu_time, vk.current, slot->cmd);
    if (check(vt.vkEndCommandBuffer(slot->cmd), "vkEndCommandBuffer")) {
        info.commandBufferCount = 1;
        info.pCommandBuffers = &slot->cmd;
        slot->in_flight = check(vt.vkQueueSubmit(vk.queue, 1, &info, slot->fence), "vkQueueSubmit");
    }
    if (!slot->in_flight) {
        slot->has_picture = 0; /* nothing was drawn into it */
    }
    vk.current = (vk.current + 1) % SLOTS;
    retire(&vk.slots[vk.current]);
    vk.prims_used = 0;
    vk.staging_used = 0;
}

/* Waits for all the work given to the GPU. */
static void drain(void) {
    submit();
    for (int i = 0; i < SLOTS; i++) {
        retire(&vk.slots[i]);
    }
}

/* ---- Batches --------------------------------------------------------------------------------- */
static void flush_batch(void) {
    Batch *b = &vk.batch;
    uint32_t constants[6];

    if (b->count != 0) {
        constants[0] = b->first_prim;
        constants[1] = b->count;
        constants[2] = b->x0;
        constants[3] = b->y0;
        constants[4] = b->x1 - b->x0 + 1;
        constants[5] = b->y1 - b->y0 + 1;
        dispatch(PIPE_RASTER, constants, sizeof(constants), (constants[4] + 7) / 8, (constants[5] + 7) / 8);
    }
    b->count = 0;
}

static uint32_t field(uint64_t v, int lo, int bits) {
    return (uint32_t)((v >> lo) & ((1ull << bits) - 1));
}

/* The blocks a buffer's first `rows` rows take, at base `block` and width `width_64`. */
static Blocks buffer_blocks(uint32_t block, uint32_t width_64, uint32_t psm, uint32_t rows) {
    const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));
    uint32_t page_h = info != NULL ? info->page_height : 32;
    uint32_t across = info != NULL && info->page_width == 128 ? width_64 / 2 : width_64;
    Blocks b;

    if (across == 0) {
        across = 1;
    }
    b.first = block;
    b.end = block + ((rows + page_h - 1) / page_h) * across * GS_PAGE_BLOCKS;
    return b;
}

static int overlap(Blocks a, Blocks b) {
    return a.first < b.end && b.first < a.end;
}

static int clamp_pixel(int32_t v) {
    return v < 0 ? 0 : v > 2047 ? 2047 : v;
}

/* The pixels the primitive may cover, inside its scissor; 0 when none. */
static int prim_box(const GsPrim *prim, uint32_t *x0, uint32_t *y0, uint32_t *x1, uint32_t *y1) {
    int count = prim->type == GS_TRIANGLE ? 3 : prim->type == GS_POINT ? 1 : 2;
    int32_t lx = prim->v[0].x, hx = lx, ly = prim->v[0].y, hy = ly;
    uint64_t sc = prim->ctx.scissor;
    int bx0, by0, bx1, by1;

    for (int i = 1; i < count; i++) {
        lx = prim->v[i].x < lx ? prim->v[i].x : lx;
        hx = prim->v[i].x > hx ? prim->v[i].x : hx;
        ly = prim->v[i].y < ly ? prim->v[i].y : ly;
        hy = prim->v[i].y > hy ? prim->v[i].y : hy;
    }
    bx0 = clamp_pixel((lx >> 4) - 1);
    by0 = clamp_pixel((ly >> 4) - 1);
    bx1 = clamp_pixel((hx >> 4) + 1);
    by1 = clamp_pixel((hy >> 4) + 1);
    if (bx0 < (int)field(sc, 0, 11)) bx0 = (int)field(sc, 0, 11);
    if (bx1 > (int)field(sc, 16, 11)) bx1 = (int)field(sc, 16, 11);
    if (by0 < (int)field(sc, 32, 11)) by0 = (int)field(sc, 32, 11);
    if (by1 > (int)field(sc, 48, 11)) by1 = (int)field(sc, 48, 11);
    if (bx0 > bx1 || by0 > by1) {
        return 0;
    }
    *x0 = (uint32_t)bx0;
    *y0 = (uint32_t)by0;
    *x1 = (uint32_t)bx1;
    *y1 = (uint32_t)by1;
    return 1;
}

static Blocks texture_blocks(uint64_t tex0) {
    uint32_t th = field(tex0, 30, 4);

    return buffer_blocks(field(tex0, 0, 14), field(tex0, 14, 6), field(tex0, 20, 6), 1u << (th > 10 ? 10 : th));
}

static void back_draw(void *ctx, const GsPrim *prim) {
    Batch *b = &vk.batch;
    uint32_t x0, y0, x1, y1;
    uint64_t frame = prim->ctx.frame & 0xFFFFFFFFull, zbuf = prim->ctx.zbuf & 0xFFFFFFFFull;
    uint32_t fbw = field(frame, 16, 6);
    GsPrim *slot;

    (void)ctx;
    if (!prim_box(prim, &x0, &y0, &x1, &y1)) {
        return;
    }
    if (b->count != 0 && (b->frame != frame || b->zbuf != zbuf || b->count >= BATCH_MAX_PRIMS ||
                          ((prim->flags & GS_PRIM_TME) &&
                           (overlap(texture_blocks(prim->ctx.tex0), b->fb) ||
                            overlap(texture_blocks(prim->ctx.tex0), b->z))))) {
        flush_batch();
    }
    if (vk.prims_used == PRIM_CAPACITY) {
        flush_batch();
        submit();
    }
    if (b->count == 0) {
        b->first_prim = vk.prims_used;
        b->frame = frame;
        b->zbuf = zbuf;
        b->x0 = x0;
        b->y0 = y0;
        b->x1 = x1;
        b->y1 = y1;
    } else {
        b->x0 = x0 < b->x0 ? x0 : b->x0;
        b->y0 = y0 < b->y0 ? y0 : b->y0;
        b->x1 = x1 > b->x1 ? x1 : b->x1;
        b->y1 = y1 > b->y1 ? y1 : b->y1;
    }
    b->fb = buffer_blocks(field(frame, 0, 9) * GS_PAGE_BLOCKS, fbw, field(frame, 24, 6), b->y1 + 1);
    b->z = buffer_blocks(field(zbuf, 0, 9) * GS_PAGE_BLOCKS, fbw, field(zbuf, 24, 4) | 0x30, b->y1 + 1);
    slot = (GsPrim *)slot_mapped(BIND_PRIMS, vk.current) + vk.prims_used++;
    *slot = *prim;
    /* (the GPU's copy keeps the batch's box where XYOFFSET was, which the shader does not read: raster.comp's
       P_BOX_MIN and P_BOX_MAX) */
    slot->xyoffset[0] = (int32_t)(x0 | y0 << 16);
    slot->xyoffset[1] = (int32_t)(x1 | y1 << 16);
    b->count++;
}

static uint32_t upload_total(const GsUpload *u) {
    uint64_t pixels = (uint64_t)field(u->trxreg, 0, 12) * field(u->trxreg, 32, 12);
    uint32_t psm = field(u->bitbltbuf, 56, 6);
    uint32_t bpp = psm == GS_PSMCT24 || psm == GS_PSMZ24 ? 24 : 32;
    const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));

    if (psm != GS_PSMCT24 && psm != GS_PSMZ24 && info != NULL) {
        bpp = GS_BLOCK_BYTES * 8 / info->units_per_block;
    }
    if (psm == GS_PSMT8H) {
        bpp = 8;
    } else if (psm == GS_PSMT4HL || psm == GS_PSMT4HH) {
        bpp = 4;
    }
    return (uint32_t)(pixels * bpp / 8);
}

static void back_upload(void *ctx, const GsUpload *u) {
    uint32_t total = upload_total(u);
    uint8_t *staging = slot_mapped(BIND_STAGING, vk.current);

    (void)ctx;
    if (u->first_byte == 0) {
        flush_batch();
        if (vk.staging_used + total + 8 > STAGING_BYTES) {
            submit();
        }
        if (total + 8 > STAGING_BYTES) {
            fprintf(stderr, "[port] native renderer: an image transfer of %u bytes is too big; dropped\n", total);
            return;
        }
        vk.upload_start = (vk.staging_used + 3) & ~3u;
    }
    if ((size_t)vk.upload_start + u->first_byte + u->bytes > STAGING_BYTES) {
        return; /* the dropped one */
    }
    memcpy(staging + vk.upload_start + u->first_byte, u->data, u->bytes);
    vk.staging_used = vk.upload_start + u->first_byte + (uint32_t)u->bytes;
    if (u->first_byte + u->bytes >= total) {
        uint32_t c[8];
        uint32_t pixels = field(u->trxreg, 0, 12) * field(u->trxreg, 32, 12);

        c[0] = field(u->bitbltbuf, 32, 14);
        c[1] = field(u->bitbltbuf, 48, 6);
        c[2] = field(u->bitbltbuf, 56, 6);
        c[3] = field(u->trxpos, 32, 11);
        c[4] = field(u->trxpos, 48, 11);
        c[5] = field(u->trxreg, 0, 12);
        c[6] = pixels;
        c[7] = vk.upload_start / 4;
        vk.staging_used += 8; /* the shader may read one word past the end */
        if (c[5] != 0) {
            dispatch(PIPE_UPLOAD, c, sizeof(c), (pixels + 63) / 64, 1);
        }
    }
}

static void back_copy(void *ctx, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    uint32_t c[12];

    (void)ctx;
    flush_batch();
    c[0] = field(bitbltbuf, 0, 14);
    c[1] = field(bitbltbuf, 16, 6);
    c[2] = field(bitbltbuf, 24, 6);
    c[3] = field(trxpos, 0, 11);
    c[4] = field(trxpos, 16, 11);
    c[5] = field(bitbltbuf, 32, 14);
    c[6] = field(bitbltbuf, 48, 6);
    c[7] = field(bitbltbuf, 56, 6);
    c[8] = field(trxpos, 32, 11);
    c[9] = field(trxpos, 48, 11);
    c[10] = field(trxreg, 0, 12);
    c[11] = field(trxreg, 32, 12);
    dispatch(PIPE_COPY, c, sizeof(c), (c[10] + 7) / 8, (c[11] + 7) / 8);
}

static void back_load_clut(void *ctx, uint64_t tex0, uint64_t texclut) {
    uint32_t c[3] = {(uint32_t)tex0, (uint32_t)(tex0 >> 32), (uint32_t)texclut};

    (void)ctx;
    flush_batch();
    dispatch(PIPE_CLUT, c, sizeof(c), 4, 1);
}

/* ---- The picture ----------------------------------------------------------------------------- */
#define PRIV_PMODE 0
#define PRIV_SMODE2 2
#define PRIV_DISPFB1 7
#define PRIV_DISPLAY1 8
#define PRIV_DISPFB2 9
#define PRIV_DISPLAY2 10
#define PRIV_BGCOLOR 14

/* A privileged register: one every 16 bytes. */
static uint64_t privileged_reg(const uint64_t *privileged, size_t reg) {
    return privileged[reg * 2];
}

/* What scanout.comp needs from the privileged registers; 0 when nothing is shown. */
static int scan_constants(const uint64_t *privileged, ScanConstants *s) {
    uint64_t pmode = privileged_reg(privileged, PRIV_PMODE), smode2 = privileged_reg(privileged, PRIV_SMODE2);
    int field_mode = field(smode2, 0, 1) && field(smode2, 1, 1);
    uint32_t min_x = 0xFFFFFFFFu, min_y = 0xFFFFFFFFu;
    uint32_t width = 0, height = 0;

    memset(s, 0, sizeof(*s));
    for (int i = 0; i < 2; i++) {
        uint64_t fb = privileged_reg(privileged, i == 0 ? PRIV_DISPFB1 : PRIV_DISPFB2);
        uint64_t disp = privileged_reg(privileged, i == 0 ? PRIV_DISPLAY1 : PRIV_DISPLAY2);
        uint32_t magh = field(disp, 23, 4) + 1;

        if (!field(pmode, i, 1)) {
            continue;
        }
        s->c[i].enabled = 1;
        s->c[i].fbp = field(fb, 0, 9) * GS_PAGE_BLOCKS;
        s->c[i].fbw = field(fb, 9, 6);
        s->c[i].psm = field(fb, 15, 5);
        s->c[i].dbx = field(fb, 32, 11);
        s->c[i].dby = field(fb, 43, 11);
        s->c[i].out_x = field(disp, 0, 12) / magh;
        s->c[i].out_y = field(disp, 12, 11);
        s->c[i].y_shift = (uint32_t)field_mode;
        min_x = s->c[i].out_x < min_x ? s->c[i].out_x : min_x;
        min_y = s->c[i].out_y < min_y ? s->c[i].out_y : min_y;
        width = (field(disp, 32, 12) + 1) / magh > width ? (field(disp, 32, 12) + 1) / magh : width;
        height = field(disp, 44, 11) + 1 > height ? field(disp, 44, 11) + 1 : height;
    }
    if (width == 0 || height == 0) {
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        if (s->c[i].enabled) {
            s->c[i].out_x -= min_x;
            s->c[i].out_y -= min_y;
        }
    }
    s->width = width > 2048 ? 2048 : width;
    s->height = height > 2048 ? 2048 : height;
    s->pmode = (uint32_t)pmode;
    s->bgcolor = (uint32_t)privileged_reg(privileged, PRIV_BGCOLOR);
    return 1;
}

/* ---- The renderer ---------------------------------------------------------------------------- */
static void native_close(void);

static int native_open(PortGsPacing pacing, uint32_t scale_x, uint32_t scale_y) {
    (void)scale_x; /* (the GS's own size only) */
    (void)scale_y;
    VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo alloc = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fence = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    static const GsBackEnd back = {NULL, back_draw, back_upload, back_copy, back_load_clut};
    const VkDeviceSize shared_sizes[BIND_COUNT] = {
        GS_VRAM_BYTES, ((VkDeviceSize)LAYOUT_INFO_WORDS + GS_SWIZZLE_TABLE_ENTRIES) * 4, (VkDeviceSize)CLUT_WORDS * 4};
    const BufferUse uses[BIND_COUNT] = {BUFFER_GPU,         BUFFER_HOST_WRITES, BUFFER_GPU,
                                        BUFFER_HOST_WRITES, BUFFER_HOST_WRITES, BUFFER_HOST_READS};

    vk.pacing = pacing;
    vk.picture.rgba = malloc(PICTURE_BYTES);
    if (vk.picture.rgba == NULL || !create_instance() || !pick_device() || !create_device()) {
        fprintf(stderr, "[port] native renderer: did not start\n");
        native_close();
        return 0;
    }
    for (int i = 0; i < BIND_COUNT; i++) {
        VkDeviceSize size = slot_bytes(i) != 0 ? slot_bytes(i) * SLOTS : shared_sizes[i];

        if (!create_buffer(&vk.buffers[i], size, uses[i])) {
            native_close();
            return 0;
        }
    }
    {
        uint32_t *t = vk.buffers[BIND_TABLES].mapped;

        for (int l = 0; l < GS_LAYOUT_COUNT; l++) {
            const GsLayoutInfo *info = gs_layout_info((GsLayout)l);

            uint32_t *entry = t + (size_t)l * 4;

            entry[0] = info->page_width;
            entry[1] = info->page_height;
            entry[2] = info->units_per_block;
            entry[3] = info->table_offset;
        }
        memcpy(t + LAYOUT_INFO_WORDS, gs_swizzle_tables(), (size_t)GS_SWIZZLE_TABLE_ENTRIES * 4);
    }
    pool.queueFamilyIndex = vk.family;
    alloc.commandBufferCount = 1;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    if (!create_descriptors() || !create_pipelines()) {
        native_close();
        return 0;
    }
    for (int i = 0; i < SLOTS; i++) {
        Slot *slot = &vk.slots[i];

        if (!check(vt.vkCreateCommandPool(vk.device, &pool, NULL, &slot->pool), "vkCreateCommandPool") ||
            !check(vt.vkCreateFence(vk.device, &fence, NULL, &slot->fence), "vkCreateFence")) {
            native_close();
            return 0;
        }
        alloc.commandPool = slot->pool;
        if (!check(vt.vkAllocateCommandBuffers(vk.device, &alloc, &slot->cmd), "vkAllocateCommandBuffers")) {
            native_close();
            return 0;
        }
    }
    vk.front = gs_front_create(&back);
    if (vk.front == NULL) {
        native_close();
        return 0;
    }
    /* local memory and the CLUT start cleared */
    if (begin()) {
        gs_gpu_time_work(vk.gpu_time, vk.current, current_cmd(), GPU_WORK_CLEAR);
        vt.vkCmdFillBuffer(current_cmd(), vk.buffers[BIND_VRAM].buffer, 0, VK_WHOLE_SIZE, 0);
        vt.vkCmdFillBuffer(current_cmd(), vk.buffers[BIND_CLUT].buffer, 0, VK_WHOLE_SIZE, 0);
        {
            VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};

            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            vt.vkCmdPipelineBarrier(current_cmd(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &b, 0, NULL, 0, NULL);
        }
        drain();
    }
    return 1;
}

static void native_close(void) {
    if (vk.device != VK_NULL_HANDLE) {
        vt.vkDeviceWaitIdle(vk.device);
        gs_gpu_time_destroy(vk.gpu_time);
        for (int i = 0; i < PIPE_COUNT; i++) {
            if (vk.pipelines[i] != VK_NULL_HANDLE) {
                vt.vkDestroyPipeline(vk.device, vk.pipelines[i], NULL);
            }
        }
        if (vk.pipeline_layout != VK_NULL_HANDLE) {
            vt.vkDestroyPipelineLayout(vk.device, vk.pipeline_layout, NULL);
        }
        if (vk.descriptor_pool != VK_NULL_HANDLE) {
            vt.vkDestroyDescriptorPool(vk.device, vk.descriptor_pool, NULL);
        }
        if (vk.set_layout != VK_NULL_HANDLE) {
            vt.vkDestroyDescriptorSetLayout(vk.device, vk.set_layout, NULL);
        }
        for (int i = 0; i < BIND_COUNT; i++) {
            destroy_buffer(&vk.buffers[i]);
        }
        for (int i = 0; i < SLOTS; i++) {
            if (vk.slots[i].fence != VK_NULL_HANDLE) {
                vt.vkDestroyFence(vk.device, vk.slots[i].fence, NULL);
            }
            if (vk.slots[i].pool != VK_NULL_HANDLE) {
                vt.vkDestroyCommandPool(vk.device, vk.slots[i].pool, NULL);
            }
        }
        vt.vkDestroyDevice(vk.device, NULL);
    }
    if (vk.instance != VK_NULL_HANDLE) {
        vkDestroyInstance(vk.instance, NULL);
    }
    gs_front_destroy(vk.front);
    free(vk.picture.rgba);
    memset(&vk, 0, sizeof(vk));
}

static void native_gif(int path, const void *data, size_t bytes) {
    gs_front_gif(vk.front, path, data, bytes);
}

static int native_vsync(const uint64_t *privileged, int field_parity, PortGsFrame *frame) {
    ScanConstants s;
    Slot *slot = &vk.slots[vk.current];

    (void)field_parity;
    port_profile_picture();
    flush_batch();
    /* read out at every vblank, so a picture is ready for the next one whether or not this one wants it */
    if (scan_constants(privileged, &s)) {
        VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};

        dispatch(PIPE_SCANOUT, &s, sizeof(s), (s.width + 7) / 8, (s.height + 7) / 8);
        b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vt.vkCmdPipelineBarrier(current_cmd(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                                &b, 0, NULL, 0, NULL);
        slot->has_picture = 1;
        slot->width = s.width;
        slot->height = s.height;
    }
    if (vk.pacing == PORT_GS_PICTURE_SAME_VBLANK) {
        vk.picture.fresh = 0; /* only this vblank's */
        drain();
    } else {
        submit();
    }
    if (frame == NULL || !vk.picture.fresh) {
        return 0;
    }
    frame->width = vk.picture.width;
    frame->height = vk.picture.height;
    memcpy(frame->rgba, vk.picture.rgba, (size_t)vk.picture.width * vk.picture.height * 4);
    vk.picture.fresh = 0;
    return 1;
}

const PortGsRenderer port_gs_native = {"native", native_open, native_close, native_gif, native_vsync};
