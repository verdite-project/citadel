/* The saves of before the save slots brought into one (port/include/port/save_import.h).

   All is made in <saves>/importing first, which becomes slotNN in one step once it is whole: a crash before that
   leaves a folder that the next start throws away, one after it a slot whose file `imported` says that it is done. */
#include "port/save_import.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "port/data_dir.h"
#include "port/platform.h"
#include "port/save_file.h"
#include "port/save_slots.h"
#include "port/settings.h"

#define CARD_FOLDER "mc0/BISLPS-25217"
#define CARD_SAVES 7      /* GAMEDATA0 to 6; GAMEDATA7 marks a save that was cut off in the middle */
#define CARD_OPTIONS 0xF0 /* SYSTEMDATA: SaveOptions */
#define CARD_OPTIONS_AT 0x20
#define EARLIER_QUICK 10 /* quick0 to quick9 */
#define PATH_SIZE 1100

typedef struct {
    int number;
    int64_t time;
} Quick;

static int file_time(const char *path, int64_t *time) {
    struct stat info;

    if (stat(path, &info) != 0) {
        return 0;
    }
    *time = (int64_t)info.st_mtime;
    return 1;
}

static int there(const char *path) {
    int64_t time;

    return file_time(path, &time);
}

static int newest_first(const void *a, const void *b) {
    const Quick *x = a, *y = b;

    return x->time < y->time ? 1 : x->time > y->time ? -1 : x->number - y->number;
}

/* The whole quick saves of before, newest first */
static int earlier_quick(Quick found[EARLIER_QUICK]) {
    char path[PATH_SIZE];
    PortQuickInfo info;
    int count = 0;

    for (int i = 0; i < EARLIER_QUICK; i++) {
        snprintf(path, sizeof(path), "%s/quicksaves/quick%d.staquick", port_data_dir(), i);
        if (there(path)) {
            const char *why = save_file_read(path, NULL, 0, &info);

            if (why == NULL) {
                found[count++] = (Quick){i, info.time};
            } else {
                port_log("saves: %s is not brought in: %s", path, why);
            }
        }
    }
    qsort(found, (size_t)count, sizeof(found[0]), newest_first);
    return count;
}

/* `from` + extension copied to `to` + extension, when it is there */
static int copy_beside(const char *from, const char *to, const char *extension) {
    char a[PATH_SIZE + 16], b[PATH_SIZE + 16];

    snprintf(a, sizeof(a), "%s%s", from, extension);
    snprintf(b, sizeof(b), "%s%s", to, extension);
    return !there(a) || save_file_copy(a, b);
}

/* The newest three into quick/q0 to q2, the oldest of them first, as the ring fills */
static int bring_quick(const char *folder, int *count) {
    Quick found[EARLIER_QUICK];
    int all = earlier_quick(found);
    char from[PATH_SIZE], to[PATH_SIZE];

    *count = all < PORT_SAVE_RING ? all : PORT_SAVE_RING;
    for (int i = 0; i < *count; i++) {
        const Quick *q = &found[*count - 1 - i];

        snprintf(from, sizeof(from), "%s/quicksaves/quick%d", port_data_dir(), q->number);
        snprintf(to, sizeof(to), "%s/quick/q%d", folder, i);
        if (!copy_beside(from, to, ".staquick") || !copy_beside(from, to, ".stastate") ||
            !copy_beside(from, to, ".staquick.automap")) {
            return 0;
        }
        port_log("saves: quick save %d brought in as q%d", q->number, i);
    }
    return 1;
}

