/* The save slots for the game's own screens (port/include/port/saves.h) */
#include "port/saves.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "port/automap.h"
#include "port/language.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/quicksave.h"
#include "port/save_file.h"
#include "port/save_import.h"
#include "port/save_picture.h"
#include "port/savestate.h"

#define SLOTS_MOST 512
#define PATH_SIZE 1100
#define NOTICE_SECONDS 5.0

static PortSaveSlot slots[SLOTS_MOST];
static int slot_count = -1; /* (-1: to be read) */
static PortSave *list;      /* the saves of list_slot */
static int list_slot, list_count;
static PortSavePicture picture; /* picture_of's */
static PortSave picture_of;
static int picture_exact; /* (picture_of's state is there and good) */
static int new_slot, new_clear; /* New Game's (0: none chosen) */

void port_saves_start(int choose) {
    int one, before = port_save_slot_list(&one, 1), slot = port_save_import();

    if (slot > 0 && before == 0 && choose) {
        port_save_slot_make_current(slot);
    } else if (slot < 0) {
        port_overlay_notice("Your earlier saves could not be brought into the save slots. They are still there: the "
                            "next start tries again.", NOTICE_SECONDS);
    }
}

int port_saves_on(void) {
    return !port_options.card_menus;
}

void port_saves_reread(void) {
    slot_count = -1;
    list_slot = 0;
    picture_of.slot = 0;
}

/* A slot without a name of the player's, in his language */
static void slot_name(int slot, char *out, size_t size) {
    char plain[32];

    port_save_slot_name(slot, out, size);
    snprintf(plain, sizeof(plain), "Slot %d", slot);
    if (!port_english() && strcmp(out, plain) == 0) {
        snprintf(out, size, "スロット%d", slot);
    }
}

/* (each slot's files once: a screen asks for its rows at every picture) */
static int read_slots(void) {
    static int numbers[SLOTS_MOST];
    int count;

    if (slot_count >= 0) {
        return slot_count;
    }
    slot_count = 0;
    count = port_save_slot_list(numbers, SLOTS_MOST);
    for (int i = 0; i < count; i++) {
        PortSaveSlot *slot = &slots[slot_count];
        PortSave *saves;
        int newest;

        memset(slot, 0, sizeof(*slot));
        slot->count = port_save_list(numbers[i], PORT_SAVE_ANY, &saves);
        newest = port_save_newest(saves, slot->count, PORT_SAVE_ANY);
        if (newest >= 0) {
            slot->whole = 1;
            slot->newest = saves[newest];
        }
        free(saves);
        slot->slot = numbers[i];
        slot_name(numbers[i], slot->name, sizeof(slot->name));
        slot_count += slot->count > 0;
    }
    return slot_count;
}

static void read_list(int slot) {
    if (slot != list_slot) {
        free(list);
        list_count = port_save_list(slot, PORT_SAVE_ANY, &list);
        list_slot = slot;
    }
}

int port_saves_any(void) {
    port_saves_reread();
    return read_slots() > 0;
}

int port_saves_slots(void) {
    return read_slots();
}

int port_saves_slot(int index, PortSaveSlot *out) {
    memset(out, 0, sizeof(*out));
    if (index < 0 || index >= read_slots()) {
        return 0;
    }
    *out = slots[index];
    out->current = out->slot == port_save_slot();
    return 1;
}

void port_saves_slot_of(int slot, PortSaveSlot *out) {
    for (int i = 0; i < read_slots(); i++) {
        if (slots[i].slot == slot) {
            port_saves_slot(i, out);
            return;
        }
    }
    memset(out, 0, sizeof(*out));
    out->slot = slot;
    out->current = slot == port_save_slot();
    slot_name(slot, out->name, sizeof(out->name));
}

int port_saves_slot_next(int slot, int step) {
    static int all[SLOTS_MOST + 2];
    const int more[2] = {port_save_slot(), port_save_slot_fresh()};
    int count = 0, at = 0;

    for (int i = 0; i < read_slots(); i++) {
        all[count++] = slots[i].slot;
    }
    for (int m = 0; m < 2; m++) {
        int known = 0;

        for (int i = 0; i < count; i++) {
            known = known || all[i] == more[m];
        }
        /* (the current slot without saves is as good a new one) */
        if (!known && (m == 0 || port_save_slot_has_saves(more[0]))) {
            all[count++] = more[m];
        }
    }
    for (int i = 0; i < count; i++) {
        at = all[i] == slot ? i : at;
    }
    return all[(at + step + count) % count];
}

int port_saves_count(int slot, int kind) {
    int count = 0;

    read_list(slot);
    for (int i = 0; i < list_count; i++) {
        count += kind == PORT_SAVE_ANY || list[i].kind == kind;
    }
    return count;
}

