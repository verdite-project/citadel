// The GS on paraLLEl-GS (third_party/parallel-gs): the GS rasteriser in Vulkan compute, behind the small C
// interface of port/include/port/gs_backend.h, from Holyland's port/gs/gs_parallel.cpp without its save
// states and debugging reads. --renderer gs: the accurate renderer, and the one the native renderer is
// checked against. Called on the game's thread only (port/platform/gs.c).
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <memory>

#include "context.hpp"
#include "device.hpp"
#include "gs_interface.hpp"

extern "C" {
#include "port/gs_backend.h"
}

using namespace ParallelGS;
using namespace Vulkan;

namespace {
struct Backend {
    Context context;
    Device device;
    GSInterface gs;
    BufferHandle readback;
    VkDeviceSize readback_size = 0;
};
std::unique_ptr<Backend> backend;
} // namespace

// Its pictures are always the vblank's own (it waits for each one's read-back), whatever the pacing.
static int parallel_open(PortGsPacing pacing, uint32_t scale) {
    (void)scale; // (the GS's own size only)
    (void)pacing;
    if (!Context::init_loader(nullptr)) {
        fprintf(stderr, "[gs] no Vulkan loader\n");
        return 0;
    }
    auto opened = std::make_unique<Backend>();
    opened->context.set_num_thread_indices(1);
    if (!opened->context.init_instance_and_device(nullptr, 0, nullptr, 0,
                                                  CONTEXT_CREATION_ENABLE_PUSH_DESCRIPTOR_BIT |
                                                      CONTEXT_CREATION_ENABLE_DESCRIPTOR_HEAP_BIT |
                                                      CONTEXT_CREATION_ENABLE_DESCRIPTOR_BUFFER_BIT)) {
        fprintf(stderr, "[gs] no Vulkan device that paraLLEl-GS can use\n");
        return 0;
    }
    opened->device.set_context(opened->context);
    opened->device.init_frame_contexts(4);
    GSOptions options = {};
    if (!opened->gs.init(&opened->device, options)) {
        fprintf(stderr, "[gs] paraLLEl-GS did not start\n");
        return 0;
    }
    // the same packets give the same pictures
    DebugMode debug = {};
    debug.deterministic_timeline_query = true;
    opened->gs.set_debug_mode(debug);
    fprintf(stderr, "[gs] paraLLEl-GS on %s\n", opened->device.get_gpu_properties().deviceName);
    backend = std::move(opened);
    return 1;
}

// Takes paraLLEl-GS down before exit: its renderer waits for the shader compiles it started on other threads,
// which would otherwise still run in the driver while exit unloads it (Holyland's issue 340).
static void parallel_close(void) {
    backend.reset();
}

static void parallel_gif(int path, const void *data, size_t bytes) {
    backend->gs.gif_transfer(uint32_t(path), data, bytes);
}

static int parallel_vsync(const uint64_t *privileged, int field, PortGsFrame *frame) {
    auto &priv = backend->gs.get_priv_register_state();
    // PMODE..BGCOLOR, each 64-bit register at a 16-byte stride, as in the register page
    memcpy(priv.qwords_lo, privileged, 0xF0);

    VSyncInfo info = {};
    info.phase = uint32_t(field);
    info.dst_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    info.dst_stage = VK_PIPELINE_STAGE_2_COPY_BIT;
    info.dst_access = VK_ACCESS_2_TRANSFER_READ_BIT;
    info.force_progressive = true;
    info.anti_blur = true;

    backend->gs.flush();
    ScanoutResult result = backend->gs.vsync(info);
    if (frame == nullptr || !result.image) {
        return 0;
    }

    uint32_t width = result.image->get_width();
    uint32_t height = result.image->get_height();
    if (uint64_t(width) * height > PORT_GS_FRAME_PIXELS) {
        return 0;
    }
    VkDeviceSize size = VkDeviceSize(width) * height * 4;
    Device &device = backend->device;
    if (!backend->readback || backend->readback_size < size) {
        BufferCreateInfo buffer_info = {};
        buffer_info.domain = BufferDomain::CachedHost;
        buffer_info.size = size;
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        backend->readback = device.create_buffer(buffer_info, nullptr);
        if (!backend->readback) {
            return 0;
        }
        backend->readback_size = size;
    }

    auto cmd = device.request_command_buffer();
    cmd->copy_image_to_buffer(*backend->readback, *result.image, 0, {0, 0, 0}, {width, height, 1}, 0, 0,
                              {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1});
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                 VK_ACCESS_HOST_READ_BIT);
    Fence fence;
    device.submit(cmd, &fence);
    fence->wait();

    auto *pixels = static_cast<const uint8_t *>(device.map_host_buffer(*backend->readback, MEMORY_ACCESS_READ_BIT));
    if (pixels == nullptr) {
        return 0;
    }
    bool bgra = result.image->get_format() == VK_FORMAT_B8G8R8A8_UNORM;
    for (uint32_t i = 0; i < width * height; i++) {
        const uint8_t *p = pixels + i * 4;
        uint8_t r = bgra ? p[2] : p[0], b = bgra ? p[0] : p[2];
        // the scanout's alpha means nothing on a screen
        frame->rgba[i] = uint32_t(r) | (uint32_t(p[1]) << 8) | (uint32_t(b) << 16) | 0xFF000000u;
    }
    device.unmap_host_buffer(*backend->readback, MEMORY_ACCESS_READ_BIT);
    frame->width = width;
    frame->height = height;
    return 1;
}

extern "C" const PortGsRenderer port_gs_parallel = {"gs", parallel_open, parallel_close, parallel_gif, parallel_vsync};
