/* The save slots' folders and files (port/include/port/save_slots.h), as Zeptar's */
#include "port/save_slots.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#include "port/data_dir.h"
#include "port/file_replace.h"
#include "port/platform.h"
#include "port/save_file.h"
#include "port/settings.h"

#define PATH_SIZE 1024
#define INI_SIZE 1024

const char *port_saves_root(void) {
    return port_options.saves != NULL ? port_options.saves : port_saves_dir();
}

int port_save_slot(void) {
    return port_options.save_slot >= 1 && port_options.save_slot <= PORT_SAVE_SLOT_MOST ? port_options.save_slot : 1;
}

void port_save_slot_make_current(int slot) {
    if (slot >= 1 && slot <= PORT_SAVE_SLOT_MOST && slot != port_save_slot()) {
        port_options.save_slot = slot; /* (settings.json follows: port_settings_poll) */
        port_log("saves: slot %d is the current slot", slot);
    }
}

/* ---- Folders ---------------------------------------------------------------------------------- */
int port_folder_names(const char *folder, void (*take)(const char *name, void *arg), void *arg) {
#ifdef _WIN32
    char pattern[PATH_SIZE + 4];
    WIN32_FIND_DATAA found;
    HANDLE find;

    snprintf(pattern, sizeof(pattern), "%s\\*", folder);
    find = FindFirstFileA(pattern, &found);
    if (find == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if (strcmp(found.cFileName, ".") != 0 && strcmp(found.cFileName, "..") != 0) {
            take(found.cFileName, arg);
        }
    } while (FindNextFileA(find, &found));
    FindClose(find);
#else
    DIR *dir = opendir(folder);
    struct dirent *entry;

    if (dir == NULL) {
        return 0;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            take(entry->d_name, arg);
        }
    }
    closedir(dir);
#endif
    return 1;
}

static void take_nothing(const char *name, void *arg) {
    (void)name;
    (void)arg;
}

static int remove_folder(const char *folder) {
#ifdef _WIN32
    return RemoveDirectoryA(folder) != 0;
#else
    return rmdir(folder) == 0;
#endif
}

typedef struct {
    char (*names)[80];
    int count, most;
} Names;

static void take_name(const char *name, void *arg) {
    Names *n = arg;

    if (strlen(name) >= sizeof(n->names[0])) {
        return;
    }
    if (n->count == n->most) {
        int most = n->most != 0 ? 2 * n->most : 64;
        void *more = realloc(n->names, (size_t)most * sizeof(n->names[0]));

        if (more == NULL) {
            return;
        }
        n->names = more;
        n->most = most;
    }
    snprintf(n->names[n->count++], sizeof(n->names[0]), "%s", name);
}

/* A folder with its files and `depth` levels of folders: 1 when it is gone */
static int remove_tree(const char *folder, int depth) {
    Names names = {0};

    if (port_folder_names(folder, take_name, &names)) {
        for (int i = 0; i < names.count; i++) {
            char path[PATH_SIZE + 96];

            snprintf(path, sizeof(path), "%s/%s", folder, names.names[i]);
            if (remove(path) != 0 && depth > 0) {
                remove_tree(path, depth - 1);
            }
        }
    }
    free(names.names);
    return remove_folder(folder);
}

int port_folder_remove(const char *folder) {
    return !port_folder_names(folder, take_nothing, NULL) || remove_tree(folder, 1);
}

/* ---- The slots -------------------------------------------------------------------------------- */
static int slot_folder(char *out, size_t size, int slot) {
    int n = snprintf(out, size, "%s/slot%02d", port_saves_root(), slot);

    return n > 0 && (size_t)n < size;
}

/* "slot07"'s 7, or 0: only as this program writes it */
static int slot_of_name(const char *name) {
    char same[16];
    int slot = strncmp(name, "slot", 4) == 0 && strlen(name) <= 8 ? atoi(name + 4) : 0;

    snprintf(same, sizeof(same), "slot%02d", slot);
    return slot >= 1 && strcmp(same, name) == 0 ? slot : 0;
}

typedef struct {
    int *slots;
    int count, most;
} Slots;

static void take_slot(const char *name, void *arg) {
    Slots *s = arg;
    int slot = slot_of_name(name);

    if (slot != 0 && s->count < s->most) {
        s->slots[s->count++] = slot;
    }
}

