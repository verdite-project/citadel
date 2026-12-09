/* The automap's files (port/include/port/automap.h), as Holyland's: the fog of war kept in the data folder's
   automap/live.bin, beside each quick save and with each memory card save, and brought back as each is loaded.
   The game's thread. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/automap.h"
#include "port/data_dir.h"
#include "port/file_replace.h"
#include "port/platform.h"
#include "port/settings.h"

#define LIVE_AFTER_SECONDS 5.0   /* live.bin written this long after the fog changed */
#define FOG_FILE_MAX (16u << 20) /* a fog file larger is not one of ours */
#define BESIDE_SUFFIX ".automap"
#define PATH_SIZE 1200

static struct {
    int started;
    unsigned written;  /* the fog's version live.bin holds */
    double changed_at; /* when the fog first changed since it was written, -1: not since */
} files = {0, 0, -1.0};

/* the folder's file `name`: 1, or 0 when the path is too long or the folder cannot be made */
static int folder_file(char *out, size_t size, const char *name) {
    char folder[PATH_SIZE];
    int n = snprintf(folder, sizeof(folder), "%s/automap", port_data_dir());

    if (n < 0 || (size_t)n >= sizeof(folder) || !data_dir_make_folders(folder)) {
        return 0;
    }
    n = snprintf(out, size, "%s/%s", folder, name);
    return n >= 0 && (size_t)n < size;
}

static int beside(char *out, size_t size, const char *quick_path) {
    int n = quick_path != NULL ? snprintf(out, size, "%s%s", quick_path, BESIDE_SUFFIX) : -1;
    return n >= 0 && (size_t)n < size;
}

static int write_fog(const char *path) {
    char temp[PATH_SIZE + 8];
    uint8_t *data = NULL;
    size_t size = port_automap_serialize(&data);
    FILE *file;
    int ok;

    if (data == NULL || snprintf(temp, sizeof(temp), "%s.part", path) >= (int)sizeof(temp)) {
        free(data);
        port_log("[automap] cannot keep the explored maps in %s", path);
        return 0;
    }
    file = fopen(temp, "wb");
    ok = file != NULL && fwrite(data, 1, size, file) == size;
    if (file != NULL) {
        ok = fclose(file) == 0 && ok;
    }
    free(data);
    ok = ok && port_replace_file(temp, path);
    if (!ok) {
        remove(temp);
        port_log("[automap] cannot write %s", path);
    }
    return ok;
}

/* the whole of a file, at most FOG_FILE_MAX bytes: malloc'd (*size its length), NULL when absent or unreadable */
static uint8_t *read_whole(FILE *file, size_t *size) {
    long length;
    uint8_t *data;

    if (fseek(file, 0, SEEK_END) != 0) {
        return NULL;
    }
    length = ftell(file);
    if (length <= 0 || (unsigned long)length > FOG_FILE_MAX || fseek(file, 0, SEEK_SET) != 0) {
        return NULL;
    }
    data = malloc((size_t)length);
    if (data == NULL || fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        return NULL;
    }
    *size = (size_t)length;
    return data;
}

/* 1 when the file was there, ours and read */
static int read_fog(const char *path) {
    FILE *file = fopen(path, "rb");
    uint8_t *data;
    size_t size = 0;
    int ok;

    if (file == NULL) {
        return 0;
    }
    data = read_whole(file, &size);
    fclose(file);
    ok = data != NULL && port_automap_deserialize(data, size);
    free(data);
    if (!ok) {
        port_log("[automap] %s is not an automap file, or is damaged: left alone", path);
    }
    return ok;
}

static void write_live(void) {
    char path[PATH_SIZE];

    if (folder_file(path, sizeof(path), "live.bin") && write_fog(path)) {
        files.written = port_automap_fog_version();
        files.changed_at = -1.0;
    }
}

static void at_exit(void) {
    if (files.started && files.written != port_automap_fog_version()) {
        write_live();
    }
}

/* The files' first use this run. Only a plain first poll reads live.bin: a new game or a save loaded first decides
   what was explored, and live.bin read after would undo it. */
static void files_start(int read_live) {
    char path[PATH_SIZE];

    if (files.started) {
        return;
    }
    files.started = 1;
    if (atexit(at_exit) != 0) {
        port_log("[automap] live.bin will not be written at the end");
    }
    if (read_live && folder_file(path, sizeof(path), "live.bin") && read_fog(path)) {
        port_log("[automap] the explored maps read from automap/live.bin");
    }
    files.written = port_automap_fog_version();
}

void port_automap_files_poll(void) {
    if (!port_automap.enabled) {
        return;
    }
    if (!files.started) {
        files_start(1);
        return;
    }
    if (files.written == port_automap_fog_version()) {
        return;
    }
    if (files.changed_at < 0) {
        files.changed_at = port_wall_seconds();
    } else if (port_wall_seconds() - files.changed_at >= LIVE_AFTER_SECONDS) {
        write_live();
    }
}

void port_automap_new_game(void) {
    if (!port_automap.enabled) {
        return;
    }
    files_start(0);
    port_automap_forget();
    port_log("[automap] a new game: nothing explored");
}

void port_automap_card_saved(int port, int slot) {
    char name[64], path[PATH_SIZE];

    if (!port_automap.enabled) {
        return;
    }
    snprintf(name, sizeof(name), "card%d_%d.bin", port, slot);
    if (folder_file(path, sizeof(path), name) && write_fog(path)) {
        port_log("[automap] the explored maps kept with card %d's save %d", port, slot);
    }
    write_live();
}

void port_automap_card_loaded(int port, int slot) {
    char name[64], path[PATH_SIZE];

    if (!port_automap.enabled) {
        return;
    }
    files_start(0);
    snprintf(name, sizeof(name), "card%d_%d.bin", port, slot);
    if (folder_file(path, sizeof(path), name) && read_fog(path)) {
        port_log("[automap] the explored maps of card %d's save %d brought back", port, slot);
    }
}

void port_automap_beside_saved(const char *quick_path) {
    char path[PATH_SIZE];

    if (!port_automap.enabled || !beside(path, sizeof(path), quick_path)) {
        return;
    }
    write_fog(path);
    write_live();
}

void port_automap_beside_loaded(const char *quick_path) {
    char path[PATH_SIZE];

    if (!port_automap.enabled || !beside(path, sizeof(path), quick_path)) {
        return;
    }
    files_start(0);
    if (read_fog(path)) {
        port_log("[automap] the explored maps of %s brought back", quick_path);
    }
}

void port_automap_beside_removed(const char *quick_path) {
    char path[PATH_SIZE];

    if (beside(path, sizeof(path), quick_path)) {
        remove(path); /* (none is fine: the automap was off when it was made) */
    }
}
