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

#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/debug_at.h"
#include "port/draw_census.h"
#include "port/draw_layers.h"
#include "port/draw_record.h"
#include "port/model_textures.h"
#include "port/flash_recorder.h"
#include "port/gs_backend.h"
#include "port/gs_squeeze.h"
#include "port/savestate.h"
#include "port/gs_stream.h"
#include "port/game_speed.h"
#include "port/model_maths.h"
#include "port/model_vertices.h"
#include "port/host.h"
#include "port/pacing.h"
#include "port/platform.h"
#include "port/picture_shrink.h"
#include "port/png.h"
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
static GsStreamWriter *recording; /* --record-gs */

/* Pictures at their times: the vblank's own picture waiting for its time (the pacing's wait), and the count */
static struct {
    int own_waiting;            /* the vblank's own is shown at the wait's end, with the window's events */
    int own_left_out;           /* and no tick of the pictures' clock in its vblank (a game speed): taken, not shown */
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

static void close_renderers(void) {
    if (timed.own_shown != 0) {
        port_log("pictures shown at their times: %llu at the vblanks' ends (with the window's events), %llu as the game "
                 "ran or waited",
                 timed.own_shown, timed.between_shown);
        timed.own_shown = timed.between_shown = 0;
    }
    if (port_draw_native_on()) {
        PortDrawNativeTally t = port_draw_native_tally();

        port_log("--draw native: %llu records, %llu batches drawn from their records; %llu vertex conversions handed "
                 "to the renderer; %llu batches without a record, %llu not convertible (not drawn)",
                 (unsigned long long)t.records, (unsigned long long)t.batches, (unsigned long long)t.conversions,
                 (unsigned long long)t.lost, (unsigned long long)t.not_converted);
        port_log("--draw native: %llu textures decoded from their files; %llu textured batches drawn with one, %llu "
                 "with the GS's",
                 (unsigned long long)t.textures, (unsigned long long)t.textured, (unsigned long long)t.textured_by_gs);
        port_log("--draw native: %llu light maps taken from the game's; %llu light-mapped passes drawn with one, %llu "
                 "with the GS's",
                 (unsigned long long)t.light_maps, (unsigned long long)t.light_mapped,
                 (unsigned long long)t.light_mapped_by_gs);
        port_log("--draw native: %llu animated textures handed to the renderer to draw (%llu layers not decoded); %llu "
                 "batches drawn with one",
                 (unsigned long long)t.animations, (unsigned long long)t.layers_not_decoded,
                 (unsigned long long)t.animated);
        port_log("--draw native: %llu billboard runs handed to the renderer, %llu particles (%llu fogged, not drawn "
                 "so); %llu runs textured with the GS's",
                 (unsigned long long)t.billboards, (unsigned long long)t.particles,
                 (unsigned long long)t.particles_fogged, (unsigned long long)t.billboards_textured_by_gs);
        port_log("--draw native: %llu shadows handed to the renderer, %llu kagg triangles placed, %llu drawn out as "
                 "volumes; %llu volumes' vertices and %llu kagg records lost",
                 (unsigned long long)t.shadows, (unsigned long long)t.shadow_triangles,
                 (unsigned long long)t.shadow_volumes, (unsigned long long)t.shadow_vertices_lost,
                 (unsigned long long)t.shadows_lost);
        port_log("--draw native: %llu 2D records handed to the renderer, %llu vertices; %llu textured naming a decoded "
                 "texture, %llu with the GS's; %llu lost",
                 (unsigned long long)t.flats, (unsigned long long)t.flat_vertices,
                 (unsigned long long)t.flats_textured, (unsigned long long)t.flats_textured_by_gs,
                 (unsigned long long)t.flats_lost);
        PortModelTexturesTally tt = port_model_textures_tally();
        port_log("--draw native: textures found again %llu times, hashed %llu times (%.1f MB), %llu not decodable, %llu "
                 "kept",
                 (unsigned long long)tt.found, (unsigned long long)tt.hashed, (double)tt.hashed_bytes / (1 << 20),
                 (unsigned long long)tt.not_decoded, (unsigned long long)tt.kept);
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

/* The renderer's scale across (Holyland's port_gs_native_scale_x): with widescreen on, the picture is the GS's frame
   shown at its shape, so it is drawn with more pixels across than down (port_shape_scale_x: 16:9 at --scale 1, 2
   across), so a GS pixel is never wider on the screen than a drawn pixel is tall; held to PORT_GS_SCALE_MOST, the
   scene renderer's pictures being less than 2048 across (Citadel's, not Holyland's 6). The shape at the start. */
static uint32_t scale_across(void) {
    int x = port_widescreen() ? port_shape_scale_x(port_picture_shape(), port_options.scale) : port_options.scale;

    return (uint32_t)(x > PORT_GS_SCALE_MOST ? PORT_GS_SCALE_MOST : x);
}

/* --draw native (docs/plans/native-renderer.md, step 2c): the model batches drawn by the renderer from their draw
   records, VU1 given none. Only where the renderer takes them, and nothing needs VU1's packets: no reference to
   compare with, no recording, not the record check (which compares the records with VU1's runs). */
static void choose_draw(void) {
    const char *why = NULL;

    if (!port_options.draw_native) {
        return;
    }
    if (renderer->model_batch == NULL || renderer->billboards == NULL || renderer->shadows == NULL ||
        renderer->flat == NULL) {
        why = "the renderer draws no records";
    } else if (reference != NULL) {
        why = "paraLLEl-GS, compared, takes VU1's packets";
    } else if (port_options.record_gs != NULL) {
        why = "--record-gs records VU1's packets";
    } else if (port_draw_check_on()) {
        why = "STA_SCENE_RECORD_CHECK compares the records with VU1's runs";
    }
    if (why != NULL) {
        port_log("--draw ps2: %s", why);
        port_options.draw_native = 0;
        return;
    }
    port_draw_set_native(1);
    port_log("--draw native: the models, the effects' billboards, the shadows and the 2D drawn from their draw records, "
             "not by VU1");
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
    if (!renderer->open(reference != NULL ? PORT_GS_PICTURE_SAME_VBLANK : PORT_GS_PICTURE_LATER, scale_across(),
                        (uint32_t)port_options.scale)) {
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
    choose_draw();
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

/* The vblank's own picture at its time: the newest handed out by now, shown with the window's events and the menu */
static void show_own(void) {
    static ZoneId zone;
    PortGsFrame frame = {0, 0, NULL, PORT_GS_IMAGE, {0, 0, 0, 0, 0}, 0, 0.0f};
    int zoned = port_zone_begin(port_zone_named(&zone, "window: the picture shown", ZONE_WORK));

    timed.own_waiting = 0;
    if (renderer->take_picture(port_wall_seconds(), &frame.image, &timed.next_s) && !timed.own_left_out) {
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

/* the reader made, and the picture's shape and HUD area as they are now */
static void squeeze_now(void) {
    if (!squeeze_ready) {
        gs_squeeze_init(&squeeze, SQUEEZE_FRAME_OFFSET_X, 640, 0);
        squeeze_ready = 1;
    }
    squeeze.shape = port_picture_shape();
    squeeze.hud_inset = port_widescreen_hud_inset();
}

static const void *squeezed(int path, const void *data, size_t bytes) {
    squeeze_now();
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
    data = squeezed(path, data, bytes);
    port_census_add(census_of(path), bytes / 16);
    if (renderer != NULL && renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    if (recording_now()) {
        gs_stream_gif(recording, path, data, bytes);
    }
    zoned = port_zone_begin(port_zone_named(&zone, "gs: GIF packets", ZONE_WORK));
    if (renderer != NULL && renderer->world_gif != NULL && path == 1 && kicks == PORT_GS_KICKS_WORLD &&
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

static int scale_asked; /* (the game's thread) a scale to draw at from the next vblank; 0 none */

int port_gs_scales_live(void) {
    return renderer != NULL && renderer->set_scale != NULL && reference == NULL;
}

int port_gs_set_scale(int scale) {
    if (scale < 1 || scale > PORT_GS_SCALE_MOST) {
        return 0;
    }
    if (!port_gs_scales_live()) {
        return 0; /* (port_options.scale is the running renderer's: the next start's is the developer menu's) */
    }
    scale_asked = scale;
    return 1;
}

/* The scale asked for, taken at the vblank's start: the window lets go of the pictures, the renderer makes its own
   again at the new size (its GS memory kept). The pictures waiting for their times go with them. */
static void take_scale(void) {
    int was = port_options.scale;

    if (scale_asked == 0 || scale_asked == was) {
        scale_asked = 0;
        return;
    }
    port_options.scale = scale_asked;
    scale_asked = 0;
    port_window_forget_pictures();
    timed.own_waiting = 0;
    timed.next_s = 0;
    if (!renderer->set_scale(scale_across(), (uint32_t)port_options.scale)) {
        port_log("the renderer could not draw at %dx: it draws at %dx", port_options.scale, was);
        port_options.scale = was;
        return;
    }
    port_log("the renderer draws at %dx from now", port_options.scale);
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

int port_gs_takes_meshes(void) {
    return port_options.native_draw && renderer != NULL && renderer->mesh != NULL;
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

/* (port/include/port/platform.h; the game's thread, as port_gs_mesh) */
void port_gs_model_vertices(uint64_t serial, const PortModelVertex *vertices, uint32_t count,
                            const float (*targets)[4], uint32_t target_count) {
    renderer->model_vertices(serial, vertices, count, targets, target_count);
}

void port_gs_model_vertices_dropped(uint64_t serial) {
    if (renderer != NULL) {
        renderer->model_vertices_dropped(serial);
    }
}

void port_gs_model_texture(uint64_t serial, const uint32_t *texels, uint32_t width, uint32_t height, uint32_t levels) {
    renderer->model_texture(serial, texels, width, height, levels);
}

void port_gs_model_texture_dropped(uint64_t serial) {
    if (renderer != NULL) {
        renderer->model_texture_dropped(serial);
    }
}

void port_gs_model(const PortModelSetup *setup, PortGsModelPlace *place) {
    place->view_fixed = port_draw_layers_view_fixed();
    renderer->model(setup, place);
}

void port_gs_model_animation(const PortGsAnimation *animation) {
    if (renderer->model_animation != NULL) {
        renderer->model_animation(animation);
    }
}

void port_gs_billboards(PortGsBillboards *billboards) {
    billboards->view_fixed = port_draw_layers_view_fixed();
    renderer->billboards(billboards);
}

void port_gs_shadows(const PortGsShadows *shadows) {
    renderer->shadows(shadows);
}

/* (step 5b) the record's places squeezed as its packet's would have been (by the registers the reader has met in
   the chain before it, the game's last mark) */
void port_gs_flat(PortGsFlat *flat) {
    static PortDrawFlatVertex moved[PORT_DRAW_FLAT_VERTICES]; /* (the game's thread alone) */
    GsSqueezePoint points[PORT_DRAW_FLAT_VERTICES];
    uint32_t count = flat->vertex_count < PORT_DRAW_FLAT_VERTICES ? flat->vertex_count : PORT_DRAW_FLAT_VERTICES;

    squeeze_now();
    if (port_widescreen() && count != 0) {
        int uv = (flat->prim & 0x110u) == 0x110u; /* (TME and FST: a UV, which an edge cuts; not ST) */

        for (uint32_t i = 0; i < count; i++) {
            const PortDrawFlatVertex *v = &flat->vertices[i];

            points[i].x = (int32_t)(v->x * 16.0f);
            points[i].y = (int32_t)(v->y * 16.0f);
            points[i].u = uv ? (int32_t)(v->u * 16.0f) : 0;
            points[i].v = uv ? (int32_t)(v->v * 16.0f) : 0;
            points[i].has_uv = uv;
        }
        gs_squeeze_points(&squeeze, (uint32_t)flat->prim, points, count);
        for (uint32_t i = 0; i < count; i++) {
            moved[i] = flat->vertices[i];
            moved[i].x = (float)(points[i].x & 0xFFFF) / 16.0f;
            moved[i].y = (float)(points[i].y & 0xFFFF) / 16.0f;
            if (uv) {
                moved[i].u = (float)points[i].u / 16.0f;
                moved[i].v = (float)points[i].v / 16.0f;
            }
        }
        flat->vertices = moved;
    }
    renderer->flat(flat);
}

void port_gs_model_batch(const PortGsModelBatch *batch) {
    static ZoneId zone;
    int zoned;

    if (renderer->take_picture != NULL) {
        show_due(port_wall_seconds());
    }
    zoned = port_zone_begin(port_zone_named(&zone, "gs: model batches", ZONE_WORK));
    renderer->model_batch(batch);
    if (zoned) {
        port_zone_end(zone);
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

/* The pictures' period on the host's clock at rate: a whole number a vblank at the PS2's 59.94, else the rate's own */
static double picture_period_s(int rate) {
    rate = rate < PORT_PACING_LEAST ? PORT_PACING_LEAST : rate;
    return rate % PORT_PACING_LEAST == 0 ? VBLANK_SECONDS * PORT_PACING_LEAST / (double)rate : 1.0 / (double)rate;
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
   own alone, at own_s. With them, on the clock: with VSync at the screen's rate the screen's refreshes, each picture
   given half a refresh before its refresh to be ready for it; else the host's clock at the rate (Holyland's every
   picture on its clock). */
static VblankPictures vblank_pictures(double own_s) {
    const int rate = port_gs_frame_rate();
    const double vblank_s =
        port_game_speed_now_q() != PORT_GAME_SPEED_LEAST_Q ? port_vblank_wall_seconds() : VBLANK_SECONDS;
    VblankPictures p = {1, own_s, 0.0f, 0, {0}, {0}};
    double origin_s = 0.0, period_s = picture_period_s(rate), early_s = 0.0, own_at_s;
    double refresh_s, refresh_period_s;
    const int screen_hz = port_window_refresh_hz();

    if (renderer->between == NULL || !port_gs_makes_pictures_between() || own_s <= 0 || rate < PORT_PACING_LEAST) {
        return p;
    }
    if (screen_hz > 0 && rate >= screen_hz - 1 && port_window_refresh(&refresh_s, &refresh_period_s)) {
        origin_s = refresh_s;
        period_s = refresh_period_s;
        early_s = 0.5 * refresh_period_s;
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

void port_gs_vblank(void) {
    const uint64_t *privileged = EE_HW(const uint64_t *, GS_PRIVILEGED);
    int field = (*EE_HW(volatile uint64_t *, GS_CSR) & CSR_FIELD) != 0;
    PortGsFrame frame = {0, 0, frame_pixels, 0, {0, 0, 0, 0, 0}, 0, 0.0f};
    int dumping, showing, keeping, got, at_its_time;
    VblankPictures pictures = {1, 0.0, 0.0f, 0, {0}, {0}};

    if (recording_now()) {
        gs_stream_vsync(recording, privileged, field);
    }
    vblanks++;
    port_debug_at_vblank(port_vblank_count());
    port_flash_vblank();
    if (renderer == NULL) {
        return;
    }
    take_scale();
    dumping = port_options.dump_frames != NULL &&
              (port_options.dump_at != NULL ? vblank_list_has(port_options.dump_at, vblanks)
                                            : port_options.dump_every > 0 && vblanks >= port_options.dump_from &&
                                                  vblanks % port_options.dump_every == 0);
    showing = port_window_is_open();
    keeping = port_flash_wants_pictures();
    frame.want = wanted(dumping, showing, keeping);
    /* (a picture shown by its time: the pacing's; with --fast, now) */
    at_its_time = showing && renderer->take_picture != NULL && (frame.want & PORT_GS_IMAGE);
    if (at_its_time && !port_options.fast) {
        pictures = vblank_pictures(port_vblank_due_s());
        frame.shown_s = pictures.own_shown_s;
        frame.phase = pictures.own_phase;
    }
    got = renderer_vsync(privileged, field, frame.want != 0 ? &frame : NULL);
    if ((got & (PORT_GS_PIXELS | PORT_GS_SMALL)) && keeping) {
        port_flash_keep(&frame, port_vblank_count());
    }
    if (reference != NULL) {
        PortGsFrame other = {0, 0, reference_pixels, dumping ? PORT_GS_PIXELS : 0u, {0, 0, 0, 0, 0}, 0, 0.0f};

        if (reference->vsync(privileged, field, dumping ? &other : NULL) && (got & PORT_GS_PIXELS) && dumping) {
            dump(&frame, port_options.renderer == PORT_RENDERER_SCENE ? "_scene" : "_native");
            dump(&other, "_gs");
            compare(&frame, &other, field);
        }
    } else if ((got & PORT_GS_PIXELS) && dumping) {
        dump(&frame, "");
    }
    if (at_its_time) {
        for (int i = 0; i < pictures.count; i++) {
            renderer->between(pictures.phases[i], pictures.between_s[i]);
        }
        timed.own_waiting = 1;
        timed.own_left_out = !pictures.own_shown;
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
    }
    renderer->state(io);
}

const char *port_gs_renderer_name(void) {
    return renderer != NULL ? renderer->name : "none";
}