static int by_number(const void *a, const void *b) {
    return *(const int *)a - *(const int *)b;
}

int port_save_slot_list(int *slots, int most) {
    Slots s = {slots, 0, most};

    port_folder_names(port_saves_root(), take_slot, &s);
    qsort(slots, (size_t)s.count, sizeof(slots[0]), by_number);
    return s.count;
}

int port_save_slot_used(int slot) {
    char folder[PATH_SIZE];

    return slot_folder(folder, sizeof(folder), slot) && port_folder_names(folder, take_nothing, NULL);
}

int port_save_slot_unused(void) {
    int slot = 1;

    while (slot < PORT_SAVE_SLOT_MOST && port_save_slot_used(slot)) {
        slot++;
    }
    return slot;
}

int port_save_slot_delete(int slot) {
    char folder[PATH_SIZE];
    int gone = slot_folder(folder, sizeof(folder), slot) && port_folder_remove(folder);

    port_log("saves: slot %d %s", slot, gone ? "deleted" : "could not be deleted, or not all of it");
    return gone;
}

/* ---- slot.ini --------------------------------------------------------------------------------- */
static void read_ini(int slot, char text[INI_SIZE]) {
    char path[PATH_SIZE + 16], folder[PATH_SIZE];
    FILE *file;

    text[0] = 0;
    if (slot_folder(folder, sizeof(folder), slot)) {
        snprintf(path, sizeof(path), "%s/slot.ini", folder);
        file = fopen(path, "r");
        if (file != NULL) {
            text[fread(text, 1, INI_SIZE - 1, file)] = 0;
            fclose(file);
        }
    }
}

/* "key = value"'s value, or "" */
static void ini_value(const char *text, const char *key, char *out, size_t size) {
    size_t length = strlen(key);

    out[0] = 0;
    for (const char *line = text; line != NULL && *line != 0;
         line = strchr(line, '\n') != NULL ? strchr(line, '\n') + 1 : NULL) {
        if (strncmp(line, key, length) == 0 && strncmp(line + length, " = ", 3) == 0) {
            const char *value = line + length + 3;

            snprintf(out, size, "%.*s", (int)strcspn(value, "\r\n"), value);
            return;
        }
    }
}

/* What the font has and a line can hold: printable ASCII, no space at either end. The game's text reads '#' as a
   colour's. */
static void clean_name(char *out, const char *name) {
    size_t n = 0;

    while (*name == ' ') {
        name++;
    }
    for (; *name != 0 && n < PORT_SAVE_NAME_MOST; name++) {
        if (*name >= ' ' && *name <= '~' && *name != '#') {
            out[n++] = *name;
        }
    }
    while (n > 0 && out[n - 1] == ' ') {
        n--;
    }
    out[n] = 0;
}

void port_save_slot_played(int slot) {
    char text[INI_SIZE], folder[PATH_SIZE], path[PATH_SIZE + 16], temp[PATH_SIZE + 24];
    char name[128], clean[PORT_SAVE_NAME_MOST + 1], created[32], now[32] = "";
    time_t seconds = time(NULL);
    struct tm *tm = localtime(&seconds);
    FILE *file;
    int ok;

    if (!slot_folder(folder, sizeof(folder), slot) || !data_dir_make_folders(folder)) {
        return;
    }
    if (tm != NULL) {
        strftime(now, sizeof(now), "%Y-%m-%d %H:%M:%S", tm);
    }
    read_ini(slot, text);
    ini_value(text, "name", name, sizeof(name));
    ini_value(text, "created", created, sizeof(created));
    clean_name(clean, name);
    snprintf(path, sizeof(path), "%s/slot.ini", folder);
    snprintf(temp, sizeof(temp), "%s.part", path);
    file = fopen(temp, "w");
    ok = file != NULL;
    if (ok) {
        ok = fprintf(file, "# a Citadel save slot (docs/QUICK_SAVES.md)\nname = %s\ncreated = %s\nlast_played = %s\n",
                     clean, created[0] != 0 ? created : now, now) > 0;
        ok = fclose(file) == 0 && ok;
    }
    ok = ok && port_replace_file(temp, path);
    if (!ok) {
        remove(temp);
        port_log("saves: cannot write %s", path);
    }
}

