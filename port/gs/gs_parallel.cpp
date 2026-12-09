// The GS on paraLLEl-GS (third_party/parallel-gs): the GS rasteriser in Vulkan compute, behind the small C
// interface of port/include/port/gs_backend.h, from Holyland's port/gs/gs_parallel.cpp with its save
// states, without its debugging reads. --renderer gs: the accurate renderer, and the one the native renderer is
// checked against. Called on the game's thread only (port/platform/gs.c).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <memory>
#include <vector>

#include "context.hpp"
#include "device.hpp"
#include "gs_interface.hpp"

extern "C" {
#include "port/gs_backend.h"
#include "port/savestate.h"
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
static int parallel_open(PortGsPacing pacing, uint32_t scale_x, uint32_t scale_y) {
    (void)scale_x; // (the GS's own size only)
    (void)scale_y;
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

// ---- Save states (Holyland's) ---------------------------------------------------------------------
// VRAM and the registers, taken between vblanks, so no path is inside a packet. A load starts from the GS's reset
// state (paths, vertex queue), then puts back VRAM and the registers and has paraLLEl-GS take them all as new.
//
// And what the scanout keeps from the last pictures, without which the first four after a load would differ from the
// run that saved: the last four fields, which the deinterlacer weaves each picture from
// (GSRenderer::vsync_last_fields), and the countdown that turns the non-progressive way on for four vblanks after a
// complex SCANMSK (has_complex_scanmsk_timeout). Both are private: the functions below reach them through pointers to
// members named in an explicit template instantiation, where C++ lets private names be used.
// (gs_replay links this renderer without the port's port_fatal: a state that cannot go on stops here)
[[noreturn]] static void state_failed(const char *what) {
    fprintf(stderr, "[gs] paraLLEl-GS: %s\n", what);
    abort();
}

static const size_t vram_bytes = 4 * 1024 * 1024; // GSOptions' vram_size, the GS's 4 MB
static const int history_fields = 4;

ImageHandle *gs_history(GSInterface &g);
uint32_t &gs_scanmsk_timeout(GSInterface &g);

template <typename RendererMember, RendererMember renderer_member, typename FieldsMember, FieldsMember fields_member,
          typename TrackerMember, TrackerMember tracker_member>
struct GSPrivate {
    friend ImageHandle *gs_history(GSInterface &g) {
        return (g.*renderer_member).*fields_member;
    }
    friend uint32_t &gs_scanmsk_timeout(GSInterface &g) {
        return (g.*tracker_member).has_complex_scanmsk_timeout;
    }
};
template struct GSPrivate<decltype(&GSInterface::renderer), &GSInterface::renderer,
                          decltype(&GSRenderer::vsync_last_fields), &GSRenderer::vsync_last_fields,
                          decltype(&GSInterface::state_tracker), &GSInterface::state_tracker>;

// A field: the one before it that is the same image (or -1), its size, then (when new) its pixels
struct FieldHeader {
    int32_t same_as;
    uint32_t width;
    uint32_t height;
    uint32_t present;
};

static FieldHeader field_header(const ImageHandle *fields, int i) {
    FieldHeader h = {-1, 0, 0, 0};

    if (!fields[i]) {
        return h;
    }
    h.present = 1;
    for (int j = 0; j < i; j++) {
        if (fields[j] == fields[i]) {
            h.same_as = j;
        }
    }
    h.width = fields[i]->get_width();
    h.height = fields[i]->get_height();
    return h;
}

static void save_field(PortStateIo *io, const Image &image) {
    Device &device = backend->device;
    VkDeviceSize size = VkDeviceSize(image.get_width()) * image.get_height() * 4;
    BufferCreateInfo buffer_info = {};
    buffer_info.domain = BufferDomain::CachedHost;
    buffer_info.size = size;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    BufferHandle buffer = device.create_buffer(buffer_info, nullptr);
    if (!buffer) {
        state_failed("no memory to read a field back for a save state");
    }

    auto cmd = device.request_command_buffer();
    cmd->image_barrier(image, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT,
                       VK_ACCESS_2_TRANSFER_READ_BIT);
    cmd->copy_image_to_buffer(*buffer, image, 0, {0, 0, 0}, {image.get_width(), image.get_height(), 1}, 0, 0,
                              {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1});
    cmd->image_barrier(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_COPY_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    cmd->barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                 VK_ACCESS_HOST_READ_BIT);
    Fence fence;
    device.submit(cmd, &fence);
    fence->wait();
    void *pixels = device.map_host_buffer(*buffer, MEMORY_ACCESS_READ_BIT);
    if (pixels == nullptr) {
        state_failed("a field read back for a save state could not be mapped");
    }
    port_state_bytes(io, pixels, size_t(size));
    device.unmap_host_buffer(*buffer, MEMORY_ACCESS_READ_BIT);
}

static ImageHandle load_field(PortStateIo *io, uint32_t width, uint32_t height) {
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    port_state_bytes(io, pixels.data(), pixels.size());

    auto image_info = ImageCreateInfo::immutable_2d_image(width, height, VK_FORMAT_R8G8B8A8_UNORM);
    image_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    image_info.misc |= IMAGE_MISC_MUTABLE_SRGB_BIT;
    ImageInitialData initial = {pixels.data(), 0, 0};
    return backend->device.create_image(image_info, &initial);
}

static void save_state(PortStateIo *io) {
    GSInterface &gs = backend->gs;
    ImageHandle *fields = gs_history(gs);

    gs.flush();
    port_state_bytes(io, const_cast<void *>(gs.map_vram_read(0, vram_bytes)), vram_bytes);
    RegisterState registers = gs.get_register_state();
    PrivRegisterState priv = gs.get_priv_register_state();
    port_state_bytes(io, &registers, sizeof(registers));
    port_state_bytes(io, &priv, sizeof(priv));
    port_state_bytes(io, &gs_scanmsk_timeout(gs), sizeof(uint32_t));
    for (int i = 0; i < history_fields; i++) {
        FieldHeader h = field_header(fields, i);

        port_state_bytes(io, &h, sizeof(h));
        if (h.present && h.same_as < 0) {
            save_field(io, *fields[i]);
        }
    }
}

static void load_state(PortStateIo *io) {
    GSInterface &gs = backend->gs;
    ImageHandle *fields = gs_history(gs);

    gs.reset_context_state();
    port_state_bytes(io, gs.map_vram_write(0, vram_bytes), vram_bytes);
    gs.end_vram_write(0, vram_bytes);
    port_state_bytes(io, &gs.get_register_state(), sizeof(RegisterState));
    port_state_bytes(io, &gs.get_priv_register_state(), sizeof(PrivRegisterState));
    gs.clobber_register_state();
    gs.flush();
    port_state_bytes(io, &gs_scanmsk_timeout(gs), sizeof(uint32_t));
    for (int i = 0; i < history_fields; i++) {
        FieldHeader h;

        port_state_bytes(io, &h, sizeof(h));
        if (!h.present) {
            fields[i].reset();
        } else if (h.same_as >= 0 && h.same_as < i) {
            fields[i] = fields[h.same_as];
        } else {
            if (h.width == 0 || h.height == 0 || uint64_t(h.width) * h.height > PORT_GS_FRAME_PIXELS) {
                state_failed("a save state's field has no size, or too great a one");
            }
            fields[i] = load_field(io, h.width, h.height);
        }
    }
}

static void parallel_state(PortStateIo *io) {
    if (io->loading) {
        load_state(io);
    } else {
        save_state(io);
    }
}

// (C++14 here: the members in order; this renderer has no device to share, no meshes and no pictures between)
extern "C" const PortGsRenderer port_gs_parallel = {"gs",    parallel_open, parallel_close, parallel_gif,
                                                    parallel_vsync, nullptr, nullptr, nullptr,
                                                    nullptr, nullptr, nullptr, parallel_state};