int port_saves_at(int slot, int kind, int index, PortSave *out) {
    read_list(slot);
    for (int i = 0; i < list_count; i++) {
        if ((kind == PORT_SAVE_ANY || list[i].kind == kind) && index-- == 0) {
            *out = list[i];
            return 1;
        }
    }
    memset(out, 0, sizeof(*out));
    return 0;
}

/* What is beside a save, read once as it is chosen */
static void read_beside(const PortSave *save) {
    char path[PATH_SIZE], file[PATH_SIZE + 16];
    long long time;

    if (picture_of.slot == save->slot && picture_of.kind == save->kind && picture_of.number == save->number &&
        picture_of.info.time == save->info.time) {
        return;
    }
    picture_of = *save;
    picture.width = picture.height = 0;
    picture_exact = 0;
    if (!port_save_path(path, sizeof(path), save->slot, save->kind, save->number, 0)) {
        return;
    }
    if (save_file_beside(file, sizeof(file), path, ".stathumb")) {
        port_save_picture_read(file, &picture);
    }
    picture_exact = save->kind == PORT_SAVE_QUICK && save_file_beside(file, sizeof(file), path, ".stastate") &&
                    port_state_file_usable(file, &time) == NULL && time >= save->info.time;
}

int port_saves_exact(const PortSave *save) {
    read_beside(save);
    return picture_exact;
}

const uint8_t *port_saves_picture(const PortSave *save, int *width, int *height) {
    read_beside(save);
    *width = picture.width;
    *height = picture.height;
    return picture.width > 0 ? picture.rgb : NULL;
}

void port_saves_date(int64_t seconds, char *out, size_t size) {
    time_t when = (time_t)seconds;
    struct tm *tm = localtime(&when);

    if (tm == NULL || strftime(out, size, "%Y-%m-%d %H:%M", tm) == 0) {
        snprintf(out, size, "----");
    }
}

void port_saves_take_picture(void) {
    port_save_picture_ask(NULL);
}

void port_saves_no_picture(void) {
    port_save_picture_forget();
}

int port_saves_write(int slot, int number, const void *image, size_t size, const PortQuickInfo *info) {
    PortQuickInfo stamped = *info;
    char path[PATH_SIZE], beside[PATH_SIZE + 16];
    const int place = number > 0 ? number : port_save_next_number(slot);

    stamped.time = (int64_t)time(NULL);
    stamped.order = port_save_next_order(slot);
    if (!port_save_path(path, sizeof(path), slot, PORT_SAVE_POINT, place, 1) ||
        !save_file_beside(beside, sizeof(beside), path, ".stathumb") ||
        !save_file_write(path, image, size, &stamped)) {
        port_log("saves: slot %d's save %d cannot be written", slot, place);
        return 0;
    }
    remove(beside); /* (the picture of the save written over) */
    port_save_picture_write(beside);
    port_automap_beside_saved(path);
    port_save_slot_make_current(slot);
    port_save_slot_played(slot);
    port_saves_reread();
    port_log("saves: %s written: area %d, HP %d/%d", path, (int)info->area, (int)info->hp, (int)info->hp_max);
    return 1;
}

int port_saves_delete(const PortSave *save) {
    int gone;

    port_state_finish_write(); /* (it may be writing beside it) */
    gone = port_save_delete(save->slot, save->kind, save->number);
    port_saves_reread();
    return gone;
}

int port_saves_delete_slot(int slot) {
    int gone;

    port_state_finish_write();
    gone = port_save_slot_delete(slot);
    port_saves_reread();
    return gone;
}

void port_saves_load(const PortSave *save) {
    char path[PATH_SIZE];

    port_saves_forget_new();
    (void)port_quick_load_failed(); /* (an earlier one's) */
    if (port_save_path(path, sizeof(path), save->slot, save->kind, save->number, 0)) {
        port_quick_request_load_file(path);
    }
}

void port_saves_choose_new(int slot, int clear) {
    new_slot = slot;
    new_clear = clear;
}

void port_saves_forget_new(void) {
    new_slot = 0;
}

void port_saves_new_game(void) {
    port_save_picture_forget();
    if (!port_saves_on()) {
        return;
    }
    if (new_slot != 0) {
        if (new_clear && !port_saves_delete_slot(new_slot)) {
            new_slot = port_save_slot_fresh(); /* (a file of it is held open: the new game is not mixed with it) */
        }
        port_save_slot_make_current(new_slot);
    } else if (!port_saves_any()) {
        port_save_slot_make_current(1);
    } else if (port_save_slot_has_saves(port_save_slot())) {
        port_save_slot_make_current(port_save_slot_fresh()); /* (begun without the choice: another's saves stay) */
    }
    new_slot = 0;
}
