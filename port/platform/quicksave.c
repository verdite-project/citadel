/* Quick saves (port/include/port/quicksave.h): the host's side, as Holyland's. The requests (keys, the command line),
   the files, and the messages. The game's side is the patched game's src/game/core/quicksave.c.

   The files are a save slot's (port/include/port/save_slots.h): a save goes to the current slot's ring of three, over
   the oldest, a load takes the ring's newest. The format is port/include/port/save_file.h's.

   Beside it, q<N>.stastate: the save state taken at the end of the vblank the image was taken in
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
#include "port/host.h"
#include "port/memory_card.h"
#include "port/movie.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/quick_load_rules.h"
#include "port/quicksave.h"
#include "port/save_file.h"
#include "port/save_picture.h"
#include "port/save_slots.h"
#include "port/savestate.h"
#include "port/settings.h"

#define REQUEST_VBLANKS 60 /* a key's save that the game has not taken by then is dropped */
#define MAX_CHUNKS 8
#define CHUNK_BYTES 32
#define MAX_AT 16
#define NOTICE_SECONDS 2.5

typedef struct {
    int kind; /* PORT_QUICK_ */
    int slot;         /* the save slot, or 0 for a file outside the slots */
    char path[1100];  /* a load's file */
    char label[128];  /* what it is, as the player is told: "Slot 1", or "the save" of the load screen */
    int newest;       /* the slot's newest quick save (F4), found as it is taken */
    int empty;        /* there is none */
    int patient;       /* the command line's: waits until the game can, and is never dropped */
    uint64_t asked_at; /* the vblank it was asked at (port_script_vblank, which no load puts back) */
    /* a load's: */
    int checked;       /* its file is good */
    int exact_tried;   /* it has no exact state this build can use */
    int from_start;    /* the game is back at its start point for it: it takes it there */
    int told;          /* the player was told that it waits */
} Request;

typedef struct {
    uint64_t vblank;
    int slot;
    const char *path; /* --quick-load's FILE (slot 0), or NULL */
} At;

static Request request;
static int key_kind, key_slot; /* (the window's thread: taken at the next vblank) */
static char message[512] = "";
static PortQuickInfo expected; /* what the last load should give */
/* The last image load (port_quick_loaded), for its notice once the player is placed: its label, and why the exact
   state was not used */
static char loaded_label[128], image_note[96];
static Request exact; /* the load handed to the save states */
static int exact_waits;
static int failed_load; /* a load failed: until it is asked (port_quick_load_failed) */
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

