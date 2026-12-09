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
   (port/platform/savestate.c), which a load uses when this build made it (port_quick_load_exact). A save removes the
   old state first, so a state is never older than its image.

   Requests from the keys come from the window's thread: they are taken over at the next vblank, on the game's. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#include "port/data_dir.h"
#include "port/file_replace.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/quick_info.h"
#include "port/quicksave.h"
#include "port/savestate.h"
#include "port/settings.h"

#define QUICK_VERSION 1u
#define QUICK_HEADER_SIZE 40u
#define QUICK_IMAGE_TAG 0x61534350u /* "PCSa" */
#define QUICK_IMAGE_MAX 0x40000u
#define REQUEST_VBLANKS 60 /* a key's request that the game has not taken by then is dropped */
#define MAX_AT 16

typedef struct {
    int kind; /* PORT_QUICK_ */
    int slot;
    int patient;       /* the command line's: waits until the game can, and is never dropped */
    uint64_t asked_at; /* the vblank it was asked at */
} Request;

typedef struct {
    uint64_t vblank;
    int slot;
} At;

static const uint8_t quick_magic[8] = {'S', 'T', 'A', 'Q', 'U', 'I', 'C', 'K'};
static Request request;
static int key_kind, key_slot; /* (the window's thread: taken at the next vblank) */
static char message[512] = "";
static PortQuickInfo expected; /* what the last load should give */
static At save_at[MAX_AT], load_at[MAX_AT];
static int save_at_count, save_at_next, load_at_count, load_at_next;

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
    uint8_t head[QUICK_HEADER_SIZE + PORT_QUICK_INFO_SIZE_MIN]; /* what a list shows */
    uint32_t image_size, info_size;
    char path[1024];
    FILE *file;
    int ok;

    if (slot < 0 || slot >= PORT_QUICK_SLOTS || !slot_path(path, sizeof(path), slot, 0)) {
        return 0;
    }
    file = fopen(path, "rb");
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
static void ask(int kind, int slot, int patient) {
    request.kind = kind;
    request.slot = slot;
    request.patient = patient;
    request.asked_at = port_vblank_count();
    set_message(kind == PORT_QUICK_SAVE ? "saving quick save %d asked for" : "loading quick save %d asked for", slot);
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

int port_quick_wanted(void) {
    return request.kind;
}

void port_quick_refuse(const char *why) {
    const char *what = request.kind == PORT_QUICK_SAVE ? "save" : "load";

    if (request.patient) {
        set_message("waiting to %s quick save %d: %s", what, request.slot, why);
        return;
    }
    set_message("cannot %s quick save %d now: %s", what, request.slot, why);
    request.kind = PORT_QUICK_NONE;
}

void port_quick_vblank(void) {
    uint64_t vblank = port_vblank_count();
    int kind = __atomic_exchange_n(&key_kind, PORT_QUICK_NONE, __ATOMIC_ACQUIRE);

    if (kind != PORT_QUICK_NONE) {
        ask(kind, __atomic_load_n(&key_slot, __ATOMIC_RELAXED), 0);
    }
    if (request.kind != PORT_QUICK_NONE && !request.patient && vblank - request.asked_at > REQUEST_VBLANKS) {
        port_quick_refuse(request.kind == PORT_QUICK_SAVE
                              ? "not in play (a menu, an event or a loading screen; quick saves are taken in play)"
                              : "the game cannot load from here (quick loads are taken in play and on the title "
                                "screen)");
    }
    if (request.kind == PORT_QUICK_NONE && save_at_next < save_at_count && save_at[save_at_next].vblank <= vblank) {
        ask(PORT_QUICK_SAVE, save_at[save_at_next].slot, 1);
        save_at_next++;
    }
    if (request.kind == PORT_QUICK_NONE && load_at_next < load_at_count && load_at[load_at_next].vblank <= vblank) {
        ask(PORT_QUICK_LOAD, load_at[load_at_next].slot, 1);
        load_at_next++;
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

int port_quick_write(const uint8_t *image, size_t size, const PortQuickInfo *game_info) {
    uint8_t header[QUICK_HEADER_SIZE];
    uint8_t info[PORT_QUICK_INFO_SIZE];
    PortQuickInfo stamped = *game_info;
    int slot = request.slot;
    char path[1024], state[1100];

    request.kind = PORT_QUICK_NONE;
    if (size < 0x100 || size > QUICK_IMAGE_MAX || get32(image) != QUICK_IMAGE_TAG) {
        set_message("cannot save quick save %d: the game's save image is not as expected", slot);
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
    if (!slot_path(path, sizeof(path), slot, 1) || !state_beside(state, sizeof(state), path)) {
        set_message("cannot save quick save %d: no quicksaves folder in %s", slot, port_data_dir());
        return 0;
    }
    remove(state); /* (none yet is fine) never left older than the image */
    if (!write_quick_file(path, header, info, image, size)) {
        set_message("cannot write %s", path);
        return 0;
    }
    port_state_request_save_file(state); /* at this vblank's end */
    set_message("saved quick save %d: area %d at %.0f,%.0f,%.0f, HP %d/%d", slot, (int)stamped.area,
                (double)stamped.position[0], (double)stamped.position[1], (double)stamped.position[2], (int)stamped.hp,
                (int)stamped.hp_max);
    return 1;
}

int port_quick_read(uint8_t *image, size_t size, PortQuickInfo *info) {
    char path[1024];
    const char *why;

    if (!slot_path(path, sizeof(path), request.slot, 0)) {
        why = "the path is too long";
    } else {
        why = read_file(path, image, size, info);
    }
    if (why != NULL) {
        set_message("cannot load quick save %d: %s", request.slot, why);
        request.kind = PORT_QUICK_NONE;
        return 0;
    }
    expected = *info;
    return 1;
}

int port_quick_load_exact(void) {
    char path[1024], state[1100];
    PortQuickInfo info;
    long long state_time;
    const char *why;
    static uint8_t probe[QUICK_IMAGE_MAX]; /* (the image is checked whole, then let go) */
    size_t image_size;

    if (request.kind != PORT_QUICK_LOAD || !slot_path(path, sizeof(path), request.slot, 0) ||
        !state_beside(state, sizeof(state), path)) {
        return 0;
    }
    why = port_state_file_usable(state, &state_time);
    if (why != NULL) {
        port_log("quick: loading quick save %d: no exact state (%s): the game loads its save image", request.slot,
                 why);
        return 0;
    }
    /* the quick save must be whole too, and not newer than the state */
    why = image_size_of(path, &image_size);
    if (why == NULL) {
        why = read_file(path, probe, image_size, &info);
    }
    if (why != NULL || state_time < info.time) {
        port_log("quick: loading quick save %d: its exact state %s: the game loads its save image", request.slot,
                 why != NULL ? "has no good quick save beside it" : "is older than the quick save");
        return 0;
    }
    request.kind = PORT_QUICK_NONE;
    port_state_request_load_file(state);
    set_message("loaded quick save %d exactly (its save state): area %d at %.0f,%.0f,%.0f, HP %d/%d", request.slot,
                (int)info.area, (double)info.position[0], (double)info.position[1], (double)info.position[2],
                (int)info.hp, (int)info.hp_max);
    return 1;
}

void port_quick_loaded(int ok) {
    int slot = request.slot;

    request.kind = PORT_QUICK_NONE;
    if (!ok) {
        set_message("cannot load quick save %d: its save image is not the game's", slot);
        return;
    }
    set_message("loading quick save %d: area %d", slot, (int)expected.area);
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
    } else {
        set_message("loaded, but the player is in area %d at %.0f,%.0f,%.0f, not area %d at %.0f,%.0f,%.0f",
                    (int)now->area, (double)now->position[0], (double)now->position[1], (double)now->position[2],
                    (int)expected.area, (double)expected.position[0], (double)expected.position[1],
                    (double)expected.position[2]);
    }
}

/* ---- The command line ------------------------------------------------------------------------- */
/* [VBLANK:]SLOT,... in vblank order into `at` (VBLANK 0 when not given; want_vblank: it must be): the count */
static int parse_list(const char *option, const char *text, At *at, int want_vblank) {
    int count = 0;

    while (text != NULL && *text != 0) {
        char *end;
        unsigned long long first = strtoull(text, &end, 10);
        At point = {0, 0};

        if (end == text || count == MAX_AT) {
            PORT_FATAL("%s wants %sSLOT,... (at most %d), not %s", option, want_vblank ? "VBLANK:" : "[VBLANK:]",
                       MAX_AT, text);
        }
        if (*end == ':') {
            const char *slot_text = end + 1;
            point.vblank = first;
            point.slot = (int)strtol(slot_text, &end, 10);
            if (end == slot_text) {
                PORT_FATAL("%s wants a slot after %llu:", option, first);
            }
        } else if (want_vblank) {
            point.vblank = first;
        } else {
            point.slot = (int)first;
        }
        if (point.slot < 0 || point.slot >= PORT_QUICK_SLOTS || (count > 0 && point.vblank < at[count - 1].vblank) ||
            (*end != 0 && *end != ',')) {
            PORT_FATAL("%s: slots are 0 to %d, in vblank order (%s)", option, PORT_QUICK_SLOTS - 1, text);
        }
        at[count++] = point;
        text = *end == ',' ? end + 1 : NULL;
    }
    return count;
}

void port_quick_init(const char *save_at_text, const char *load_text) {
    save_at_count = parse_list("--quick-save-at", save_at_text, save_at, 1);
    load_at_count = parse_list("--quick-load", load_text, load_at, 0);
}
