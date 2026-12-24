/* Quick saves (port/include/port/quicksave.h): the host's side, as Holyland's. The requests (keys, the command line),
   the files, and the messages. The game's side is the patched game's src/game/core/quicksave.c.

   The file, <data folder>/quicksaves/quick<N>.staquick, every number little-endian whatever the build (written and
   read byte by byte, never as a C struct):
     0   "STAQUICK"
     8   u32 format version (QUICK_VERSION)
     12  u32 header size (QUICK_HEADER_SIZE): what follows it is the PC block
     16  u32 the save image's first word ("PCSa", its first chunk's tag)
     20  u32 the save image's size in bytes (SaveData's: 0x7C20)
     24  u32 the PC block's size
     28  u32 0
     32  u64 FNV-1a hash of the PC block and the image
     40  the PC block (port/platform/quick_info.c, 56 bytes): i64 time, i32 area, f32 x y z, f32 look heading,
         i32 hp hp_max mp mp_max cunes, u32 play seconds. The block's size is the format's minor version: a later
         one may append more, and a reader takes what it knows and skips the rest.
     then the save image, exactly as Save_StoreGame made it (the bytes a save point's save holds).

   Beside it, quick<N>.stastate: the save state taken at the end of the vblank the image was taken in
   (port/platform/savestate.c), which a load uses when this build made it (load_exact). A save removes the
   old state first, so a state is never older than its image.

   Requests from the keys come from the window's thread: they are taken over at the next vblank, on the game's.

   A load is taken wherever the game is (port_quick_vblank, by port/include/port/quick_load_rules.h). Its file is
   checked first: a bad one, or none, changes nothing. Then its exact state, which replaces the whole game at this
   vblank's end, in a movie too. Without one the image: the game takes it at its next frame where it can (in play, on
   the title screen), as before; anywhere else the game is first put back to its start point (port/platform/savestate.c:
   its first menu frame of the run, kept in memory), and takes the image there, so that nothing of a movie, a menu, an
   event or a death is left over. A load waits only for a memory card save being written, and for the program's start.

   The player is told how each request ended in a notice (port/include/port/overlay.h: a line near the foot of the
   picture for a few seconds, logged too): saved, loaded (exactly, or from the save image), or why not. A save says
   so once its file is written; a load once the game has it (an exact load: once its state is loaded, in
   port/platform/savestate.c; the image: once the player is back in play). The command line's requests that wait
   say nothing until they are taken. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#include "port/automap.h"
#include "port/data_dir.h"
#include "port/file_replace.h"
#include "port/host.h"
#include "port/memory_card.h"
#include "port/movie.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/quick_history.h"
#include "port/quick_info.h"
#include "port/quick_load_rules.h"
#include "port/quicksave.h"
#include "port/savestate.h"
#include "port/settings.h"

#define QUICK_VERSION 1u
#define QUICK_HEADER_SIZE 40u
#define QUICK_IMAGE_TAG 0x61534350u /* "PCSa" */
#define QUICK_IMAGE_MAX 0x40000u
#define REQUEST_VBLANKS 60 /* a key's save that the game has not taken by then is dropped */
#define MAX_CHUNKS 8
#define CHUNK_BYTES 32
#define MAX_AT 16
#define NOTICE_SECONDS 2.5

typedef struct {
    int kind; /* PORT_QUICK_ */
    int slot;
    char path[1100]; /* a file's (slot -1), or "" for the slot's */
    int patient;       /* the command line's: waits until the game can, and is never dropped */
    uint64_t asked_at; /* the vblank it was asked at (port_script_vblank, which no load puts back) */
    /* a load's: */
    int checked;       /* its file is good */
    int exact_tried;   /* it has no exact state this build can use */
    int declined;      /* the game looked, and could not take it where it is */
    uint64_t seen_at;  /* when the game last looked */
    int from_start;    /* the game is back at its start point for it: it takes it there */
    int told;          /* the player was told that it waits */
} Request;

typedef struct {
    uint64_t vblank;
    int slot;
    const char *path; /* --quick-load's FILE (slot -1), or NULL */
} At;

