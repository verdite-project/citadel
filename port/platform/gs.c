/* The GS: the GIF packets VIF1, VU1 and DMA channel 2 send it go to the renderer (--renderer), and at each
   vblank the renderer scans out a picture from the privileged registers (0x12000000, which the game and
   SetGsCrt write in the register pages). The window shows those pictures (port/platform/window_sdl.c): from the GPU
   when it draws on the renderer's device (the scene renderer's), else as pixels read back;
   --dump-frames writes them as PNG files, and the flash recorder (F8, port/include/port/flash_recorder.h) keeps the
   last seconds of them. Each picture shown marks a frame for the frame profiler (port_zone_picture). With
   --compare-renderers the native renderer and paraLLEl-GS both get
   every packet; at each dumped vblank both pictures are written (frame_N_native.png or frame_N_scene.png, and frame_N_gs.png) and how far
   they differ is logged.

   The game's thread only: the DMA controller runs on it (port/platform/dmac.c), and so do vblanks
   (port/platform/kernel.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "port/debug_at.h"
#include "port/flash_recorder.h"
#include "port/gs_backend.h"
#include "port/gs_stream.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/png.h"
#include "port/window.h"
#include "port/zones.h"

#define GS_PRIVILEGED 0x12000000u
#define GS_CSR 0x12001000u
#define CSR_FIELD (1u << 13)

/* the renderer that draws (and is shown), and with --compare-renderers the other one */
static const PortGsRenderer *renderer, *reference;
static uint32_t *frame_pixels;     /* the picture read back for the window and --dump-frames: PORT_GS_FRAME_PIXELS */
static uint32_t *reference_pixels; /* the reference's, when comparing */
static long long vblanks;
static GsStreamWriter *recording; /* --record-gs */

static void close_recording(void) {
    if (!gs_stream_close(recording)) {
        port_log("record-gs: %s is incomplete (a write failed)", port_options.record_gs);
    }
    recording = NULL;
}

/* --record-gs FILE: from vblank --record-from on */
static int recording_now(void) {
    if (port_options.record_gs == NULL || vblanks < port_options.record_from) {
        return 0;
    }
    if (recording == NULL) {
        recording = gs_stream_create(port_options.record_gs);
        if (recording == NULL) {
            PORT_FATAL("--record-gs: the file cannot be written");
        }
        if (atexit(close_recording) != 0) {
            PORT_FATAL("atexit");
        }
        port_log("record-gs: recording to %s from vblank %lld", port_options.record_gs, vblanks);
    }
    return 1;
}

static void close_renderers(void) {
    port_window_close(); /* (it may draw on the renderer's device) */
    if (renderer != NULL) {
        renderer->close();
        renderer = NULL;
    }
    if (reference != NULL) {
        reference->close();
        reference = NULL;
    }
    free(frame_pixels);
    free(reference_pixels);
    frame_pixels = reference_pixels = NULL;
}

static uint32_t *alloc_picture(void) {
    uint32_t *p = malloc((size_t)PORT_GS_FRAME_PIXELS * sizeof(uint32_t));

    if (p == NULL) {
        PORT_FATAL("no memory for the pictures");
    }
    return p;
}

const PortGsDevice *port_gs_init(void) {
    if (port_options.compare_renderers) {
        renderer = port_options.renderer == PORT_RENDERER_SCENE ? &port_gs_scene : &port_gs_native;
        reference = &port_gs_parallel;
    } else if (port_options.renderer == PORT_RENDERER_NATIVE) {
        renderer = &port_gs_native;
    } else if (port_options.renderer == PORT_RENDERER_SCENE) {
        renderer = &port_gs_scene;
    } else if (port_options.renderer == PORT_RENDERER_GS) {
        renderer = &port_gs_parallel;
    } else {
        return NULL;
    }
    /* compared pictures must be the same vblank's */
    if (!renderer->open(reference != NULL ? PORT_GS_PICTURE_SAME_VBLANK : PORT_GS_PICTURE_LATER,
                        (uint32_t)port_options.scale)) {
        renderer = NULL;
        PORT_FATAL("the renderer did not start (--renderer none runs without one)");
    }
    if (reference != NULL && !reference->open(PORT_GS_PICTURE_SAME_VBLANK, (uint32_t)port_options.scale)) {
        reference = NULL;
        PORT_FATAL("paraLLEl-GS did not start: nothing to compare with");
    }
    /* after the renderers open: the Vulkan loader's and layers' own exit handlers, registered as they load, must
       run after these close */
    if (atexit(close_renderers) != 0) {
        PORT_FATAL("atexit");
    }
    if (port_gs_makes_pictures_between()) {
        renderer->set_frame_rate(port_options.frame_rate);
    }
    frame_pixels = alloc_picture();
    if (reference != NULL) {
        reference_pixels = alloc_picture();
    }
    return renderer->device != NULL ? renderer->device() : NULL;
}

