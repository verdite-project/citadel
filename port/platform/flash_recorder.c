/* F8, the flash recorder (port/include/port/flash_recorder.h).

   Ownership: the ring (pixels, pictures, order) is the game thread's, except while a write is under way: from
   port_flash_record handing it over until port_flash_vblank sees the writer done, only the writer reads it, and the
   game thread does not touch it (port_flash_keep returns at once). The writer's results come back the same way:
   written before `done` is stored with release, read after it is loaded with acquire. */
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/captures.h"
#include "port/flash_recorder.h"
#include "port/flash_ring.h"
#include "port/log_ring.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/png.h"
#include "port/thread_name.h"

#define NOTICE_SECONDS 5.0
#define FOLDER_BYTES 1024

typedef struct {
    uint64_t vblank;
    double seconds; /* port_wall_seconds when it was kept */
    uint32_t width, height;
} FlashPicture;

static struct {
    float seconds;
    int registered; /* port_flash_shutdown at exit */

    /* the ring */
    uint32_t *pixels;       /* order.slots * slot_pixels */
    FlashPicture *pictures; /* order.slots */
    uint32_t slot_pixels;
    FlashRingOrder order;
    uint32_t refused_pixels; /* a ring for pictures this large could not be made: not tried again for them */

    /* the write under way */
    int writing;
    int done; /* (atomic: the writer's end) */
    char folder[FOLDER_BYTES];
    char *log_text;
    char *state_text;
    uint32_t written; /* the writer's: pictures written */
    uint32_t failed;  /* files that could not be written */
    int threaded;     /* the writer is a thread of its own, to be joined (else it ran on the game's thread) */
#ifdef _WIN32
    HANDLE thread;
#else
    pthread_t thread;
#endif
} flash;

/* ---- the options ---- */

int port_flash_parse(const char *value, float *seconds) {
    char *end;
    double s;

    if (strcmp(value, "off") == 0) {
        *seconds = 0.0f;
        return 1;
    }
    if (strcmp(value, "on") == 0) {
        *seconds = FLASH_SECONDS_DEFAULT;
        return 1;
    }
    s = strtod(value, &end);
    if (end == value || *end != '\0' || !(s >= 0.0 && s <= FLASH_SECONDS_MOST)) {
        return 0;
    }
    *seconds = (float)s;
    return 1;
}

void port_flash_set_seconds(float seconds) {
    flash.seconds = seconds;
    if (!flash.registered) {
        flash.registered = 1;
        if (atexit(port_flash_shutdown) != 0) {
            port_log("flash recorder: no exit handler (the writer is not waited for)");
        }
    }
}

float port_flash_seconds(void) {
    return flash.seconds;
}

int port_flash_wants_pictures(void) {
    return flash.seconds > 0.0f && !flash.writing;
}

/* ---- the ring ---- */

static void let_ring_go(void) {
    free(flash.pixels);
    free(flash.pictures);
    flash.pixels = NULL;
    flash.pictures = NULL;
    flash.slot_pixels = 0;
    flash.order = flash_ring_order(0);
}

/* A ring whose slots hold pictures of `pixels`: 1 when there is one */
static int make_ring(uint32_t pixels) {
    uint32_t slots = flash_ring_pictures(flash.seconds, 60, (uint64_t)pixels * 4, FLASH_RING_MOST_BYTES);

    let_ring_go();
    if (slots == 0) {
        return 0;
    }
    flash.pixels = malloc((size_t)slots * pixels * sizeof(uint32_t));
    flash.pictures = calloc(slots, sizeof(FlashPicture));
    if (flash.pixels == NULL || flash.pictures == NULL) {
        port_log("flash recorder: no memory for %u pictures of %u pixels: off for pictures this large", slots, pixels);
        let_ring_go();
        flash.refused_pixels = pixels;
        return 0;
    }
    flash.slot_pixels = pixels;
    flash.order = flash_ring_order(slots);
    port_log("flash recorder: keeping the last %u pictures (%.0f MB)", slots,
             (double)slots * pixels * 4 / (1024.0 * 1024.0));
    return 1;
}

