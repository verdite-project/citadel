/* The GS: the GIF packets VIF1, VU1 and DMA channel 2 send it go to the renderer (--renderer), and at each
   vblank the renderer scans out a picture from the privileged registers (0x12000000, which the game and
   SetGsCrt write in the register pages). The window shows those pictures (port/platform/window_sdl.c);
   --dump-frames writes them as PNG files.

   The game's thread only: the DMA controller runs on it (port/platform/dmac.c), and so do vblanks
   (port/platform/kernel.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "port/gs_backend.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/png.h"
#include "port/window.h"

#define GS_PRIVILEGED 0x12000000u
#define GS_CSR 0x12001000u
#define CSR_FIELD (1u << 13)

static int backend_open;
static uint32_t *frame_pixels; /* the picture read back for the window and --dump-frames: PORT_GS_FRAME_PIXELS */
static long long vblanks;

static void close_backend(void) {
    if (backend_open) {
        port_gs_backend_close();
        backend_open = 0;
    }
    free(frame_pixels);
    frame_pixels = NULL;
}

void port_gs_init(void) {
    if (port_options.renderer == PORT_RENDERER_NONE) {
        return;
    }
    if (!port_gs_backend_open()) {
        PORT_FATAL("the renderer did not start (--renderer none runs without one)");
    }
    backend_open = 1;
    frame_pixels = malloc(PORT_GS_FRAME_PIXELS * sizeof(uint32_t));
    if (frame_pixels == NULL) {
        PORT_FATAL("no memory for the pictures");
    }
    if (atexit(close_backend) != 0) {
        PORT_FATAL("atexit");
    }
}

void port_gs_gif(int path, const void *data, size_t bytes) {
    if (backend_open && bytes != 0) {
        port_gs_backend_gif(path, data, bytes);
    }
}

static void dump(const PortGsFrame *frame) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/frame_%06lld.png", port_options.dump_frames, vblanks);

    if (n < 0 || (size_t)n >= sizeof(path)) {
        PORT_FATAL("--dump-frames: the folder's name is too long");
    }
    if (!port_png_write(path, frame->rgba, frame->width, frame->height)) {
        port_log("dump-frames: %s not written", path);
    }
}

void port_gs_vblank(void) {
    const uint64_t *privileged = EE_HW(const uint64_t *, GS_PRIVILEGED);
    int field = (*EE_HW(volatile uint64_t *, GS_CSR) & CSR_FIELD) != 0;
    PortGsFrame frame = {0, 0, frame_pixels};
    int dumping, showing, got;

    vblanks++;
    if (!backend_open) {
        return;
    }
    dumping = port_options.dump_frames != NULL && port_options.dump_every > 0 && vblanks % port_options.dump_every == 0;
    showing = port_window_is_open();
    got = port_gs_backend_vsync(privileged, field, dumping || showing ? &frame : NULL);
    if (got && dumping) {
        dump(&frame);
    }
    if (showing) {
        if (!got) {
            frame.width = frame.height = 0; /* (events are still handled) */
        }
        port_window_present(&frame);
    }
}