void port_gs_gif(int path, const void *data, size_t bytes) {
    static ZoneId zone;
    int zoned;

    if (bytes == 0) {
        return;
    }
    if (recording_now()) {
        gs_stream_gif(recording, path, data, bytes);
    }
    zoned = port_zone_begin(port_zone_named(&zone, "gs: GIF packets", ZONE_WORK));
    if (renderer != NULL) {
        renderer->gif(path, data, bytes);
    }
    if (reference != NULL) {
        reference->gif(path, data, bytes);
    }
    if (zoned) {
        port_zone_end(zone);
    }
}

/* (compared pictures are each the vblank's own) */
int port_gs_makes_pictures_between(void) {
    return renderer != NULL && renderer->set_frame_rate != NULL && reference == NULL;
}

void port_gs_set_frame_rate(int pictures_a_second) {
    port_options.frame_rate = pictures_a_second;
    if (port_gs_makes_pictures_between()) {
        renderer->set_frame_rate(pictures_a_second);
    }
}

int port_gs_takes_meshes(void) {
    return port_options.native_draw && renderer != NULL && renderer->mesh != NULL;
}

/* (the game's thread, as port_gs_gif) */
void port_gs_mesh(const PortGsMesh *mesh) {
    static ZoneId zone;
    int zoned = port_zone_begin(port_zone_named(&zone, "gs: meshes", ZONE_WORK));

    if (recording_now()) {
        gs_stream_gif(recording, 1, mesh->strip, mesh->strip_bytes);
    }
    renderer->mesh(mesh);
    if (reference != NULL) {
        reference->gif(1, mesh->strip, mesh->strip_bytes);
    }
    if (zoned) {
        port_zone_end(zone);
    }
}

void port_gs_mesh_piece(const void *data, size_t bytes) {
    if (bytes == 0) {
        return;
    }
    if (recording_now()) {
        gs_stream_gif(recording, 1, data, bytes);
    }
    if (reference != NULL) {
        reference->gif(1, data, bytes);
    }
}

static void dump(const PortGsFrame *frame, const char *suffix) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/frame_%06lld%s.png", port_options.dump_frames, vblanks, suffix);

    if (n < 0 || (size_t)n >= sizeof(path)) {
        PORT_FATAL("--dump-frames: the folder's name is too long");
    }
    if (!port_png_write(path, frame->rgba, frame->width, frame->height)) {
        port_log("dump-frames: %s not written", path);
    }
}

/* How far the native picture is from paraLLEl-GS's: the share of pixels off by more than 8 in a channel, and the
   mean difference. The field is logged too: on field 0 of the game's interlaced display paraLLEl-GS mixes the last
   field into the odd lines, which shows as a difference while the picture moves (docs/OVERNIGHT.md). */