void port_save_slot_name(int slot, char *out, size_t size) {
    char text[INI_SIZE], name[128], clean[PORT_SAVE_NAME_MOST + 1];

    read_ini(slot, text);
    ini_value(text, "name", name, sizeof(name));
    clean_name(clean, name);
    if (clean[0] != 0) {
        snprintf(out, size, "%s", clean);
    } else {
        snprintf(out, size, "Slot %d", slot);
    }
}

/* ---- The saves -------------------------------------------------------------------------------- */
int port_save_path(char *out, size_t size, int slot, int kind, int number, int make) {
    char folder[PATH_SIZE];
    int n;

    if (!slot_folder(folder, sizeof(folder), slot)) {
        return 0;
    }
    n = snprintf(out, size, "%s/%s", folder, kind == PORT_SAVE_QUICK ? "quick" : "saves");
    if (n < 0 || (size_t)n >= size || (make && !data_dir_make_folders(out))) {
        return 0;
    }
    n = kind == PORT_SAVE_QUICK ? snprintf(out, size, "%s/quick/q%d.staquick", folder, number)
                                : snprintf(out, size, "%s/saves/s%04d.stasave", folder, number);
    return n > 0 && (size_t)n < size;
}

/* A file's number in its folder, or -1: only as this program writes it */
static int number_of_name(const char *name, int kind) {
    char same[32];
    int number = name[0] == (kind == PORT_SAVE_QUICK ? 'q' : 's') ? atoi(name + 1) : -1;

    snprintf(same, sizeof(same), kind == PORT_SAVE_QUICK ? "q%d.staquick" : "s%04d.stasave", number);
    return (kind == PORT_SAVE_QUICK ? number >= 0 && number < PORT_SAVE_RING : number >= 1) && strcmp(same, name) == 0
               ? number
               : -1;
}

int port_save_of_path(const char *path, PortSave *save) {
    char mine[PATH_SIZE], theirs[PATH_SIZE];
    const char *name = path + strlen(path), *folder;

    while (name > path && name[-1] != '/' && name[-1] != '\\') {
        name--;
    }
    for (int kind = PORT_SAVE_QUICK; kind <= PORT_SAVE_POINT; kind++) {
        int number = number_of_name(name, kind);

        folder = strstr(path, "slot");
        for (const char *next = folder; next != NULL && next < name; next = strstr(next + 1, "slot")) {
            folder = next; /* (the last one) */
        }
        if (number < 0 || folder == NULL) {
            continue;
        }
        save->slot = atoi(folder + 4);
        save->kind = kind;
        save->number = number;
        if (save->slot < 1 || !port_save_path(mine, sizeof(mine), save->slot, kind, number, 0)) {
            continue;
        }
        snprintf(theirs, sizeof(theirs), "%s", path);
        for (char *c = mine; *c != 0; c++) {
            *c = *c == '\\' ? '/' : *c;
        }
        for (char *c = theirs; *c != 0; c++) {
            *c = *c == '\\' ? '/' : *c;
        }
        if (strcmp(mine, theirs) == 0) {
            return 1;
        }
    }
    return 0;
}

typedef struct {
    int slot, kind;
    PortSave *list;
    int count, most;
} Saves;

static void take_save(const char *name, void *arg) {
    Saves *s = arg;
    int number = number_of_name(name, s->kind);
    char path[PATH_SIZE];
    PortSave *save;

    if (number < 0 || !port_save_path(path, sizeof(path), s->slot, s->kind, number, 0)) {
        return;
    }
    if (s->count == s->most) {
        int most = s->most != 0 ? 2 * s->most : 16;
        PortSave *more = realloc(s->list, (size_t)most * sizeof(*more));

        if (more == NULL) {
            return;
        }
        s->list = more;
        s->most = most;
    }
    save = &s->list[s->count++];
    memset(save, 0, sizeof(*save));
    save->slot = s->slot;
    save->kind = s->kind;
    save->number = number;
    save->damaged = save_file_read(path, NULL, 0, &save->info) != NULL;
    if (save->damaged) {
        memset(&save->info, 0, sizeof(save->info));
    }
}

/* 1 when a was made after b: by the clock, and in the same second by their order in the slot */
static int newer(const PortSave *a, const PortSave *b) {
    if (a->info.time != b->info.time) {
        return a->info.time > b->info.time;
    }
    return a->info.order != b->info.order ? a->info.order > b->info.order : a->number > b->number;
}

