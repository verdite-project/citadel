/* The GS: the GIF packets VIF1, VU1 and DMA channel 2 send it go to the renderer (--renderer), and at each
   vblank the renderer scans out a picture from the privileged registers (0x12000000, which the game and
   SetGsCrt write in the register pages). The window shows those pictures (port/platform/window_sdl.c): from the GPU
   when it draws on the renderer's device (the scene renderer's), else as pixels read back;
   --dump-frames writes them as PNG files, and the flash recorder (F8, port/include/port/flash_recorder.h) keeps the
   last seconds of them. Each picture shown marks a frame for the frame profiler (port_zone_picture). With
   --compare-renderers the native renderer and paraLLEl-GS both get
   every packet; at each dumped vblank both pictures are written (frame_N_native.png or frame_N_scene.png, and frame_N_gs.png) and how far
   they differ is logged.

   Pictures at their times (docs/SCENE_RENDERER.md; Holyland's gs.c and port_video_wait): a renderer that hands its
   pictures out with their times (PortGsRenderer::take_picture, the scene renderer's) is asked at each vblank for its
   picture to be shown at the vblank's time on the pacing's clock, and above 60 a second offered the moments between
   (PortGsRenderer::between, phases i / n of the vblank after it). The window shows each at its time: while the pacing
   waits for the next vblank (port_gs_wait_until), and between the game's packets to the GS (a picture between only,
   with the menu as last drawn). Of several whose time has come only the newest is shown.

   The game's thread only: the DMA controller runs on it (port/platform/dmac.c), and so do vblanks
   (port/platform/kernel.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_state.h"
#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/auto_scale.h"
#include "port/debug_at.h"
#include "port/draw_census.h"
#include "port/draw_layers.h"
#include "port/flash_recorder.h"
#include "port/gs_backend.h"
#include "port/gs_squeeze.h"
#include "port/screen_pass.h"
#include "port/savestate.h"
#include "port/gs_stream.h"
#include "port/game_speed.h"
#include "port/host.h"
#include "port/pacing.h"
#include "port/platform.h"
#include "port/save_picture.h"
#include "port/picture_shrink.h"
#include "port/png.h"
#include "port/ui_record.h"
#include "port/vblank_list.h"
#include "port/widescreen.h"
#include "port/window.h"
#include "port/zones.h"

#define GS_PRIVILEGED 0x12000000u
#define GS_CSR 0x12001000u
#define CSR_FIELD (1u << 13)

/* the renderer that draws (and is shown), and with --compare-renderers the other one */
static const PortGsRenderer *renderer, *reference;
static uint32_t *frame_pixels;     /* the picture read back for the window and --dump-frames: PORT_GS_FRAME_PIXELS */
static uint32_t *reference_pixels; /* the reference's, when comparing */
static uint32_t *shrunk_pixels;    /* (comparing at --scale 2 or 3) the picture averaged down to the GS's size */
static long long vblanks;
static int dump_phases;
static GsStreamWriter *recording; /* --record-gs */

/* Pictures at their times: the vblank's own picture waiting for its time (the pacing's wait), and the count */
static struct {
    int own_waiting;            /* the vblank's own is shown at the wait's end, with the window's events */
    double next_s;              /* when the next picture handed out is shown (0: none, or not known) */
    unsigned long long between_shown, own_shown, passed;
} timed;

#define VBLANK_SECONDS (1.0 / 59.94)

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

/* MARKs identify short spans of the original DMA chain. The tag address
   and serial must both agree, and each span can be consumed only once.
   A restored or stale chain always falls through to its saved packets. */
static PortScreenBatch screen_batches[32];
static uint32_t screen_serial;

static void close_renderers(void) {
    port_ui_set_renderer(NULL);
    memset(screen_batches, 0, sizeof(screen_batches));
    port_draw_set_shadow_renderer(NULL);
    port_draw_set_billboard_renderer(NULL);
    port_draw_set_beam_renderer(NULL);
    port_draw_set_renderer(NULL, 0);
    port_draw_forget();
    if (!port_draw_check_on()) {
        port_model_vertices_clear(); /* the record check needs the conversion totals through its exit report */
    }
    if (timed.own_shown != 0) {
        port_log("pictures shown at their times: %llu at the vblanks' ends (with the window's events), %llu as the game "
                 "ran or waited",
                 timed.own_shown, timed.between_shown);
        timed.own_shown = timed.between_shown = 0;
    }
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
    free(shrunk_pixels);
    frame_pixels = reference_pixels = shrunk_pixels = NULL;
}

void port_gs_shutdown(void) {
    close_renderers();
}

static uint32_t *alloc_picture(void) {
    uint32_t *p = malloc((size_t)PORT_GS_FRAME_PIXELS * sizeof(uint32_t));

    if (p == NULL) {
        PORT_FATAL("no memory for the pictures");
    }
    return p;
}

/* (the game's thread) the resolution's choice */
static struct {
    int asked;                /* a scale to draw at from the next vblank; 0 none */
    PortScale drawn;          /* what the renderer draws at */
    PortAutoScale automatic;  /* with port_options.scale_auto */
    int automatic_most;       /* the most it chooses down: the GPU's, or less once one could not be drawn */
} scale;