void port_flash_keep(const PortGsFrame *picture, uint64_t vblank) {
    uint32_t pixels, slot;
    FlashPicture *kept;

    if (!port_flash_wants_pictures() || picture->width == 0 || picture->height == 0) {
        return;
    }
    if ((uint64_t)picture->width * picture->height > PORT_GS_FRAME_PIXELS) {
        return; /* (a renderer's bug: not a picture) */
    }
    pixels = picture->width * picture->height;
    if (pixels > flash.slot_pixels && (pixels == flash.refused_pixels || !make_ring(pixels))) {
        return;
    }
    slot = flash_ring_push(&flash.order);
    kept = &flash.pictures[slot];
    kept->vblank = vblank;
    /* (when it is due on the screen: the time it was read back lags by the renderer's work, more on a game frame's
       vblank, and made even vblanks look uneven) */
    kept->seconds = picture->shown_s > 0 ? picture->shown_s : port_wall_seconds();
    kept->width = picture->width;
    kept->height = picture->height;
    memcpy(flash.pixels + (size_t)slot * flash.slot_pixels, picture->rgba, (size_t)pixels * sizeof(uint32_t));
}

/* ---- what goes with the pictures (gathered on the game's thread) ---- */

/* The log ring's lines, one a line; NULL without memory */
static char *log_text(void) {
    size_t count = log_ring_count(), bytes = 1, at = 0;
    char *text;

    for (size_t i = 0; i < count; i++) {
        bytes += strlen(log_ring_line(i)) + 1;
    }
    text = malloc(bytes);
    if (text == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        size_t n = strlen(log_ring_line(i));

        memcpy(text + at, log_ring_line(i), n);
        text[at + n] = '\n';
        at += n + 1;
    }
    text[at] = '\0';
    return text;
}

static const char *renderer_name(void) {
    if (port_options.compare_renderers) {
        return "native (compared with paraLLEl-GS)";
    }
    switch (port_options.renderer) {
    case PORT_RENDERER_NATIVE: return "native";
    case PORT_RENDERER_GS: return "paraLLEl-GS";
    case PORT_RENDERER_SCENE: return "scene";
    default: return "none";
    }
}

/* The game's state now; NULL without memory */
static char *state_text(void) {
    PortPlayerView player = port_dev_player_view();
    char *text = malloc(1024);

    if (text == NULL) {
        return NULL;
    }
    if (player.present) {
        snprintf(text, 1024,
                 "vblank %llu\nrenderer %s\nflash seconds %.1f\nplayer area %u\nplayer position %.1f %.1f %.1f\n"
                 "player yaw %.4f\nplayer hp %d\n",
                 (unsigned long long)port_vblank_count(), renderer_name(), (double)flash.seconds, player.area_id,
                 (double)player.xyz[0], (double)player.xyz[1], (double)player.xyz[2], (double)player.yaw, player.hp);
    } else {
        snprintf(text, 1024, "vblank %llu\nrenderer %s\nflash seconds %.1f\nplayer none\n",
                 (unsigned long long)port_vblank_count(), renderer_name(), (double)flash.seconds);
    }
    return text;
}

/* ---- the writer ("sta-flash") ---- */

/* text into folder/name; 1 when written */
static int write_text(const char *name, const char *text) {
    char path[FOLDER_BYTES + 32];
    FILE *file;
    int ok;

    if (text == NULL) {
        return 0;
    }
    snprintf(path, sizeof(path), "%s/%s", flash.folder, name);
    file = fopen(path, "w");
    if (file == NULL) {
        return 0;
    }
    ok = fputs(text, file) >= 0;
    return (fclose(file) == 0) & ok;
}

static int write_list(void) {
    char path[FOLDER_BYTES + 32];
    FILE *list;
    double last;
    int ok;

    snprintf(path, sizeof(path), "%s/pictures.txt", flash.folder);
    list = fopen(path, "w");
    if (list == NULL) {
        return 0;
    }
    last = flash.order.count ? flash.pictures[flash_ring_slot(&flash.order, flash.order.count - 1)].seconds : 0.0;
    ok = fprintf(list, "# the flash recorder's pictures, oldest first: the file, the vblank, the phase (always 0: a\n"
                       "# vblank's own picture), seconds before the last\n") > 0;
    for (uint32_t k = 0; k < flash.order.count; k++) {
        const FlashPicture *p = &flash.pictures[flash_ring_slot(&flash.order, k)];

        ok &= fprintf(list, "%04u.png %llu %.3f %.4f\n", k, (unsigned long long)p->vblank, 0.0, last - p->seconds) > 0;
    }
    return (fclose(list) == 0) & ok;
}