static int listed_order(const void *a, const void *b) {
    const PortSave *x = a, *y = b;

    if (x->kind != y->kind) {
        return x->kind - y->kind;
    }
    return newer(x, y) ? -1 : 1;
}

int port_save_list(int slot, int kind, PortSave **list) {
    Saves s = {slot, 0, NULL, 0, 0};
    char folder[PATH_SIZE], path[PATH_SIZE + 8];

    if (slot_folder(folder, sizeof(folder), slot)) {
        for (s.kind = PORT_SAVE_QUICK; s.kind <= PORT_SAVE_POINT; s.kind++) {
            if (kind == PORT_SAVE_ANY || kind == s.kind) {
                snprintf(path, sizeof(path), "%s/%s", folder, s.kind == PORT_SAVE_QUICK ? "quick" : "saves");
                port_folder_names(path, take_save, &s);
            }
        }
    }
    if (s.count > 1) {
        qsort(s.list, (size_t)s.count, sizeof(s.list[0]), listed_order);
    }
    *list = s.list;
    return s.count;
}

int port_save_newest(const PortSave *list, int count, int kind) {
    int best = -1;

    for (int i = 0; i < count; i++) {
        if (!list[i].damaged && (kind == PORT_SAVE_ANY || list[i].kind == kind) && (best < 0 || newer(&list[i], &list[best]))) {
            best = i;
        }
    }
    return best;
}

int port_save_slot_has_saves(int slot) {
    PortSave *list;
    int count = port_save_list(slot, PORT_SAVE_ANY, &list);

    free(list);
    return count > 0;
}

int port_save_slot_fresh(void) {
    int slot = 1;

    while (slot < PORT_SAVE_SLOT_MOST && port_save_slot_has_saves(slot)) {
        slot++;
    }
    return slot;
}

int port_save_ring_next(int slot) {
    PortSave *list;
    int count = port_save_list(slot, PORT_SAVE_QUICK, &list), place = -1;
    const PortSave *of[PORT_SAVE_RING] = {NULL};

    for (int i = 0; i < count; i++) {
        of[list[i].number] = &list[i];
    }
    for (int i = 0; i < PORT_SAVE_RING && place < 0; i++) {
        place = of[i] == NULL || of[i]->damaged ? i : -1;
    }
    if (place < 0) {
        place = 0;
        for (int i = 1; i < PORT_SAVE_RING; i++) {
            place = newer(of[place], of[i]) ? i : place;
        }
    }
    free(list);
    return place;
}

static void take_highest(const char *name, void *arg) {
    int number = number_of_name(name, PORT_SAVE_POINT), *highest = arg;

    *highest = number > *highest ? number : *highest;
}

int port_save_next_number(int slot) {
    char folder[PATH_SIZE], path[PATH_SIZE + 8];
    int highest = 0;

    if (slot_folder(folder, sizeof(folder), slot)) {
        snprintf(path, sizeof(path), "%s/saves", folder);
        port_folder_names(path, take_highest, &highest);
    }
    return highest + 1;
}

uint32_t port_save_next_order(int slot) {
    PortSave *list;
    int count = port_save_list(slot, PORT_SAVE_ANY, &list);
    uint32_t highest = 0;

    for (int i = 0; i < count; i++) {
        highest = list[i].info.order > highest ? list[i].info.order : highest;
    }
    free(list);
    return highest + 1;
}

int port_save_delete(int slot, int kind, int number) {
    static const char *const beside[] = {".stastate", ".stathumb"};
    char path[PATH_SIZE], other[PATH_SIZE + 16];
    int gone;

    if (!port_save_path(path, sizeof(path), slot, kind, number, 0)) {
        return 0;
    }
    gone = remove(path) == 0;
    port_log("saves: %s %s", path, gone ? "deleted" : "could not be deleted");
    if (gone) {
        for (size_t i = 0; i < sizeof(beside) / sizeof(beside[0]); i++) {
            if (save_file_beside(other, sizeof(other), path, beside[i])) {
                remove(other); /* (none is fine) */
            }
        }
        snprintf(other, sizeof(other), "%s.automap", path);
        remove(other);
    }
    return gone;
}
