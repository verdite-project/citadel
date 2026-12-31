/* The game's disc (port/include/port/platform.h): the user's disc image (an .iso or a .chd), listed once
   at start-up, and read by sector for libcdvd (port/sdk/libcdvd.c). One reader: the game's thread. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/disc_image.h"
#include "port/host.h"
#include "port/iso9660.h"
#include "port/platform.h"

typedef struct {
    char path[128]; /* "\TARGET\STAZ.STZ": the disc's, upper case, no version */
    uint32_t lsn;
    uint32_t size;
} DiscFile;

static DiscImage *image;
static char *image_path; /* (for port_disc_open_again) */
static uint32_t disc_sectors;
static DiscFile *files;
static size_t file_count;
static size_t file_capacity;

static void add_file(void *context, const char *path, uint32_t lsn, uint32_t size) {
    DiscFile *file;
    size_t i;

    (void)context;
    if (file_count == file_capacity) {
        size_t capacity = file_capacity ? file_capacity * 2 : 256;
        DiscFile *grown = realloc(files, capacity * sizeof(DiscFile));

        if (grown == NULL) {
            PORT_FATAL("out of memory listing the disc");
        }
        files = grown;
        file_capacity = capacity;
    }
    file = &files[file_count++];
    for (i = 0; path[i] != 0 && i < sizeof(file->path) - 1; i++) {
        file->path[i] = (char)toupper((unsigned char)path[i]);
    }
    file->path[i] = 0;
    file->lsn = lsn;
    file->size = size;
}

/* The 0.3 disc already carries English captions in the video. Identify its creature
   table by name hash and first entry, independent of the ISO/CHD path or disc layout. */
static int has_english_patch(void) {
    unsigned char sector[DISC_IMAGE_SECTOR_SIZE];
    uint32_t lsn, bytes, offset;
    if (!port_disc_find("TARGET/STAZ.STZ", &lsn, &bytes) || bytes < sizeof(sector) ||
        !port_disc_read(lsn, 1, sector) || memcmp(sector, "STAZ", 4) != 0) {
        return 0;
    }
    /* dbchar.txm is entry 15 of the original STAZ directory. */
    const unsigned char *entry = sector + 16 + 15 * 32;
    if (memcmp(entry, "STZ0", 4) != 0 || memcmp(entry + 20, "\xdd\x5e\xfe\x03", 4) != 0) {
        return 0;
    }
    memcpy(&offset, entry + 24, 4);
    if (offset >= bytes / sizeof(sector) || offset > UINT32_MAX - lsn || !port_disc_read(lsn + offset, 1, sector) ||
        memcmp(sector, "STA ", 4) != 0) {
        return 0;
    }
    memcpy(&offset, sector + 20, 4);
    return offset <= sizeof(sector) - sizeof("Galpis") && memcmp(sector + offset, "Galpis", sizeof("Galpis")) == 0;
}

void port_disc_open(const char *path) {
    FILE *file;
    DiscImageResult result;
    Iso9660Result listed;

    if (path == NULL) {
        PORT_FATAL("no disc: give the disc image with --disc PATH (an .iso or a .chd of your own disc)");
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        PORT_FATAL("cannot open the disc image %s", path);
    }
    result = disc_image_open(file, &image);
    if (result != DISC_IMAGE_OK) {
        PORT_FATAL("%s: %s", path, disc_image_result_text(result));
    }
    listed = iso9660_list(image, &disc_sectors, add_file, NULL);
    if (listed != ISO9660_OK) {
        PORT_FATAL("%s: not a readable ISO 9660 disc", path);
    }
    image_path = malloc(strlen(path) + 1);
    if (image_path != NULL) {
        strcpy(image_path, path);
    }
    port_options.english_disc = has_english_patch();
    port_log("disc: %s (%s), %zu files, %u sectors", path, disc_image_format(image), file_count, disc_sectors);
}

DiscImage *port_disc_open_again(void) {
    FILE *file = image_path != NULL ? fopen(image_path, "rb") : NULL;
    DiscImage *again = NULL;

    return file != NULL && disc_image_open(file, &again) == DISC_IMAGE_OK ? again : NULL;
}

/* The disc's form of a path the game names: "cdrom0:\TARGET\STAZ.STZ;1" -> "\TARGET\STAZ.STZ". */
static void disc_path(const char *name, char *out, size_t out_size) {
    const char *colon = strchr(name, ':');
    size_t n = 0;

    if (colon != NULL) {
        name = colon + 1;
    }
    if (*name != '\\' && *name != '/' && n + 1 < out_size) {
        out[n++] = '\\';
    }
    for (; *name != 0 && *name != ';' && n + 1 < out_size; name++) {
        out[n++] = *name == '/' ? '\\' : (char)toupper((unsigned char)*name);
    }
    out[n] = 0;
}

int port_disc_find(const char *name, uint32_t *lsn, uint32_t *size) {
    char path[128];
    size_t i;

    disc_path(name, path, sizeof(path));
    for (i = 0; i < file_count; i++) {
        if (strcmp(files[i].path, path) == 0) {
            *lsn = files[i].lsn;
            *size = files[i].size;
            return 1;
        }
    }
    return 0;
}

int port_disc_read(uint32_t lsn, uint32_t sectors, void *buffer) {
    if (image == NULL || lsn > disc_sectors || sectors > disc_sectors - lsn) {
        return 0;
    }
    return disc_image_read(image, lsn, sectors, buffer) == sectors;
}