static void compare(const PortGsFrame *native, const PortGsFrame *gs, int field) {
    uint64_t off = 0, sum = 0, pixels;

    if (native->width != gs->width || native->height != gs->height) {
        port_log("compare %lld (field %d): native %ux%u, gs %ux%u", vblanks, field, native->width, native->height,
                 gs->width, gs->height);
        return;
    }
    pixels = (uint64_t)native->width * native->height;
    for (uint64_t i = 0; i < pixels; i++) {
        int worst = 0;

        for (int c = 0; c < 3; c++) {
            int d = (int)((native->rgba[i] >> (8 * c)) & 0xFF) - (int)((gs->rgba[i] >> (8 * c)) & 0xFF);

            d = d < 0 ? -d : d;
            sum += (uint64_t)d;
            worst = d > worst ? d : worst;
        }
        off += worst > 8;
    }
    port_log("compare %lld (field %d): %ux%u, %.2f%% of pixels off by more than 8, mean difference %.2f", vblanks,
             field, native->width, native->height, pixels ? 100.0 * (double)off / (double)pixels : 0.0,
             pixels ? (double)sum / (double)(pixels * 3) : 0.0);
}

/* The renderer's vsync, timed (port/include/port/zones.h) */
static int renderer_vsync(const uint64_t *privileged, int field, PortGsFrame *frame) {
    static ZoneId zone;
    int zoned = port_zone_begin(port_zone_named(&zone, "gs: the renderer's vsync", ZONE_WORK));
    int got = renderer->vsync(privileged, field, frame);

    if (zoned) {
        port_zone_end(zone);
    }
    return got;
}

static void present(const PortGsFrame *frame) {
    static ZoneId zone;
    int zoned = port_zone_begin(port_zone_named(&zone, "window: the picture shown", ZONE_WORK));

    port_window_present(frame);
    if (zoned) {
        port_zone_end(zone);
    }
}

/* What this vblank asks of the picture (PORT_GS_*) */
static unsigned wanted(int dumping, int showing, int keeping) {
    unsigned want = 0;

    if (dumping) {
        want |= PORT_GS_PIXELS;
    }
    if (showing) {
        want |= port_window_takes_images() ? PORT_GS_IMAGE : PORT_GS_PIXELS;
    }
    if (keeping) {
        want |= PORT_GS_SMALL;
    }
    return want;
}

void port_gs_vblank(void) {
    const uint64_t *privileged = EE_HW(const uint64_t *, GS_PRIVILEGED);
    int field = (*EE_HW(volatile uint64_t *, GS_CSR) & CSR_FIELD) != 0;
    PortGsFrame frame = {0, 0, frame_pixels, 0, {0, 0, 0, 0, 0}};
    int dumping, showing, keeping, got;

    if (recording_now()) {
        gs_stream_vsync(recording, privileged, field);
    }
    vblanks++;
    port_debug_at_vblank(port_vblank_count());
    port_flash_vblank();
    if (renderer == NULL) {
        return;
    }
    dumping = port_options.dump_frames != NULL && port_options.dump_every > 0 && vblanks >= port_options.dump_from &&
              vblanks % port_options.dump_every == 0;
    showing = port_window_is_open();
    keeping = port_flash_wants_pictures();
    frame.want = wanted(dumping, showing, keeping);
    got = renderer_vsync(privileged, field, frame.want != 0 ? &frame : NULL);
    if ((got & (PORT_GS_PIXELS | PORT_GS_SMALL)) && keeping) {
        port_flash_keep(&frame, port_vblank_count());
    }
    if (reference != NULL) {
        PortGsFrame other = {0, 0, reference_pixels, dumping ? PORT_GS_PIXELS : 0u, {0, 0, 0, 0, 0}};

        if (reference->vsync(privileged, field, dumping ? &other : NULL) && (got & PORT_GS_PIXELS) && dumping) {
            dump(&frame, port_options.renderer == PORT_RENDERER_SCENE ? "_scene" : "_native");
            dump(&other, "_gs");
            compare(&frame, &other, field);
        }
    } else if ((got & PORT_GS_PIXELS) && dumping) {
        dump(&frame, "");
    }
    if (showing) {
        if (!(got & PORT_GS_PIXELS)) {
            frame.width = frame.height = 0; /* (small pixels are not shown; events are still handled) */
        }
        if (!(got & PORT_GS_IMAGE)) {
            frame.image.handle = 0;
        }
        present(&frame);
    }
    port_zone_picture();
}