/* The renderer's scale across (Holyland's port_gs_native_scale_x): with widescreen on, the picture is the GS's frame
   shown at its shape, so it is drawn with more pixels across than down (port_shape_scale_x: 16:9 at --scale 1, 2
   across), so a GS pixel is never wider on the screen than a drawn pixel is tall; held to PORT_GS_SCALE_MOST, the
   scene renderer's pictures being less than 2048 across (Citadel's, not Holyland's 6). The shape at the start. */
static uint32_t scale_across(int down) {
    int x = port_widescreen() ? port_shape_scale_x(port_picture_shape(), down) : down;

    return (uint32_t)(x > PORT_GS_SCALE_MOST ? PORT_GS_SCALE_MOST : x);
}

static void draw_model(const PortGsModel *model);
static int draw_ui(const PortGsUi *ui);
static void draw_billboard(const PortGsBillboard *billboard);
static void draw_beam(const PortGsBeam *beam);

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
    /* A phase capture must read the vblank that owns the extra pictures,
       without the normal two-vblank readback delay. */
    const char *phases = getenv("STA_DUMP_PHASES");
    dump_phases = phases && strcmp(phases, "1") == 0 && port_options.headless && port_options.dump_frames &&
                  renderer->capture_between && !reference;
    PortGsPacing pacing = reference || dump_phases ? PORT_GS_PICTURE_SAME_VBLANK : PORT_GS_PICTURE_LATER;
    scale.drawn = (PortScale){(int)scale_across(port_options.scale), port_options.scale};
    if (!renderer->open(pacing, (uint32_t)scale.drawn.across, (uint32_t)scale.drawn.down)) {
        renderer = NULL;
        PORT_FATAL("the renderer did not start (--renderer none runs without one)");
    }
    if (reference != NULL && !reference->open(PORT_GS_PICTURE_SAME_VBLANK, 1, 1)) {
        reference = NULL;
        PORT_FATAL("paraLLEl-GS did not start: nothing to compare with");
    }
    /* after the renderers open: the Vulkan loader's and layers' own exit handlers, registered as they load, must
       run after these close */
    if (atexit(close_renderers) != 0) {
        PORT_FATAL("atexit");
    }
    if (port_options.draw_native && renderer->model) {
        const char *shadows = getenv("STA_SHADOWS");
        if ((!shadows || strcmp(shadows, "ps2") != 0) && !getenv("STA_SHADOW_RECORD_FALLBACK")) {
            port_draw_set_shadow_renderer(renderer->shadow_volume);
        }
        if (renderer->billboard && !getenv("STA_BILLBOARD_RECORD_FALLBACK")) {
            port_draw_set_billboard_renderer(draw_billboard);
        }
        if (renderer->beam) {
            port_draw_set_beam_renderer(draw_beam);
        }
        port_draw_set_renderer(draw_model, reference || port_options.record_gs || port_options.vu1 != PORT_VU1_C);
    }
    if (port_options.draw_native && renderer->ui && !reference && !port_options.record_gs &&
        port_options.vu1 == PORT_VU1_C) {
        const char *ui = getenv("STA_NATIVE_UI");
        if (!ui || strcmp(ui, "0") != 0) {
            port_ui_set_renderer(draw_ui);
        }
    }
    if (port_gs_makes_pictures_between()) {
        renderer->set_frame_rate(port_gs_frame_rate());
    }
    port_gs_set_antialias(port_options.antialias);
    port_gs_set_anisotropy(port_options.anisotropy);
    port_gs_set_screen_shader(port_options.screen_shader);
    frame_pixels = alloc_picture();
    if (reference != NULL) {
        reference_pixels = alloc_picture();
    }
    return renderer->device != NULL ? renderer->device() : NULL;
}

/* Pictures at their times: the newest whose time has come shown, if any (as a picture between: no events, the menu
   as last drawn). 1 when one was. */
static int show_due(double now) {
    static ZoneId zone;
    PortGsImage image;
    int zoned;

    if (renderer == NULL || renderer->take_picture == NULL || (timed.next_s != 0 && now < timed.next_s)) {
        return 0;
    }
    if (!renderer->take_picture(now, &image, &timed.next_s)) {
        return 0;
    }
    zoned = port_zone_begin(port_zone_named(&zone, "window: a picture between shown", ZONE_WORK));
    port_window_present_later(&image);
    timed.between_shown++;
    if (zoned) {
        port_zone_end(zone);
    }
    return 1;
}

/* The vblank's own picture at its time: the newest handed out by now, shown with the window's events and the menu (a
   vblank with no picture of its own hands none out: PortGsFrame::never_shown) */
static void show_own(void) {
    static ZoneId zone;
    PortGsFrame frame = {0, 0, NULL, PORT_GS_IMAGE, {0, 0, 0, 0, 0}, 0, 0.0f, 0};
    int zoned = port_zone_begin(port_zone_named(&zone, "window: the picture shown", ZONE_WORK));

    timed.own_waiting = 0;
    if (renderer->take_picture(port_wall_seconds(), &frame.image, &timed.next_s)) {
        timed.own_shown++;
        port_window_present(&frame);
    } else {
        port_window_poll(); /* (none made yet: the last stays) */
    }
    if (zoned) {
        port_zone_end(zone);
    }
    port_zone_picture(); /* (the frame profiler's picture: the vblank's, as it is shown) */
}