static void write_all(void) {
    char path[FOLDER_BYTES + 32];

    port_name_thread("sta-flash");
    for (uint32_t k = 0; k < flash.order.count; k++) {
        uint32_t slot = flash_ring_slot(&flash.order, k);
        const FlashPicture *p = &flash.pictures[slot];

        snprintf(path, sizeof(path), "%s/%04u.png", flash.folder, k);
        if (port_png_write(path, flash.pixels + (size_t)slot * flash.slot_pixels, p->width, p->height)) {
            flash.written++;
        } else {
            flash.failed++;
        }
    }
    flash.failed += !write_list();
    flash.failed += !write_text("log.txt", flash.log_text);
    flash.failed += !write_text("state.txt", flash.state_text);
    __atomic_store_n(&flash.done, 1, __ATOMIC_RELEASE);
}

#ifdef _WIN32
static unsigned __stdcall writer(void *unused) {
    (void)unused;
    write_all();
    return 0;
}

/* _beginthreadex, not CreateThread: the game's PS2 kernel has its own CreateThread (kernel.c), and the
   CRT's starts the thread with the CRT set up for it */
static int start_writer(void) {
    flash.thread = (HANDLE)_beginthreadex(NULL, 0, writer, NULL, 0, NULL);
    return flash.thread != NULL;
}

static void join_writer(void) {
    WaitForSingleObject(flash.thread, INFINITE);
    CloseHandle(flash.thread);
}
#else
static void *writer(void *unused) {
    (void)unused;
    write_all();
    return NULL;
}

static int start_writer(void) {
    return pthread_create(&flash.thread, NULL, writer, NULL) == 0;
}

static void join_writer(void) {
    int error = pthread_join(flash.thread, NULL);

    if (error != 0) {
        port_log("flash recorder: the writer could not be joined (error %d)", error);
    }
}
#endif

/* ---- F8 ---- */

static void notice(const char *text) {
    port_overlay_notice(text, NOTICE_SECONDS);
}

void port_flash_record(void) {
    char text[FOLDER_BYTES + 128];

    if (flash.writing) {
        notice("flash recorder: still writing the last folder");
        return;
    }
    if (flash.seconds <= 0.0f) {
        notice("flash recorder: off (--flash-recorder SECONDS turns it on)");
        return;
    }
    if (!port_capture_path("flash", port_vblank_count(), NULL, flash.folder, sizeof(flash.folder)) ||
        !port_make_folder(flash.folder)) {
        snprintf(text, sizeof(text), "flash recorder: cannot make a folder in %s", port_captures_folder());
        notice(text);
        return;
    }
    flash.log_text = log_text();
    flash.state_text = state_text();
    flash.written = flash.failed = 0;
    __atomic_store_n(&flash.done, 0, __ATOMIC_RELAXED);
    port_png_init();
    flash.writing = 1;
    flash.threaded = start_writer();
    if (!flash.threaded) {
        /* (written here instead, the game held up for it) */
        port_log("flash recorder: no thread for the writer: writing on the game's thread");
        write_all();
    }
    snprintf(text, sizeof(text), "flash recorder: writing %u pictures to %s", flash.order.count, flash.folder);
    notice(text);
}

/* The write's end: the thread joined, the ring started afresh, what it wrote said */
static void finish_write(void) {
    char text[FOLDER_BYTES + 128];

    if (flash.threaded) {
        join_writer();
    }
    free(flash.log_text);
    free(flash.state_text);
    flash.log_text = flash.state_text = NULL;
    flash.order = flash_ring_order(flash.order.slots);
    flash.writing = 0;
    if (flash.failed) {
        snprintf(text, sizeof(text), "flash recorder: %u pictures written to %s; %u files could not be", flash.written,
                 flash.folder, flash.failed);
    } else {
        snprintf(text, sizeof(text), "flash recorder: %u pictures written to %s", flash.written, flash.folder);
    }
    notice(text);
}

void port_flash_vblank(void) {
    if (flash.writing && __atomic_load_n(&flash.done, __ATOMIC_ACQUIRE)) {
        finish_write();
    }
}

void port_flash_shutdown(void) {
    if (flash.writing) {
        if (flash.threaded) {
            join_writer(); /* (done or not: waited for) */
        }
        free(flash.log_text);
        free(flash.state_text);
        flash.log_text = flash.state_text = NULL;
        flash.writing = 0;
    }
    let_ring_go();
}
