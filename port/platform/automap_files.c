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

static int write_bytes(const char *path, const uint8_t *data, size_t size) {
    char temp[PATH_SIZE + 8];
    FILE *file;
    int ok;

    if (data == NULL || snprintf(temp, sizeof(temp), "%s.part", path) >= (int)sizeof(temp)) {
        port_log("[automap] cannot keep %s", path);
        return 0;
    }
    file = fopen(temp, "wb");
    ok = file != NULL && fwrite(data, 1, size, file) == size;
    if (file != NULL) {
        ok = fclose(file) == 0 && ok;
    }
    ok = ok && port_replace_file(temp, path);
    if (!ok) {
        remove(temp);
        port_log("[automap] cannot write %s", path);
    }
    return ok;
}

static int write_fog(const char *path) {
    uint8_t *data = NULL;
    const size_t size = port_automap_serialize(&data);
    const int ok = write_bytes(path, data, size);

    free(data);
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

/* ---- The areas' shapes: automap/shapes/area_NN.bin ---- */
#define SHAPES 256 /* an area's number is below this */
static uint8_t shape_tried[SHAPES]; /* read back, or found missing, this run */

static int shape_file(char *out, size_t size, int map) {
    char folder[PATH_SIZE];
    int n = snprintf(folder, sizeof(folder), "%s/automap/shapes", port_data_dir());

    if (map < 0 || map >= SHAPES || n < 0 || (size_t)n >= sizeof(folder) || !data_dir_make_folders(folder)) {
        return 0;
    }
    n = snprintf(out, size, "%s/area_%02d.bin", folder, map);
    return n >= 0 && (size_t)n < size;
}

void port_automap_shape_keep(int map) {
    char path[PATH_SIZE];
    uint8_t *data, *kept = NULL;
    size_t size, kept_size = 0;
    FILE *file;

    if (!shape_file(path, sizeof(path), map)) {
        return;
    }
    shape_tried[map] = 1;
    size = port_automap_shape_write(map, &data);
    file = fopen(path, "rb");
    if (file != NULL) {
        kept = read_whole(file, &kept_size);
        fclose(file);
    }
    if (size > 0 && (kept == NULL || kept_size != size || memcmp(kept, data, size) != 0)) {
        write_bytes(path, data, size);
    }
    free(kept);
    free(data);
}

/* the first area seen, or beside one that is, whose shape is neither built nor looked for yet: looked for */
static void shape_poll(void) {
    for (int i = 0; i < port_automap_area_count(); i++) {
        const int map = port_automap_area_at(i);
        char path[PATH_SIZE];
        uint8_t *data;
        size_t size = 0;
        FILE *file;

        if (map < 0 || map >= SHAPES || shape_tried[map] || !port_automap_area_seen(map) ||
            port_automap_shape(map) != NULL) {
            continue;
        }
        shape_tried[map] = 1;
        file = shape_file(path, sizeof(path), map) ? fopen(path, "rb") : NULL;
        if (file == NULL) {
            return;
        }
        data = read_whole(file, &size);
        fclose(file);
        if (data == NULL || !port_automap_shape_read(data, size)) {
            port_log("[automap] %s is not an area's shape, or is damaged: left alone", path);
        }
        free(data);
        return;
    }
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
    shape_poll();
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
    memset(shape_tried, 0, sizeof(shape_tried));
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

    port_automap_loaded();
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

    port_automap_loaded();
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