/* The card's saves into saves/s0001 and on, the oldest first, dated as their files are */
static int bring_card(const char *folder, int *count) {
    static uint8_t image[SAVE_FILE_CARD_IMAGE];
    uint8_t options[CARD_OPTIONS], marks[8] = {0};
    char card[PATH_SIZE - 32], path[PATH_SIZE], to[PATH_SIZE];
    Quick found[CARD_SAVES]; /* (the same two facts) */
    PortQuickInfo info;
    int has_options, all = 0;

    *count = 0;
    snprintf(card, sizeof(card), "%s/" CARD_FOLDER, port_saves_root());
    snprintf(path, sizeof(path), "%s/SYSTEMDATA", card);
    has_options = save_file_card_read(path, options, sizeof(options));
    snprintf(path, sizeof(path), "%s/GAMEDATA7", card);
    if (!save_file_card_read(path, marks, sizeof(marks))) {
        memset(marks, 0, sizeof(marks));
    }
    for (int i = 0; i < CARD_SAVES; i++) {
        snprintf(path, sizeof(path), "%s/GAMEDATA%d", card, i);
        if (file_time(path, &found[all].time)) {
            found[all++].number = i;
        }
    }
    qsort(found, (size_t)all, sizeof(found[0]), newest_first);
    for (int i = all - 1; i >= 0; i--) {
        snprintf(path, sizeof(path), "%s/GAMEDATA%d", card, found[i].number);
        if (marks[found[i].number] != 0 || !save_file_card_read(path, image, sizeof(image)) ||
            !save_file_image_info(image, sizeof(image), &info)) {
            port_log("saves: %s is not brought in: it is damaged", path);
            continue;
        }
        info.time = found[i].time;
        info.order = (uint32_t)*count + 1;
        info.has_options = has_options;
        if (has_options) {
            memcpy(info.options, options + CARD_OPTIONS_AT, PORT_QUICK_OPTIONS_SIZE);
        }
        snprintf(to, sizeof(to), "%s/saves/s%04d.stasave", folder, *count + 1);
        if (!save_file_write(to, image, sizeof(image), &info)) {
            return 0;
        }
        /* the maps explored as it was saved (port_automap_card_saved) */
        snprintf(path, sizeof(path), "%s/automap/card0_%d.bin", port_data_dir(), found[i].number);
        snprintf(to, sizeof(to), "%s/saves/s%04d.stasave.automap", folder, *count + 1);
        if (there(path) && !save_file_copy(path, to)) {
            return 0;
        }
        ++*count;
        port_log("saves: the memory card's save %d brought in as save %d", found[i].number + 1, *count);
    }
    return 1;
}

/* What was done, beside slot.ini: a slot with this file is an import that was completed */
static int write_note(const char *folder, int quick, int points) {
    char path[PATH_SIZE];
    FILE *file;
    int ok;

    snprintf(path, sizeof(path), "%s/imported", folder);
    file = fopen(path, "w");
    if (file == NULL) {
        return 0;
    }
    ok = fprintf(file, "Brought in from the memory card (saves/mc0): %d. From quicksaves: %d, the newest.\n"
                       "They are copies: the files they came from are where they were.\n", points, quick) > 0;
    return fclose(file) == 0 && ok;
}

/* Done before: the file <saves>/imported, or a slot's from which it is made again (a crash between the two) */
static int done_before(const char *mark) {
    static int slots[PORT_SAVE_SLOT_MOST];
    char path[PATH_SIZE];
    int count;

    if (there(mark)) {
        return 1;
    }
    count = port_save_slot_list(slots, PORT_SAVE_SLOT_MOST);
    for (int i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s/slot%02d/imported", port_saves_root(), slots[i]);
        if (there(path)) {
            save_file_copy(path, mark);
            return 1;
        }
    }
    return 0;
}

int port_save_import(void) {
    char folder[PATH_SIZE - 64], path[PATH_SIZE], mark[PATH_SIZE], slot_folder[PATH_SIZE];
    int quick = 0, points = 0, slot;

    snprintf(mark, sizeof(mark), "%s/imported", port_saves_root());
    if (done_before(mark)) {
        return 0;
    }
    snprintf(folder, sizeof(folder), "%s/importing", port_saves_root());
    if (!port_folder_remove(folder)) {
        port_log("saves: %s cannot be removed", folder);
        return -1;
    }
    snprintf(path, sizeof(path), "%s/quick", folder);
    snprintf(slot_folder, sizeof(slot_folder), "%s/saves", folder);
    if (!data_dir_make_folders(path) || !data_dir_make_folders(slot_folder) || !bring_card(folder, &points) ||
        !bring_quick(folder, &quick) || (points + quick != 0 && !write_note(folder, quick, points))) {
        port_log("saves: the earlier saves could not be brought in; the next start tries again");
        port_folder_remove(folder);
        return -1;
    }
    if (points + quick == 0) {
        port_folder_remove(folder);
        return 0;
    }
    slot = port_save_slot_unused();
    snprintf(slot_folder, sizeof(slot_folder), "%s/slot%02d", port_saves_root(), slot);
    if (rename(folder, slot_folder) != 0) {
        port_log("saves: %s cannot become %s; the next start tries again", folder, slot_folder);
        port_folder_remove(folder);
        return -1;
    }
    snprintf(path, sizeof(path), "%s/imported", slot_folder);
    save_file_copy(path, mark);
    port_save_slot_played(slot);
    port_log("saves: from the memory card %d, quick saves %d: in slot %d now (copies)", points, quick, slot);
    return slot;
}