void port_gs_wait_until(double due) {
    for (;;) {
        double now = port_wall_seconds();
        double next;

        if (now >= due) {
            break;
        }
        if (show_due(now)) {
            continue;
        }
        /* (the next picture's time, or a moment on when the next is not made yet; the mouse's next reading, while
           the window reads it for instant mouse look) */
        next = timed.next_s > now ? timed.next_s : now + 0.0005;
        if (port_window_read_motion() && next > now + PORT_WINDOW_MOTION_EVERY_S) {
            next = now + PORT_WINDOW_MOTION_EVERY_S;
        }
        port_sleep((next < due ? next : due) - now);
        if (timed.next_s <= now) {
            timed.next_s = 0; /* (asked again) */
        }
    }
    if (timed.own_waiting) {
        show_own();
    }
}

/* The widescreen's 2D squeezed (port/include/port/gs_squeeze.h) in a copy of the packets (the game's are its own, and
   may be sent again); with widescreen off the packets go as they are, read all the same so the reader is never
   caught in the middle of a tag when it is turned on */
#define SQUEEZE_FRAME_OFFSET_X 0x6C00 /* the frame's left edge: 2048 - 320 pixels, as the game draws it */
static GsSqueeze squeeze;
static int squeeze_ready;
static uint64_t *squeeze_copy;
static size_t squeeze_copy_bytes;

static PortGsKicks kicks; /* (what VU1's program running kicks: port_gs_kicks_from) */

void port_gs_kicks_from(PortGsKicks from) {
    kicks = from;
}

static const void *squeezed(int path, const void *data, size_t bytes) {
    if (!squeeze_ready) {
        gs_squeeze_init(&squeeze, SQUEEZE_FRAME_OFFSET_X, 640, 0);
        squeeze_ready = 1;
    }
    squeeze.shape = port_picture_shape();
    squeeze.hud_inset = port_widescreen_hud_inset();
    squeeze.squeezed_paths = 1 << 2 | 1 << 3 | (kicks == PORT_GS_KICKS_2D ? 1 << 1 : 0);
    if (!port_widescreen()) {
        uint64_t scratch[2 * 64];
        const uint8_t *at = data;

        /* (read through a scratch copy, a piece at a time: nothing is changed, the state kept) */
        for (size_t done = 0; done < bytes / 16;) {
            size_t n = bytes / 16 - done < 64 ? bytes / 16 - done : 64;

            memcpy(scratch, at + done * 16, n * 16);
            gs_squeeze_gif(&squeeze, path, scratch, n);
            done += n;
        }
        return data;
    }
    if (squeeze_copy_bytes < bytes) {
        uint64_t *grown = realloc(squeeze_copy, bytes * 2);

        if (grown == NULL) {
            PORT_FATAL("out of memory for the widescreen's packets");
        }
        squeeze_copy = grown;
        squeeze_copy_bytes = bytes * 2;
    }
    memcpy(squeeze_copy, data, bytes);
    gs_squeeze_gif(&squeeze, path, squeeze_copy, bytes / 16);
    return squeeze_copy;
}

/* Which census count a GIF packet on path adds to (port/include/port/draw_census.h) */
static PortCensusCount census_of(int path) {
    if (path == 2) {
        return PORT_CENSUS_GIF_PATH2;
    }
    if (path != 1) {
        return PORT_CENSUS_GIF_PATH3;
    }
    if (port_draw_layers_view_fixed()) {
        return PORT_CENSUS_GIF_VIEW;
    }
    switch (kicks) {
    case PORT_GS_KICKS_WORLD:
        return PORT_CENSUS_GIF_WORLD;
    case PORT_GS_KICKS_2D:
        return PORT_CENSUS_GIF_2D;
    default:
        return PORT_CENSUS_GIF_OTHER;
    }
}