/* ---- What is asked for ------------------------------------------------------------------------ */
/* What the request is of, for the log */
static void request_name(char *out, size_t size) {
    if (request.path[0] != 0) {
        snprintf(out, size, "%s", request.path);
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

/* ---- Requests --------------------------------------------------------------------------------- */
static void ask(int kind, int slot, const char *path, int patient) {
    char name[1100];
    PortSave of;

    memset(&request, 0, sizeof(request));
    request.kind = kind;
    request.slot = slot;
    if (path != NULL) {
        snprintf(request.path, sizeof(request.path), "%s", path);
        request.slot = port_save_of_path(path, &of) ? of.slot : 0;
        snprintf(request.label, sizeof(request.label), "the save");
    } else {
        request.slot = slot >= 1 && slot <= PORT_SAVE_SLOT_MOST ? slot : port_save_slot();
        request.newest = kind == PORT_QUICK_LOAD;
        port_save_slot_name(request.slot, request.label, sizeof(request.label));
    }
    request.patient = patient;
    request.asked_at = port_script_vblank();
    request_name(name, sizeof(name));
    set_message(kind == PORT_QUICK_SAVE ? "saving to %s asked for" : "loading %s asked for", name);
}

static void ask_by_key(int kind, int slot) {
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
    ask(PORT_QUICK_LOAD, 0, path, 0);
}

int port_quick_load_failed(void) {
    int failed = failed_load;

    failed_load = 0;
    return failed;
}

int port_quick_wanted(void) {
    if (request.kind == PORT_QUICK_LOAD) {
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
        /* (there is no start point to load it from: drive_load) never dropped: where the game next can */
        set_message("waiting to load %s: %s", name, why);
        if (!request.told) {
            request.told = 1;
            notice("The quick load waits until you are in play or on the title screen");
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

/* The game has the load: what is saved from here on goes to its slot */
static void load_took(const Request *load) {
    if (load->slot != 0) {
        port_save_slot_make_current(load->slot);
        port_save_slot_played(load->slot);
    }
    port_save_picture_forget();
}

/* The exact state asked for is loaded, or it could not be read after all: then the save image instead */
static void exact_done(int ok) {
    exact_waits = 0;
    if (ok) {
        load_took(&exact);
        notice("Quick loaded %s", exact.label);
        return;
    }
    if (request.kind == PORT_QUICK_NONE) {
        request = exact;
        request.kind = PORT_QUICK_LOAD;
        request.exact_tried = 1;
        snprintf(image_note, sizeof(image_note), "its exact state can't be read");
    }
}

/* The request's exact state, beside its file, when this build made it, after the image: handed to the save states,
   which load it at this vblank's end, and 1; else 0 (and why, in image_note), and the image is loaded */
static int load_exact(void) {
    char state[1100];
    PortQuickInfo info;
    long long state_time;
    const char *why;

    image_note[0] = 0;
    if (!save_file_beside(state, sizeof(state), request.path, ".stastate")) {
        return 0;
    }
    if (strstr(request.path, ".stasave") != NULL) {
        snprintf(image_note, sizeof(image_note), "a save point's");
        return 0;
    }
    why = port_state_file_usable(state, &state_time);
    if (why != NULL) {
        port_log("quick: loading %s: no exact state (%s): the game loads its save image", request.path, why);
        /* (none beside it: taken where states are not, or removed; else made by another build, renderer, disc) */
        snprintf(image_note, sizeof(image_note), "%s",
                 strcmp(why, "there is no state there") == 0 ? "it has no exact state"
                                                             : "this build can't use its exact state");
        return 0;
    }
    /* the quick save must be whole too, and not newer than the state */
    why = save_file_read(request.path, NULL, 0, &info);
    if (why != NULL || state_time < info.time) {
        port_log("quick: loading %s: its exact state %s: the game loads its save image", request.path,
                 why != NULL ? "has no good quick save beside it" : "is older than the quick save");
        snprintf(image_note, sizeof(image_note), "its exact state is out of date");
        return 0;
    }
    exact = request;
    exact_waits = 1;
    request.kind = PORT_QUICK_NONE;
    port_state_request_load_file(state);
    port_state_file_then(exact_done);
    port_automap_beside_loaded(exact.path);
    set_message("loading %s exactly (its save state): area %d at %.0f,%.0f,%.0f, HP %d/%d", exact.path,
                (int)info.area, (double)info.position[0], (double)info.position[1], (double)info.position[2],
                (int)info.hp, (int)info.hp_max);
    return 1;
}

/* The request's file checked whole: NULL, or why it cannot be loaded. The image's size and its chunks' headers must
   be the game's own, so that the game is not left for a load it would refuse. */
static const char *check_file(void) {
    static uint8_t image[SAVE_FILE_IMAGE_MAX];
    PortQuickInfo info;
    size_t size = 0;
    const char *why;

    if (request.newest) {
        PortSave *list;
        int count = port_save_list(request.slot, PORT_SAVE_QUICK, &list);
        int newest = port_save_newest(list, count, PORT_SAVE_QUICK);

        if (newest >= 0) {
            port_save_path(request.path, sizeof(request.path), request.slot, PORT_SAVE_QUICK, list[newest].number, 0);
        }
        free(list);
        if (newest < 0) {
            request.empty = count == 0;
            return count == 0 ? "it has no quick save" : "its quick saves are damaged";
        }
    }
    why = save_file_image_size(request.path, &size);
    if (why == NULL && form_size != 0 && size != form_size) {
        why = "its save image is of another size than the game's";
    }
    if (why == NULL) {
        why = save_file_read(request.path, image, size, &info);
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
    char name[1100];

    request_name(name, sizeof(name));
    set_message("cannot load %s: %s", name, why);
    if (request.empty) {
        notice("Nothing to quick load: %s has no quick save", request.label);
    } else {
        notice("Can't quick load %s: %s", request.label, why);
    }
    request.kind = PORT_QUICK_NONE;
    failed_load = 1;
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
        port_log("quick: the game goes back to its start point for the load");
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
        const int slot = __atomic_load_n(&key_slot, __ATOMIC_RELAXED);

        if (kind == PORT_QUICK_SAVE && slot != 0 && slot != port_save_slot() && port_save_slot_has_saves(slot)) {
            notice("Can't quick save: that slot holds another playthrough"); /* (the menu offers it to none) */
        } else {
            ask(kind, slot, NULL, 0);
        }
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
int port_quick_write(const uint8_t *image, size_t size, const PortQuickInfo *game_info) {
    PortQuickInfo stamped = *game_info;
    const int slot = request.slot;
    char path[1024], state[1100], picture[1100];
    int place;

    request.kind = PORT_QUICK_NONE;
    place = port_save_ring_next(slot);
    if (!port_save_path(path, sizeof(path), slot, PORT_SAVE_QUICK, place, 1) ||
        !save_file_beside(state, sizeof(state), path, ".stastate") ||
        !save_file_beside(picture, sizeof(picture), path, ".stathumb")) {
        set_message("cannot save to slot %d: no folder for it in %s", slot, port_saves_root());
        notice("Quick save failed: no folder for %s", request.label);
        return 0;
    }
    stamped.time = (int64_t)time(NULL);
    stamped.order = port_save_next_order(slot);
    remove(state); /* (none yet is fine) never left older than the image */
    if (!save_file_write(path, image, size, &stamped)) {
        set_message("cannot write %s", path);
        notice("Quick save failed: the file could not be written");
        return 0;
    }
    remove(picture);
    port_save_picture_ask(picture);
    port_automap_beside_saved(path);
    port_state_request_save_file(state); /* at this vblank's end */
    port_save_slot_make_current(slot);
    port_save_slot_played(slot);
    set_message("saved %s: area %d at %.0f,%.0f,%.0f, HP %d/%d", path, (int)stamped.area, (double)stamped.position[0],
                (double)stamped.position[1], (double)stamped.position[2], (int)stamped.hp, (int)stamped.hp_max);
    /* (the file is written: its exact state follows in the background, and says nothing unless asked) */
    notice("Quick saved to %s", request.label);
    return 1;
}

int port_quick_read(uint8_t *image, size_t size, PortQuickInfo *info) {
    const char *why = save_file_read(request.path, image, size, info);

    if (why != NULL) {
        load_failed(why);
        return 0;
    }
    /* the options are the slot's, as they were the memory card's: those of its last save at a save point */
    if (info->has_options && request.slot != 0) {
        PortSave *list;
        int count = port_save_list(request.slot, PORT_SAVE_POINT, &list);
        int newest = port_save_newest(list, count, PORT_SAVE_POINT);

        if (newest >= 0 && list[newest].info.has_options) {
            memcpy(info->options, list[newest].info.options, sizeof(info->options));
        }
        free(list);
    }
    expected = *info;
    port_automap_beside_loaded(request.path);
    return 1;
}

void port_quick_loaded(int ok) {
    char name[1100];

    request_name(name, sizeof(name));
    snprintf(loaded_label, sizeof(loaded_label), "%s", request.label);
    request.kind = PORT_QUICK_NONE;
    if (!ok) {
        set_message("cannot load %s: its save image is not the game's", name);
        notice("Can't quick load %s: its save is not the game's", loaded_label);
        failed_load = 1;
        return;
    }
    load_took(&request);
    set_message("loading %s: area %d", name, (int)expected.area);
}

void port_quick_placed(const PortQuickInfo *now) {
    if (expected.new_game_plus == 1) { /* (the save of a finished game: the game begins again at its start) */
        set_message("loaded a finished game's save: area %d", (int)now->area);
        image_note[0] = 0;
        return;
    }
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
        if (strcmp(image_note, "a save point's") == 0) {
            notice("Save loaded");
        } else {
            notice("Quick loaded %s (from the save: %s)", loaded_label,
                   image_note[0] != 0 ? image_note : "not the exact moment");
        }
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
                point.slot = 0;
            } else {
                PORT_FATAL("%s wants a slot after %llu:", option, first);
            }
        }
        if ((point.path == NULL && (point.slot < 0 || point.slot > PORT_SAVE_SLOT_MOST)) ||
            (count > 0 && point.vblank < at[count - 1].vblank)) {
            PORT_FATAL("%s: save slots are 1 to %d (0: the current one), in vblank order (%s)", option,
                       PORT_SAVE_SLOT_MOST, text);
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