static const uint8_t quick_magic[8] = {'S', 'T', 'A', 'Q', 'U', 'I', 'C', 'K'};
static Request request;
static int key_kind, key_slot; /* (the window's thread: taken at the next vblank) */
static char message[512] = "";
static PortQuickInfo expected; /* what the last load should give */
/* The last image load (port_quick_loaded), for its notice once the player is placed: "slot N" or "the earlier
   save", and why the exact state was not used */
static char loaded_label[64], image_note[96];
static At save_at[MAX_AT], load_at[MAX_AT];
static int save_at_count, save_at_next, load_at_count, load_at_next;
/* What the game's save images look like (port_quick_image_form): their size and their chunks' headers */
static size_t form_size;
static struct {
    size_t offset;
    uint8_t header[CHUNK_BYTES];
} form_chunks[MAX_CHUNKS];
static int form_count;
static size_t form_chunk_bytes;

static void set_message(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void set_message(const char *fmt, ...) {
    char text[sizeof(message)];
    va_list args;
    uint32_t mode = port_host_float_begin(); /* (printf rounds as MXCSR says) */

    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    port_host_float_end(mode);
    /* (a request that waits says so once, not at every vblank) */
    if (strcmp(text, message) != 0) {
        memcpy(message, text, sizeof(message));
        port_log("quick: %s", message);
    }
}

/* What the player is told (port/include/port/overlay.h): a notice, logged as well */
static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void notice(const char *fmt, ...) {
    char text[256];
    va_list args;

    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    port_overlay_notice(text, NOTICE_SECONDS);
}

const char *port_quick_message(void) {
    return message[0] != 0 ? message : "no quick save taken or loaded yet";
}

/* ---- Where they go ---------------------------------------------------------------------------- */
/* 1, or 0 when the path does not fit */
static int slot_path(char *out, size_t size, int slot, int create) {
    int n = snprintf(out, size, "%s/quicksaves", port_data_dir());

    if (n < 0 || (size_t)n >= size || (create && !data_dir_make_folders(out))) {
        return 0;
    }
    n = snprintf(out, size, "%s/quicksaves/quick%d.staquick", port_data_dir(), slot);
    return n > 0 && (size_t)n < size;
}

/* a quick save's exact state, beside its file: quickN.staquick's is quickN.stastate: 1, or 0 when it does not fit */
static int state_beside(char *out, size_t size, const char *quick_path) {
    static const char suffix[] = ".staquick";
    size_t length = strlen(quick_path), stem = length;
    int n;

    if (length >= sizeof(suffix) - 1 && strcmp(quick_path + length - (sizeof(suffix) - 1), suffix) == 0) {
        stem = length - (sizeof(suffix) - 1);
    }
    n = snprintf(out, size, "%.*s.stastate", (int)stem, quick_path);
    return n > 0 && (size_t)n < size;
}

/* What the request is of: "quick save N", or the file */
static void request_name(char *out, size_t size) {
    if (request.path[0] != 0) {
        snprintf(out, size, "%s", request.path);
    } else {
        snprintf(out, size, "quick save %d", request.slot);
    }
}

/* What the request is of, as the player is told: "slot N", or "the earlier save" (a history file's) */
static void request_label(char *out, size_t size) {
    if (request.path[0] != 0) {
        snprintf(out, size, "the earlier save");
    } else {
        snprintf(out, size, "slot %d", request.slot);
    }
}

/* why, up to its first " (": the reasons' short form, for a notice */
static void say_refused(const char *what, const char *why) {
    size_t length = strcspn(why, "(");

    while (length > 0 && why[length - 1] == ' ') {
        length--;
    }
    notice("Can't %s now: %.*s", what, (int)length, why);
}

/* The request's file (its folder made, when create): 1, or 0 when there is none */
static int target_path(char *out, size_t size, int create) {
    if (request.path[0] != 0) {
        int n = snprintf(out, size, "%s", request.path);
        return n > 0 && (size_t)n < size;
    }
    return slot_path(out, size, request.slot, create);
}

/* ---- Little-endian bytes ---------------------------------------------------------------------- */
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

static uint64_t hash_bytes(uint64_t h, const uint8_t *data, size_t size) {
    size_t i;

    for (i = 0; i < size; i++) {
        h = (h ^ data[i]) * 0x100000001B3ull;
    }
    return h;
}

/* Checks a header: NULL, or why the file is not one this program reads */
static const char *check_header(const uint8_t *h, uint32_t *image_size, uint32_t *info_size) {
    if (memcmp(h, quick_magic, sizeof(quick_magic)) != 0) {
        return "it is not a quick save";
    }
    if (get32(h + 8) != QUICK_VERSION || get32(h + 12) != QUICK_HEADER_SIZE) {
        return "it is a quick save of another version of the format";
    }
    if (get32(h + 16) != QUICK_IMAGE_TAG) {
        return "its save image is not the game's";
    }
    *image_size = get32(h + 20);
    *info_size = get32(h + 24);
    if (*image_size < 0x100 || *image_size > QUICK_IMAGE_MAX || *info_size < PORT_QUICK_INFO_SIZE_MIN ||
        *info_size > 0x10000) {
        return "the file is damaged";
    }
    return NULL;
}

/* ---- Reading ---------------------------------------------------------------------------------- */
/* The whole file checked, its image into `image` (`size` bytes, its size exactly) and its info: NULL, or why not */
static const char *read_file(const char *path, uint8_t *image, size_t size, PortQuickInfo *info) {
    FILE *file = fopen(path, "rb");
    uint8_t header[QUICK_HEADER_SIZE];
    uint32_t image_size = 0, info_size = 0;
    uint8_t *body = NULL;
    const char *why = NULL;

    if (file == NULL) {
        return "there is no such quick save";
    }
    if (fread(header, sizeof(header), 1, file) != 1) {
        why = "it is not a quick save";
    } else {
        why = check_header(header, &image_size, &info_size);
    }
    if (why == NULL && image_size != size) {
        why = "its save image is of another size than the game's";
    }
    if (why == NULL) {
        body = malloc((size_t)info_size + image_size);
        if (body == NULL) {
            why = "out of memory";
        } else if (fread(body, 1, (size_t)info_size + image_size, file) != (size_t)info_size + image_size) {
            why = "the file is cut short";
        } else if (hash_bytes(0xCBF29CE484222325ull, body, (size_t)info_size + image_size) != get64(header + 32)) {
            why = "the file is damaged (its hash does not match)";
        }
    }
    fclose(file);
    if (why == NULL) {
        port_quick_info_unpack(body, info_size, info);
        memcpy(image, body + info_size, image_size);
    }
    free(body);
    return why;
}

/* The image size a quick save's header gives: NULL, or why it is not a quick save */
static const char *image_size_of(const char *path, size_t *size) {
    uint8_t header[QUICK_HEADER_SIZE];
    uint32_t image_size = 0, info_size = 0;
    FILE *file = fopen(path, "rb");
    const char *why;

    if (file == NULL) {
        return "there is no such quick save";
    }
    why = fread(header, sizeof(header), 1, file) == 1 ? check_header(header, &image_size, &info_size)
                                                       : "it is not a quick save";
    fclose(file);
    *size = image_size;
    return why;
}

int port_quick_info(int slot, PortQuickInfo *info) {
    char path[1024];

    return slot >= 0 && slot < PORT_QUICK_SLOTS && slot_path(path, sizeof(path), slot, 0) &&
           port_quick_file_info(path, info);
}

int port_quick_file_info(const char *path, PortQuickInfo *info) {
    uint8_t head[QUICK_HEADER_SIZE + PORT_QUICK_INFO_SIZE_MIN]; /* what a list shows */
    uint32_t image_size, info_size;
    FILE *file = fopen(path, "rb");
    int ok;

    if (file == NULL) {
        return 0;
    }
    ok = fread(head, sizeof(head), 1, file) == 1 && check_header(head, &image_size, &info_size) == NULL;
    fclose(file);
    if (ok) {
        port_quick_info_unpack(head + QUICK_HEADER_SIZE, PORT_QUICK_INFO_SIZE_MIN, info);
    }
    return ok;
}

/* ---- Requests --------------------------------------------------------------------------------- */
static void ask(int kind, int slot, const char *path, int patient) {
    char name[1100];

    memset(&request, 0, sizeof(request));
    request.kind = kind;
    request.slot = path != NULL ? -1 : slot;
    snprintf(request.path, sizeof(request.path), "%s", path != NULL ? path : "");
    request.patient = patient;
    request.asked_at = request.seen_at = port_script_vblank();
    request_name(name, sizeof(name));
    set_message(kind == PORT_QUICK_SAVE ? "saving %s asked for" : "loading %s asked for", name);
}

static void ask_by_key(int kind, int slot) {
    if (slot < 0 || slot >= PORT_QUICK_SLOTS) {
        return;
    }
    __atomic_store_n(&key_slot, slot, __ATOMIC_RELAXED);
    __atomic_store_n(&key_kind, kind, __ATOMIC_RELEASE);
}

void port_quick_request_save(int slot) {
    ask_by_key(PORT_QUICK_SAVE, slot);
}

void port_quick_request_load(int slot) {
    ask_by_key(PORT_QUICK_LOAD, slot);
}

void port_quick_request_load_file(const char *path) {
    ask(PORT_QUICK_LOAD, -1, path, 0);
}

int port_quick_wanted(void) {
    if (request.kind == PORT_QUICK_LOAD) {
        request.seen_at = port_script_vblank();
        /* (not before its file is checked, nor while a memory card save is written) */
        return request.checked && !port_mc_write_under_way() ? PORT_QUICK_LOAD : PORT_QUICK_NONE;
    }
    return request.kind;
}

int port_quick_from_start(void) {
    return request.kind == PORT_QUICK_LOAD && request.from_start;
}

int port_quick_load_waits(void) {
    return request.kind == PORT_QUICK_LOAD && request.checked && !request.from_start &&
           port_state_start_point() == PORT_START_NONE;
}

void port_quick_image_form(const void *image, size_t size, const void *const *chunks, int count, size_t chunk_bytes) {
    if (form_size != 0) {
        return; /* (known) */
    }
    if (count > MAX_CHUNKS || chunk_bytes > CHUNK_BYTES) {
        PORT_FATAL("a save image of %d chunks with headers of %zu bytes", count, chunk_bytes);
    }
    for (int i = 0; i < count; i++) {
        form_chunks[i].offset = (size_t)((const uint8_t *)chunks[i] - (const uint8_t *)image);
        memcpy(form_chunks[i].header, chunks[i], chunk_bytes);
    }
    form_count = count;
    form_chunk_bytes = chunk_bytes;
    form_size = size;
}

void port_quick_refuse(const char *why) {
    const char *what = request.kind == PORT_QUICK_SAVE ? "save" : "load";
    char name[1100];

    request_name(name, sizeof(name));
    if (request.kind == PORT_QUICK_LOAD) {
        /* never dropped: from the start point at the next vblank (drive_load); without one, where the game next can */
        request.declined = 1;
        if (port_state_start_point() == PORT_START_NONE) {
            set_message("waiting to load %s: %s", name, why);
            if (!request.told) {
                request.told = 1;
                notice("The quick load waits until you are in play or on the title screen");
            }
        }
        return;
    }
    if (request.patient) {
        set_message("waiting to %s %s: %s", what, name, why);
        return;
    }
    set_message("cannot %s %s now: %s", what, name, why);
    say_refused("quick save", why);
    request.kind = PORT_QUICK_NONE;
}

/* The request's exact state, beside its file, when this build made it, after the image: handed to the save states,
   which load it at this vblank's end, and 1; else 0 (and why, in image_note), and the image is loaded */
static int load_exact(void) {
    char path[1024], state[1100], name[1100], label[64], done[128], failed[128];
    PortQuickInfo info;
    long long state_time;
    const char *why;
    static uint8_t probe[QUICK_IMAGE_MAX]; /* (the image is checked whole, then let go) */
    size_t image_size;

    image_note[0] = 0;
    if (request.kind != PORT_QUICK_LOAD || !target_path(path, sizeof(path), 0) ||
        !state_beside(state, sizeof(state), path)) {
        return 0;
    }
    request_name(name, sizeof(name));
    why = port_state_file_usable(state, &state_time);
    if (why != NULL) {
        port_log("quick: loading %s: no exact state (%s): the game loads its save image", name, why);
        /* (none beside it: taken where states are not, or removed; else made by another build, renderer, disc) */
        snprintf(image_note, sizeof(image_note), "%s",
                 strcmp(why, "there is no state there") == 0 ? "it has no exact state"
                                                             : "this build can't use its exact state");
        return 0;
    }
    /* the quick save must be whole too, and not newer than the state */
    why = image_size_of(path, &image_size);
    if (why == NULL) {
        why = read_file(path, probe, image_size, &info);
    }
    if (why != NULL || state_time < info.time) {
        port_log("quick: loading %s: its exact state %s: the game loads its save image", name,
                 why != NULL ? "has no good quick save beside it" : "is older than the quick save");
        snprintf(image_note, sizeof(image_note), "its exact state is out of date");
        return 0;
    }
    request.kind = PORT_QUICK_NONE;
    port_state_request_load_file(state);
    /* (the player is told once the state is loaded, or why not) */
    request_label(label, sizeof(label));
    snprintf(done, sizeof(done), "Quick loaded %s", label);
    snprintf(failed, sizeof(failed), "Quick load of %s failed", label);
    port_state_file_notices(done, failed);
    port_automap_beside_loaded(path);
    set_message("loaded %s exactly (its save state): area %d at %.0f,%.0f,%.0f, HP %d/%d", name, (int)info.area,
                (double)info.position[0], (double)info.position[1], (double)info.position[2], (int)info.hp,
                (int)info.hp_max);
    return 1;
}

/* The request's file checked whole: NULL, or why it cannot be loaded. The image's size and its chunks' headers must
   be the game's own, so that the game is not left for a load it would refuse. */
static const char *check_file(void) {
    static uint8_t image[QUICK_IMAGE_MAX];
    PortQuickInfo info;
    char path[1024];
    size_t size = 0;
    const char *why;

    if (!target_path(path, sizeof(path), 0)) {
        return "the path is too long";
    }
    why = image_size_of(path, &size);
    if (why == NULL && form_size != 0 && size != form_size) {
        why = "its save image is of another size than the game's";
    }
    if (why == NULL) {
        why = read_file(path, image, size, &info);
    }
    for (int i = 0; why == NULL && i < form_count; i++) {
        if (memcmp(image + form_chunks[i].offset, form_chunks[i].header, form_chunk_bytes) != 0) {
            why = "its save is not the game's";
        }
    }
    return why;
}

/* A load that cannot be: said, and done with */
static void load_failed(const char *why) {
    char name[1100], label[64];

    request_name(name, sizeof(name));
    request_label(label, sizeof(label));
    set_message("cannot load %s: %s", name, why);
    if (request.path[0] == 0 && strcmp(why, "there is no such quick save") == 0) {
        notice("Nothing to quick load: %s is empty", label);
    } else {
        notice("Can't quick load %s: %s", label, why);
    }
    request.kind = PORT_QUICK_NONE;
}

/* The load asked for, moved on: once a vblank, on the game's thread, before the vblank's safe point */
static void drive_load(void) {
    PortQuickLoadView view;
    const char *why;

    if (!request.checked) {
        why = check_file();
        if (why != NULL) {
            load_failed(why);
            return;
        }
        request.checked = 1;
    }
    if (request.from_start) {
        return; /* (the game takes it at its next frame) */
    }
    memset(&view, 0, sizeof(view));
    view.card_writing = port_mc_write_under_way();
    view.start = port_state_start_point();
    view.exact_tried = request.exact_tried;
    view.declined = request.declined;
    view.movie = port_movie_playing();
    view.unseen_vblanks = port_script_vblank() - request.seen_at;
    if (port_quick_load_step(&view) == PORT_QUICK_LOAD_EXACT) {
        if (load_exact()) {
            return;
        }
        request.exact_tried = view.exact_tried = 1;
    }
    switch (port_quick_load_step(&view)) {
    case PORT_QUICK_LOAD_HOLD_CARD:
        set_message("the load waits: a memory card save is being written");
        if (!request.told) {
            request.told = 1;
            notice("The quick load waits until the memory card save is done");
        }
        break;
    case PORT_QUICK_LOAD_HOLD_START:
        set_message("the load waits: the game is starting");
        break;
    case PORT_QUICK_LOAD_FROM_START:
        port_log("quick: the game goes back to its start point for the load (%s)",
                 view.movie ? "a movie was playing" : view.declined ? "not in play" : "a loop of its own");
        request.from_start = 1;
        port_state_request_load_start();
        break;
    case PORT_QUICK_LOAD_EXACT:
    case PORT_QUICK_LOAD_ASK_GAME:
        break;
    }
}

void port_quick_vblank(void) {
    uint64_t vblank = port_script_vblank();
    int kind = __atomic_exchange_n(&key_kind, PORT_QUICK_NONE, __ATOMIC_ACQUIRE);

    if (kind == PORT_QUICK_SAVE && request.kind == PORT_QUICK_LOAD) {
        notice("Can't quick save now: a quick load is under way");
    } else if (kind != PORT_QUICK_NONE) {
        ask(kind, __atomic_load_n(&key_slot, __ATOMIC_RELAXED), NULL, 0);
    }
    if (request.kind == PORT_QUICK_SAVE && !request.patient && vblank - request.asked_at > REQUEST_VBLANKS) {
        port_quick_refuse("not in play (a menu, an event or a loading screen; quick saves are taken in play)");
    }
    if (request.kind == PORT_QUICK_NONE && save_at_next < save_at_count && save_at[save_at_next].vblank <= vblank) {
        ask(PORT_QUICK_SAVE, save_at[save_at_next].slot, NULL, 1);
        save_at_next++;
    }
    if (request.kind == PORT_QUICK_NONE && load_at_next < load_at_count && load_at[load_at_next].vblank <= vblank) {
        ask(PORT_QUICK_LOAD, load_at[load_at_next].slot, load_at[load_at_next].path, 1);
        load_at_next++;
    }
    if (request.kind == PORT_QUICK_LOAD) {
        drive_load();
    }
}

/* ---- Writing ---------------------------------------------------------------------------------- */
/* The file written whole beside its place, then put in place (the old one is kept if anything fails): 1 when
   written */
static int write_quick_file(const char *path, const uint8_t *header, const uint8_t *info, const uint8_t *image,
                            size_t size) {
    char temp[1100];
    FILE *file;
    int ok;
    int n = snprintf(temp, sizeof(temp), "%s.part", path);

    if (n < 0 || (size_t)n >= sizeof(temp)) {
        return 0;
    }
    file = fopen(temp, "wb");
    ok = file != NULL;
    if (ok) {
        ok = fwrite(header, QUICK_HEADER_SIZE, 1, file) == 1 && fwrite(info, PORT_QUICK_INFO_SIZE, 1, file) == 1 &&
             fwrite(image, 1, size, file) == size;
        ok = fclose(file) == 0 && ok;
    }
    if (ok) {
        ok = port_replace_file(temp, path);
    }
    if (!ok) {
        remove(temp);
    }
    return ok;
}

/* A slot's save kept in the history too (port/include/port/quick_history.h). state_out: where the copy of the slot's
   exact state goes, beside the history's file ("" when it was not written). */
static void keep_in_history(const uint8_t *header, const uint8_t *info, const uint8_t *image, size_t size,
                            char *state_out, size_t state_size) {
    char path[1024];

    state_out[0] = 0;
    if (!port_quick_history_next_path(path, sizeof(path)) || !state_beside(state_out, state_size, path)) {
        port_log("quick history: no history folder in %s", port_data_dir());
        state_out[0] = 0;
        return;
    }
    remove(state_out); /* (a stale one left by a file removed by hand) */
    if (!write_quick_file(path, header, info, image, size)) {
        port_log("quick history: cannot write %s", path);
        state_out[0] = 0;
        return;
    }
    port_automap_beside_saved(path);
    port_quick_history_added();
}

int port_quick_write(const uint8_t *image, size_t size, const PortQuickInfo *game_info) {
    uint8_t header[QUICK_HEADER_SIZE];
    uint8_t info[PORT_QUICK_INFO_SIZE];
    PortQuickInfo stamped = *game_info;
    int to_slot = request.path[0] == 0;
    char path[1024], state[1100], history_state[1100], name[1100], label[64];

    request_name(name, sizeof(name));
    request_label(label, sizeof(label));
    request.kind = PORT_QUICK_NONE;
    if (size < 0x100 || size > QUICK_IMAGE_MAX || get32(image) != QUICK_IMAGE_TAG) {
        set_message("cannot save %s: the game's save image is not as expected", name);
        notice("Quick save failed: the game's save is not as expected");
        return 0;
    }
    stamped.time = (int64_t)time(NULL);
    port_quick_info_pack(info, &stamped);
    memset(header, 0, sizeof(header));
    memcpy(header, quick_magic, sizeof(quick_magic));
    put32(header + 8, QUICK_VERSION);
    put32(header + 12, QUICK_HEADER_SIZE);
    put32(header + 16, QUICK_IMAGE_TAG);
    put32(header + 20, (uint32_t)size);
    put32(header + 24, PORT_QUICK_INFO_SIZE);
    put64(header + 32, hash_bytes(hash_bytes(0xCBF29CE484222325ull, info, sizeof(info)), image, size));
    if (!target_path(path, sizeof(path), 1) || !state_beside(state, sizeof(state), path)) {
        set_message("cannot save %s: no quicksaves folder in %s", name, port_data_dir());
        notice("Quick save failed: no quicksaves folder in the data folder");
        return 0;
    }
    remove(state); /* (none yet is fine) never left older than the image */
    if (!write_quick_file(path, header, info, image, size)) {
        set_message("cannot write %s", path);
        notice("Quick save failed: the file could not be written");
        return 0;
    }
    port_automap_beside_saved(path);
    history_state[0] = 0;
    if (to_slot) {
        keep_in_history(header, info, image, size, history_state, sizeof(history_state));
    }
    /* at this vblank's end: the exact state, and its copy in the history */
    port_state_request_save_file_and_copy(state, history_state);
    set_message("saved %s: area %d at %.0f,%.0f,%.0f, HP %d/%d", name, (int)stamped.area, (double)stamped.position[0],
                (double)stamped.position[1], (double)stamped.position[2], (int)stamped.hp, (int)stamped.hp_max);
    /* (the file is written: its exact state follows in the background, and says nothing unless asked) */
    notice("Quick saved to %s", label);
    return 1;
}

int port_quick_read(uint8_t *image, size_t size, PortQuickInfo *info) {
    char path[1024];
    const char *why;

    if (!target_path(path, sizeof(path), 0)) {
        why = "the path is too long";
    } else {
        why = read_file(path, image, size, info);
    }
    if (why != NULL) {
        load_failed(why);
        return 0;
    }
    expected = *info;
    port_automap_beside_loaded(path);
    return 1;
}

void port_quick_loaded(int ok) {
    char name[1100];

    request_name(name, sizeof(name));
    request_label(loaded_label, sizeof(loaded_label));
    request.kind = PORT_QUICK_NONE;
    if (!ok) {
        set_message("cannot load %s: its save image is not the game's", name);
        notice("Can't quick load %s: its save is not the game's", loaded_label);
        return;
    }
    set_message("loading %s: area %d", name, (int)expected.area);
}

void port_quick_placed(const PortQuickInfo *now) {
    int i, exact = now->area == expected.area, near = exact;

    /* the check comes at the first frame of play, after that frame's update: a held stick may have moved the
       player a step */
    for (i = 0; i < 3; i++) {
        exact = exact && now->position[i] == expected.position[i];
        near = near && fabsf(now->position[i] - expected.position[i]) < 64.0f;
    }
    for (i = 0; i < 2; i++) {
        exact = exact && now->rotation[i] == expected.rotation[i];
        near = near && fabsf(now->rotation[i] - expected.rotation[i]) < 0.2f;
    }
    exact = exact && now->hp == expected.hp && now->mp == expected.mp && now->cunes == expected.cunes;
    if (near) {
        set_message("loaded: area %d at %.0f,%.0f,%.0f, HP %d/%d%s", (int)now->area, (double)now->position[0],
                    (double)now->position[1], (double)now->position[2], (int)now->hp, (int)now->hp_max,
                    exact ? " (as saved)" : " (a step from where it was saved)");
        notice("Quick loaded %s (from the save: %s)", loaded_label,
               image_note[0] != 0 ? image_note : "not the exact moment");
    } else {
        set_message("loaded, but the player is in area %d at %.0f,%.0f,%.0f, not area %d at %.0f,%.0f,%.0f",
                    (int)now->area, (double)now->position[0], (double)now->position[1], (double)now->position[2],
                    (int)expected.area, (double)expected.position[0], (double)expected.position[1],
                    (double)expected.position[2]);
        notice("Quick loaded %s, but the player is not where it was saved", loaded_label);
    }
    image_note[0] = 0;
}

/* ---- The command line ------------------------------------------------------------------------- */
/* --quick-load's files, copied out of the option (a FILE ends at a comma) */
static char load_paths[MAX_AT][1100];

/* VBLANK[:SLOT],... (want_vblank) or [VBLANK:]SLOT|FILE,... in vblank order into `at`: the count */
static int parse_list(const char *option, const char *text, At *at, int want_vblank) {
    int count = 0;

    while (text != NULL && *text != 0) {
        const char *item = text, *comma = strchr(text, ',');
        char *end;
        unsigned long long first = strtoull(item, &end, 10);
        At point = {0, 0, NULL};

        if (count == MAX_AT) {
            PORT_FATAL("%s: at most %d", option, MAX_AT);
        }
        if (end != item && *end == ':') {
            point.vblank = first;
            item = end + 1;
        } else if (want_vblank) {
            if (end == item || (*end != 0 && *end != ',')) {
                PORT_FATAL("%s wants VBLANK[:SLOT],..., not %s", option, text);
            }
            point.vblank = first;
            item = NULL;
        }
        if (item != NULL) {
            long slot = strtol(item, &end, 10);
            if (end != item && (*end == 0 || *end == ',')) {
                point.slot = (int)slot;
            } else if (!want_vblank) {
                size_t length = comma != NULL ? (size_t)(comma - item) : strlen(item);
                if (length == 0 || length >= sizeof(load_paths[0])) {
                    PORT_FATAL("%s: no file, or too long a name, in %s", option, text);
                }
                memcpy(load_paths[count], item, length);
                load_paths[count][length] = 0;
                point.path = load_paths[count];
                point.slot = -1;
            } else {
                PORT_FATAL("%s wants a slot after %llu:", option, first);
            }
        }
        if ((point.path == NULL && (point.slot < 0 || point.slot >= PORT_QUICK_SLOTS)) ||
            (count > 0 && point.vblank < at[count - 1].vblank)) {
            PORT_FATAL("%s: slots are 0 to %d, in vblank order (%s)", option, PORT_QUICK_SLOTS - 1, text);
        }
        at[count++] = point;
        text = comma != NULL ? comma + 1 : NULL;
    }
    return count;
}

void port_quick_init(const char *save_at_text, const char *load_text) {
    save_at_count = parse_list("--quick-save-at", save_at_text, save_at, 1);
    load_at_count = parse_list("--quick-load", load_text, load_at, 0);
}