void port_gs_gif(int path, const void *data, size_t bytes) {
    static ZoneId zone;
    int zoned;

    if (bytes == 0) {
        return;
    }
    if (path == 1 && kicks == PORT_GS_KICKS_2D && port_ui_on()) {
        port_ui_trace_packet(data, bytes, port_draw_layers_current());
    }
    data = squeezed(path, data, bytes);
    port_census_add(census_of(path), bytes / 16);
    if (renderer != NULL && renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    if (recording_now()) {
        gs_stream_gif(recording, path, data, bytes);
    }
    zoned = port_zone_begin(port_zone_named(&zone, "gs: GIF packets", ZONE_WORK));
    if (port_draw_reference_only()) {
        /* The scene already has this batch. Keep the packet for --compare-renderers and --record-gs only. */
    } else if (renderer != NULL && renderer->world_gif != NULL && path == 1 && kicks == PORT_GS_KICKS_WORLD &&
        !port_draw_layers_view_fixed()) {
        renderer->world_gif(data, bytes);
    } else if (renderer != NULL) {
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

int port_gs_scales_live(void) {
    return renderer != NULL && renderer->set_scale != NULL && reference == NULL && port_options.render_width == 0;
}

int port_gs_scale_chosen(void) {
    return port_options.scale_auto ? PORT_SCALE_AUTO : port_options.scale;
}

int port_gs_set_scale(int chosen) {
    if (chosen != PORT_SCALE_AUTO && (chosen < 1 || chosen > PORT_GS_SCALE_MOST)) {
        return 0;
    }
    if (!port_gs_scales_live()) {
        return 0; /* (port_options.scale is the running renderer's: the next start's is the developer menu's) */
    }
    port_options.scale_auto = chosen == PORT_SCALE_AUTO;
    scale.asked = chosen;
    memset(&scale.automatic, 0, sizeof(scale.automatic));
    return 1;
}

/* The window lets go of the pictures, the renderer makes its own again at the new size (its GS memory kept). The
   pictures waiting for their times go with them. 1, or 0 when it could not: it draws as before. */
static int draw_at(PortScale wanted) {
    port_window_forget_pictures();
    timed.own_waiting = 0;
    timed.next_s = 0;
    if (!renderer->set_scale((uint32_t)wanted.across, (uint32_t)wanted.down)) {
        port_log("the renderer could not draw at %dx%d: it draws at %dx%d", wanted.across, wanted.down,
                 scale.drawn.across, scale.drawn.down);
        return 0;
    }
    port_log("the renderer draws at %dx from now (%d across)", wanted.down, wanted.across);
    scale.drawn = wanted;
    port_options.scale = wanted.down;
    return 1;
}

/* With the automatic resolution: the window's size looked at, and the scale changed once a new one has settled */
static void follow_window(void) {
    PortScale wanted;
    int width, height;

    if (!port_gs_scales_live() || !port_window_picture_size(&width, &height)) {
        return;
    }
    if (scale.automatic_most == 0) {
        scale.automatic_most = renderer->auto_scale_most != NULL ? renderer->auto_scale_most() : 1;
    }
    wanted = port_auto_scale(port_picture_shape(), width, height, scale.automatic_most, PORT_GS_SCALE_MOST);
    if (port_auto_scale_changes(&scale.automatic, scale.drawn, wanted) && !draw_at(wanted) && wanted.down > 1) {
        scale.automatic_most = wanted.down - 1;
    }
}

/* The scale asked for, taken at the vblank's start */
static void take_scale(void) {
    const int asked = scale.asked;

    scale.asked = 0;
    if (port_options.scale_auto) {
        follow_window();
    } else if (asked != 0) {
        const PortScale wanted = {(int)scale_across(asked), asked};

        if (wanted.down != scale.drawn.down || wanted.across != scale.drawn.across) {
            draw_at(wanted);
        }
    }
}

void port_gs_set_antialias(int method) {
    port_options.antialias = method;
    if (renderer != NULL && renderer->set_antialias != NULL) {
        renderer->set_antialias(method);
    } else if (renderer != NULL && method != PORT_AA_OFF) {
        port_log("the %s renderer has no anti-aliasing: the picture as drawn", renderer->name);
    }
}

void port_gs_set_anisotropy(int taps) {
    port_options.anisotropy = taps;
    if (renderer != NULL && renderer->set_anisotropy != NULL) {
        renderer->set_anisotropy(taps);
    } else if (renderer != NULL && taps != PORT_ANISO_OFF) {
        port_log("the %s renderer has no anisotropic filtering: the PS2's bilinear", renderer->name);
    }
}

void port_gs_set_screen_shader(int shader) {
    port_options.screen_shader = shader;
    if (renderer != NULL && renderer->set_screen != NULL) {
        renderer->set_screen(shader, &port_options.screen_look);
    } else if (renderer != NULL && shader != PORT_SCREEN_OFF) {
        port_log("the %s renderer has no screen shaders: the picture as drawn", renderer->name);
    }
}

void port_gs_describe(char *out, size_t size) {
    if (size == 0) {
        return;
    }
    if (renderer == NULL) {
        snprintf(out, size, "Renderer: none\n");
    } else if (renderer->describe != NULL) {
        renderer->describe(out, size);
    } else {
        snprintf(out, size, "Renderer: %s (it says nothing of its GPU)\n", renderer->name);
    }
}

int port_gs_frame_rate(void) {
    return port_pacing_rate(port_options.frame_rate, port_window_refresh_hz(), port_options.adaptive_sync);
}

void port_gs_set_frame_rate(int pictures_a_second) {
    port_options.frame_rate = pictures_a_second;
    if (port_gs_makes_pictures_between()) {
        renderer->set_frame_rate(port_gs_frame_rate());
    }
}

static void draw_billboard(const PortGsBillboard *billboard) {
    PortGsBillboard placed = *billboard;

    if (renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    placed.view_fixed = port_draw_layers_view_fixed();
    placed.layer = port_draw_layers_current();
    renderer->billboard(&placed);
}

static void draw_beam(const PortGsBeam *beam) {
    PortGsBeam placed = *beam;

    if (renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    placed.view_fixed = port_draw_layers_view_fixed();
    placed.layer = port_draw_layers_current();
    renderer->beam(&placed);
}

PortScreenBatch *port_screen_begin(uint32_t *tag, PortLayerKind kind, uint32_t target) {
    uint32_t serial = screen_serial++;
    PortScreenBatch *batch = &screen_batches[serial % 32];
    batch->layer = (PortScreenLayer){kind, target, target};
    batch->count = 0;
    batch->tag = tag;
    batch->mark = tag[2] = PORT_SCREEN_LAYER_MARK | (serial & 0xffffu);
    return batch;
}

int port_screen_submit(const uint32_t *tag) {
    PortScreenBatch *batch = &screen_batches[tag[2] % 32];
    if (!port_screen_passes_on() || batch->tag != tag || batch->mark != tag[2] || !tag[1] ||
        batch->count > PORT_SCREEN_QUADS) {
        return 0;
    }
    batch->tag = NULL;
    if (batch->count) {
        PortGsUi draw = {batch->quads, batch->count, 0, port_draw_layers_current(), NULL};
        draw.screen = batch->layer;
        renderer->ui(&draw);
        port_census_add(PORT_CENSUS_SCREEN_PASSES, 1);
    }
    return 1;
}

void port_screen_clear(uint32_t target, uint32_t colour, uint32_t depth) {
    PortGsUiQuad quad = {0};
    PortGsUi draw = {&quad, 1, 0, 0, NULL};
    draw.screen = (PortScreenLayer){PORT_LAYER_CLEAR, target};
    quad.v[0].rgba = colour;
    quad.v[0].z = (float)depth;
    renderer->ui(&draw);
    port_census_add(PORT_CENSUS_SCREEN_PASSES, 1);
}

int port_screen_passes_on(void) {
    return port_ui_on() && !getenv("STA_SCREEN_RECORD_FALLBACK");
}

/* Coordinates in logical frame pixels, independent of the HUD anchors. */
static PortGsUiQuad screen_rect(float x0, float y0, float x1, float y1, uint32_t rgba) {
    PortGsUiQuad quad = {0};
    quad.triangles = 3;
    for (unsigned i = 0; i < 4; ++i) {
        quad.v[i].x = (i & 2) ? x1 : x0;
        quad.v[i].y = (i & 1) ? y1 : y0;
        quad.v[i].u = (i & 2) ? 640.0f : 0.0f;
        quad.v[i].v = (i & 1) ? 448.0f : 0.0f;
        quad.v[i].rgba = rgba;
    }
    return quad;
}

int port_screen_movie(const uint8_t *pixels, int width, int height) {
    if (!port_screen_passes_on() || width != 640 || height != 448) return 0;
    PortGsUiQuad quad = screen_rect(0, 0, 640, 448, pixels ? 0x80808080u : 0);
    PortGsUi draw = {&quad, 1, 0, 0, NULL};
    draw.screen.kind = PORT_LAYER_MOVIE;
    draw.movie = pixels;
    renderer->ui(&draw);
    if (!pixels) {
        // The movie player clears both contiguous display buffers.
        draw.screen.target = 0x1180;
        renderer->ui(&draw);
    }
    port_census_add(PORT_CENSUS_SCREEN_PASSES, pixels ? 1 : 2);
    return 1;
}

int port_gs_screen_pass(uint32_t mark, uint32_t qwords, uint32_t frame) {
    const uint32_t history = 0x15Eu * 32;
    uint32_t target = frame & 0xffffu;
    PortGsUiQuad quads[2];
    PortGsUi draw = {quads, 1, 0, port_draw_layers_current(), NULL};

    if (!port_screen_passes_on() || (target != 0 && target != 0x1180)) {
        return 0;
    }
    draw.screen.target = draw.screen.source = target;
    if (mark == PORT_PASS_HISTORY && qwords == 8) {
        draw.screen.kind = PORT_LAYER_HISTORY;
        draw.screen.target = history;
        quads[0] = screen_rect(0, 0, 320, 224, 0x80808080u);
    } else if (mark == PORT_PASS_FLASH && qwords == 5) {
        draw.screen.kind = PORT_LAYER_FLASH;
        draw.screen.source = history;
        draw.screen.inset = frame >> 16;
        quads[0] = screen_rect(0, 0, 640, 448, 0x80808080u);
        for (unsigned i = 0; i < 4; ++i) {
            quads[0].v[i].u *= 0.5f;
            quads[0].v[i].v *= 0.5f;
        }
    } else if (mark == PORT_PASS_LETTERBOX && qwords == 6) {
        draw.screen.kind = PORT_LAYER_LETTERBOX;
        quads[0] = screen_rect(0, 0, 640, 44, 0);
        quads[1] = screen_rect(0, 404, 640, 448, 0);
        draw.count = 2;
    } else if ((mark & ~255u) == PORT_PASS_FADE && qwords == 31) {
        const uint32_t level = mark & 255u;
        if (level > 128) {
            draw.screen.kind = PORT_LAYER_BRIGHTEN;
            quads[0] = screen_rect(0, 0, 640, 448, 0x80000000u | level * 0x010101u);
        } else {
            draw.screen.kind = PORT_LAYER_FILTER;
            quads[0] = screen_rect(0, 0, 640, 448, (128 - level) << 24);
        }
    } else {
        return 0;
    }
    renderer->ui(&draw);
    port_census_add(PORT_CENSUS_SCREEN_PASSES, 1);
    return 1;
}

static int draw_ui(const PortGsUi *ui) {
    const uint32_t context = (ui->prim >> 9) & 1u;
    const uint32_t layer = port_draw_layers_current();
    const int presentation = squeeze_ready && squeeze.draw_offset_x[context] == SQUEEZE_FRAME_OFFSET_X &&
                             squeeze.drawn_width[context] == 640;
    const int animation = squeeze_ready && !presentation && layer == 0 && (ui->prim & 7u) == 3u;
    PortGsUi placed = *ui;
    PortGsUiQuad adjusted[PORT_UI_MAX_QUADS];
    uint32_t i;

    if ((!presentation && !animation) || ui->count > PORT_UI_MAX_QUADS) {
        return PORT_UI_TARGET;
    }
    if (presentation && (ui->prim & 0x10u)) {
        for (i = 0; i < GS_SQUEEZE_DRAWN; ++i) {
            if (squeeze.drawn_tbp[i] == squeeze.tbp[context] + 1) {
                return PORT_UI_FEEDBACK; /* a sampled framebuffer, with the original packet layout */
            }
        }
    }
    if (presentation && port_widescreen()) {
        memcpy(adjusted, ui->quads, ui->count * sizeof(adjusted[0]));
        port_ui_widescreen(adjusted, ui->count, ui->prim, port_picture_shape(), squeeze.mark,
                           (float)port_widescreen_hud_inset() / 16.0f);
        placed.quads = adjusted;
    }
    if (renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    placed.layer = layer;
    renderer->ui(&placed);
    port_census_add(PORT_CENSUS_UI_BATCHES, 1);
    port_census_add(PORT_CENSUS_UI_QUADS, placed.count);
    if (animation) {
        port_census_add(PORT_CENSUS_UI_OFFSCREEN, 1);
    }
    if (placed.surface.valid) {
        port_census_add(PORT_CENSUS_UI_DIRECT_MATERIAL, 1);
    }
    return 1;
}

static void draw_model(const PortGsModel *model) {
    PortGsModel placed = *model;

    if (renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    placed.view_fixed = port_draw_layers_view_fixed();
    placed.layer = port_draw_layers_current();
    renderer->model(&placed);
}

int port_gs_takes_meshes(void) {
    return !port_draw_reference_only() && port_options.native_draw && renderer != NULL && renderer->mesh != NULL;
}

/* (the game's thread, as port_gs_gif) */
void port_gs_mesh(const PortGsMesh *mesh) {
    static ZoneId zone;
    int zoned;

    if (renderer != NULL && renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    zoned = port_zone_begin(port_zone_named(&zone, "gs: meshes", ZONE_WORK));

    if (recording_now()) {
        gs_stream_gif(recording, 1, mesh->strip, mesh->strip_bytes);
    }
    {
        PortGsMesh placed = *mesh;

        placed.view_fixed = port_draw_layers_view_fixed();
        renderer->mesh(&placed);
    }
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

/* (port/include/port/platform.h) */
void port_gs_mesh_left_out(const PortGsMesh *mesh) {
    if (port_gs_takes_meshes()) {
        PortGsMesh placed = *mesh;

        placed.view_fixed = port_draw_layers_view_fixed();
        renderer->mesh(&placed);
    }
}

/* (port/include/port/platform.h) */
void port_gs_mesh_frame_piece(const void *data, size_t bytes) {
    if (bytes == 0) {
        return;
    }
    port_gs_mesh_piece(data, bytes);
    if (renderer->frame_piece != NULL) {
        renderer->frame_piece(data, bytes);
    } else {
        renderer->gif(1, data, bytes);
    }
}

/* the vblank as --dump-at counts it (port_script_vblank) */
static long long dump_vblank(void) {
    return vblanks + (long long)(port_script_vblank() - port_vblank_count());
}

static void dump(const PortGsFrame *frame, const char *suffix) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/frame_%06lld%s.png", port_options.dump_frames, dump_vblank(), suffix);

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
static void compare(const PortGsFrame *drawn, const PortGsFrame *gs, int field) {
    PortGsFrame small;
    const PortGsFrame *native = drawn;
    uint64_t off = 0, sum = 0, pixels;

    /* (a picture drawn wider across than down is not shrunk: its sizes differ, and that is logged) */
    if (gs->width != 0 && drawn->width == gs->width * (uint32_t)port_options.scale && port_options.scale > 1 &&
        drawn->height == gs->height * (uint32_t)port_options.scale) {
        if (shrunk_pixels == NULL) {
            shrunk_pixels = alloc_picture();
        }
        small = *drawn;
        small.rgba = shrunk_pixels;
        small.width = gs->width;
        small.height = gs->height;
        if (picture_shrink(drawn->rgba, drawn->width, drawn->height, (uint32_t)port_options.scale, shrunk_pixels)) {
            native = &small;
        }
    }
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
static unsigned wanted(int dumping, int showing, int small) {
    unsigned want = 0;

    if (dumping) {
        want |= PORT_GS_PIXELS;
    }
    if (showing) {
        want |= port_window_takes_images() ? PORT_GS_IMAGE : PORT_GS_PIXELS;
    }
    if (small) {
        want |= PORT_GS_SMALL;
    }
    return want;
}

/* The pictures' period on the host's clock at rate: a whole number a vblank at the PS2's 59.94, else the rate's own */
static double picture_period_s(int rate) {
    return rate % PORT_PACING_VBLANKS == 0 ? VBLANK_SECONDS * PORT_PACING_VBLANKS / (double)rate : 1.0 / (double)rate;
}

/* A vblank's pictures, every one on one clock (port_pacing_clock_moments): its own, shown at own_shown_s (when
   own_shown) showing own_phase, and the pictures between, at between_s, phases from the vblank's moment */
typedef struct {
    int own_shown;
    double own_shown_s;
    float own_phase;
    int count;
    float phases[PORT_PACING_MOMENTS_MOST];
    double between_s[PORT_PACING_MOMENTS_MOST];
} VblankPictures;

/* The vblank's pictures, its moment own_s. Without pictures between (30 a second, or a renderer that makes none) its
   own alone, at own_s. With them, on the clock: with VSync at the screen's rate the screen's refreshes (or every second or third of
   them: port_pacing_refreshes_each), each picture
   given half a refresh before its refresh to be ready for it; else the host's clock at the rate (Holyland's every
   picture on its clock). */
static VblankPictures vblank_pictures(double own_s) {
    const int rate = port_gs_frame_rate();
    const double vblank_s =
        port_game_speed_now_q() != PORT_GAME_SPEED_LEAST_Q ? port_vblank_wall_seconds() : VBLANK_SECONDS;
    VblankPictures p = {1, own_s, 0.0f, 0, {0}, {0}};
    double origin_s = 0.0, period_s = picture_period_s(rate), early_s = 0.0, own_at_s;
    double refresh_s, refresh_period_s;
    const int refreshes = port_pacing_refreshes_each(rate, port_window_refresh_hz());

    if (renderer->between == NULL || !port_gs_makes_pictures_between() || own_s <= 0 || !port_pacing_makes_between(rate)) {
        return p;
    }
    if (refreshes > 0 && port_window_refresh(refreshes, &refresh_s, &refresh_period_s)) {
        origin_s = refresh_s;
        period_s = refresh_period_s;
        early_s = 0.5 * refresh_period_s / refreshes;
    }
    p.count = port_pacing_clock_moments(own_s, vblank_s, origin_s, period_s, &own_at_s, p.phases, p.between_s,
                                        PORT_PACING_MOMENTS_MOST);
    p.own_shown = own_at_s > 0.0;
    p.own_shown_s = p.own_shown ? own_at_s - early_s : own_s;
    p.own_phase = p.own_shown ? (float)((own_at_s - own_s) / vblank_s) : 0.0f;
    for (int i = 0; i < p.count; i++) {
        p.between_s[i] -= early_s;
    }
    return p;
}

/* Use the same clock and phase naming as the flash analysis tools.
   Keep phase zero's original filename. Do not manufacture a repeat on cuts. */
static void dump_phase(const PortGsFrame *frame) {
    int phase = (int)(frame->phase * 1000 + 0.5f);
    char suffix[16] = "";
    if (phase > 0) snprintf(suffix, sizeof(suffix), "_%03d", phase < 1000 ? phase : 999);
    dump(frame, suffix);
}

void port_gs_vblank(void) {
    const uint64_t *privileged = EE_HW(const uint64_t *, GS_PRIVILEGED);
    int field = (*EE_HW(volatile uint64_t *, GS_CSR) & CSR_FIELD) != 0;
    PortGsFrame frame = {0, 0, frame_pixels, 0, {0, 0, 0, 0, 0}, 0, 0.0f, 0};
    int dumping, showing, keeping, got, at_its_time;
    VblankPictures pictures = {1, 0.0, 0.0f, 0, {0}, {0}};

    if (recording_now()) {
        gs_stream_vsync(recording, privileged, field);
    }
    vblanks++;
    port_debug_at_vblank(port_script_vblank());
    port_flash_vblank();
    if (renderer == NULL) {
        return;
    }
    take_scale();
    dumping = port_options.dump_frames != NULL &&
              (port_options.dump_at != NULL ? vblank_list_has(port_options.dump_at, dump_vblank())
                                            : port_options.dump_every > 0 && dump_vblank() >= port_options.dump_from &&
                                                  dump_vblank() % port_options.dump_every == 0);
    showing = port_window_is_open();
    keeping = port_flash_wants_pictures();
    frame.want = wanted(dumping, showing, keeping || port_save_picture_wanted());
    /* (a picture shown by its time: the pacing's; with --fast, now) */
    at_its_time = showing && renderer->take_picture != NULL && (frame.want & PORT_GS_IMAGE);
    if (at_its_time && !port_options.fast) {
        pictures = vblank_pictures(port_vblank_due_s());
        frame.shown_s = pictures.own_shown_s;
        frame.phase = pictures.own_phase;
        frame.never_shown = !pictures.own_shown;
    } else if (dump_phases && dumping) {
        pictures = vblank_pictures((double)vblanks * VBLANK_SECONDS);
        frame.phase = pictures.own_phase;
    }
    got = renderer_vsync(privileged, field, frame.want != 0 ? &frame : NULL);
    if ((got & (PORT_GS_PIXELS | PORT_GS_SMALL)) && keeping) {
        port_flash_keep(&frame, port_vblank_count());
    }
    if (got & (PORT_GS_PIXELS | PORT_GS_SMALL)) {
        port_save_picture_take(frame.rgba, (int)frame.width, (int)frame.height);
    }
    if (reference != NULL) {
        PortGsFrame other = {0, 0, reference_pixels, dumping ? PORT_GS_PIXELS : 0u, {0, 0, 0, 0, 0}, 0, 0.0f, 0};

        if (reference->vsync(privileged, field, dumping ? &other : NULL) && (got & PORT_GS_PIXELS) && dumping) {
            dump(&frame, port_options.renderer == PORT_RENDERER_SCENE ? "_scene" : "_native");
            dump(&other, "_gs");
            compare(&frame, &other, field);
        }
    } else if ((got & PORT_GS_PIXELS) && dumping) {
        if (dump_phases) {
            dump_phase(&frame);
            for (int i = 0; i < pictures.count; ++i) {
                frame.phase = pictures.phases[i];
                if (renderer->capture_between(&frame) & PORT_GS_PIXELS) dump_phase(&frame);
            }
        } else {
            dump(&frame, "");
        }
    }
    if (at_its_time) {
        for (int i = 0; i < pictures.count; i++) {
            renderer->between(pictures.phases[i], pictures.between_s[i]);
        }
        timed.own_waiting = 1;
        timed.next_s = 0;
        if (port_options.fast) {
            show_own();
        }
        return;
    } else if (showing) {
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

/* ---- Save states (port/include/port/savestate.h) ----------------------------------------------- */
const char *port_gs_state_busy(void) {
    if (renderer == NULL || renderer->state == NULL) {
        return "this renderer takes no save states yet (scene and gs do)";
    }
    if (reference != NULL) {
        return "renderers are being compared (--compare-renderers)";
    }
    return NULL;
}

/* The scene renderer may be switched between draw modes on a restart.
   Consume the same bytes either way. A missing resource leaves the original
   chain available for this one frame, with upload bypass disabled. */
static void pending_frame(PortStateIo *io, PendingDrawState *snapshot) {
    uint8_t native = port_draw_native_on() != 0;
    PORT_STATE(io, native);
    if (!native) return;

    if (!port_draw_pending(snapshot) || !port_ui_pending(snapshot)) {
        PORT_FATAL("could not transfer the pending native frame");
    }
    port_draw_layers_state(io);
    PORT_STATE(io, screen_serial);
    for (size_t i = 0; i < sizeof(screen_batches) / sizeof(screen_batches[0]); ++i) {
        PortScreenBatch *batch = &screen_batches[i];
        PORT_STATE(io, batch->tag); /* points into the fixed-address game packet buffer */
        if (batch->tag) {
            PORT_STATE(io, batch->layer);
            PORT_STATE(io, batch->mark);
            PORT_STATE(io, batch->count);
            if (batch->count > PORT_SCREEN_QUADS) PORT_FATAL("invalid saved screen layer");
            port_state_bytes(io, batch->quads, sizeof(batch->quads[0]) * batch->count);
        }
    }
    /* Restore layout and target tracking. A squeeze run and its pointers
       into scratch storage live only for the duration of a single GIF call. */
    PORT_STATE(io, squeeze_ready);
    if (squeeze_ready) {
        if (io->loading) gs_squeeze_init(&squeeze, SQUEEZE_FRAME_OFFSET_X, 640, 0);
        PORT_STATE(io, squeeze.mark);
        PORT_STATE(io, squeeze.draw_offset_x);
        PORT_STATE(io, squeeze.tbp);
        PORT_STATE(io, squeeze.drawn_width);
        PORT_STATE(io, squeeze.drawn_tbp);
        PORT_STATE(io, squeeze.drawn_next);
        for (int i = 0; i < 4; ++i) {
            port_state_bytes(io, &squeeze.paths[i], offsetof(GsSqueezePath, uv));
        }
    }
    if (io->loading && (!port_draw_native_on() || snapshot->missing)) {
        if (port_draw_native_on()) port_log("state: pending texture unavailable, using saved packets");
        port_draw_forget();
        port_ui_forget();
        memset(screen_batches, 0, sizeof(screen_batches));
    }
}

/* The renderer's name, then its own state: a state loads only into the renderer that saved it */
void port_gs_state(PortStateIo *io) {
    char name[16] = {0};

    snprintf(name, sizeof(name), "%s", renderer->name);
    PORT_STATE(io, name);
    if (io->loading && strncmp(name, renderer->name, sizeof(name)) != 0) {
        PORT_FATAL("a save state of the %.16s renderer loaded into %s (port_state_host checks this first)", name,
                   renderer->name);
    }
    PORT_STATE(io, vblanks); /* (the vsyncs counted: the dumps' and the recording's vblank numbers) */
    if (io->loading) {
        memset(&timed, 0, sizeof(timed)); /* (no picture of the run left waiting) */
        /* Never retain the previous session's transient allocations. */
        squeeze_ready = 0;
        port_draw_forget();
        port_ui_forget();
        memset(screen_batches, 0, sizeof(screen_batches));
    }
    io->scene_assets = NULL;
    PendingDrawState snapshot = {.io = io, .file_slot = port_game_texture_slot, .image = port_pending_image};
    PortSceneAssets assets = {0};
    PortModelBatchVertices *blocks = NULL;
    if (renderer->model) pending_frame(io, &snapshot);
    if (io->loading && port_draw_native_on() && !snapshot.missing && port_pacing_makes_between(port_gs_frame_rate())) {
        blocks = port_draw_restore_blocks(&assets.block_count);
        assets.blocks = blocks;
        assets.images = snapshot.images;
        assets.image_count = snapshot.count;
        io->scene_assets = &assets;
    }
    renderer->state(io);
    io->scene_assets = NULL;
    free(blocks);
    free(snapshot.images);
}

const char *port_gs_renderer_name(void) {
    return renderer != NULL ? renderer->name : "none";
}
