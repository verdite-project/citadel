/* The saves' pictures (port/include/port/save_picture.h). The file: "STATHUMB", u32 width, u32 height, u32 a hash of
   the pixels, then their RGB, row after row; little-endian. */
#include "port/save_picture.h"

#include <stdio.h>
#include <string.h>

#include "port/file_replace.h"
#include "port/platform.h"
#include "port/widescreen.h"

#define HEADER_SIZE 20
#define PATH_SIZE 1100
#define DARK 12 /* a picture whose brightest colour is no more than this shows nothing */

static const char magic[8] = {'S', 'T', 'A', 'T', 'H', 'U', 'M', 'B'};
static int waiting;
static char wanted_path[PATH_SIZE];
static PortSavePicture taken, kept;

static void put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t hash_pixels(const PortSavePicture *picture) {
    const size_t bytes = (size_t)picture->width * (size_t)picture->height * 3;
    uint32_t h = 0x811C9DC5u;

    for (size_t i = 0; i < bytes; i++) {
        h = (h ^ picture->rgb[i]) * 0x01000193u;
    }
    return h;
}

static void write_picture(const char *path, const PortSavePicture *picture) {
    const size_t bytes = (size_t)picture->width * (size_t)picture->height * 3;
    uint8_t header[HEADER_SIZE];
    char temp[PATH_SIZE + 8];
    FILE *file;
    int ok;

    snprintf(temp, sizeof(temp), "%s.part", path);
    memcpy(header, magic, sizeof(magic));
    put32(header + 8, (uint32_t)picture->width);
    put32(header + 12, (uint32_t)picture->height);
    put32(header + 16, hash_pixels(picture));
    file = fopen(temp, "wb");
    ok = file != NULL;
    if (ok) {
        ok = fwrite(header, sizeof(header), 1, file) == 1 && fwrite(picture->rgb, 1, bytes, file) == bytes;
        ok = fclose(file) == 0 && ok;
    }
    if (!ok || !port_replace_file(temp, path)) {
        remove(temp);
        port_log("saves: cannot write %s", path); /* (the save itself is good) */
    }
}

int port_save_picture_read(const char *path, PortSavePicture *picture) {
    uint8_t header[HEADER_SIZE];
    FILE *file = fopen(path, "rb");
    int ok;

    picture->width = picture->height = 0;
    if (file == NULL) {
        return 0;
    }
    ok = fread(header, sizeof(header), 1, file) == 1 && memcmp(header, magic, sizeof(magic)) == 0;
    if (ok) {
        const uint32_t width = get32(header + 8), height = get32(header + 12);

        ok = width >= 1 && width <= PORT_SAVE_PICTURE_WIDTH && height >= 1 && height <= PORT_SAVE_PICTURE_HEIGHT &&
             fread(picture->rgb, 1, (size_t)width * height * 3, file) == (size_t)width * height * 3;
        if (ok) {
            picture->width = (int)width;
            picture->height = (int)height;
            ok = hash_pixels(picture) == get32(header + 16);
        }
    }
    fclose(file);
    if (!ok) {
        picture->width = picture->height = 0;
    }
    return ok;
}

void port_save_picture_ask(const char *path) {
    snprintf(wanted_path, sizeof(wanted_path), "%s", path != NULL ? path : "");
    if (path == NULL) {
        kept.width = kept.height = 0;
    }
    waiting = 1;
}

void port_save_picture_write(const char *path) {
    if (kept.width > 0) {
        write_picture(path, &kept);
    }
}

void port_save_picture_forget(void) {
    waiting = 0;
    kept.width = kept.height = 0;
}

int port_save_picture_wanted(void) {
    return waiting;
}

void port_save_picture_shrink(PortSavePicture *out, const uint32_t *rgba, int width, int height, int across, int down) {
    int w = PORT_SAVE_PICTURE_WIDTH, h = PORT_SAVE_PICTURE_HEIGHT, brightest = 0;

    out->width = out->height = 0;
    if (width <= 0 || height <= 0 || across <= 0 || down <= 0) {
        return;
    }
    if (across * h >= down * w) {
        h = down * w / across;
    } else {
        w = across * h / down;
    }
    w = w < 1 ? 1 : w;
    h = h < 1 ? 1 : h;
    for (int y = 0; y < h; y++) {
        const int y0 = (int)((long long)y * height / h), y1 = (int)((long long)(y + 1) * height / h);

        for (int x = 0; x < w; x++) {
            const int x0 = (int)((long long)x * width / w), x1 = (int)((long long)(x + 1) * width / w);
            unsigned sum[3] = {0, 0, 0}, count = 0;

            for (int v = y0; v < (y1 > y0 ? y1 : y0 + 1); v++) {
                for (int u = x0; u < (x1 > x0 ? x1 : x0 + 1); u++) {
                    const uint32_t p = rgba[(size_t)v * (size_t)width + (size_t)u];

                    sum[0] += p & 0xFF;
                    sum[1] += p >> 8 & 0xFF;
                    sum[2] += p >> 16 & 0xFF;
                    count++;
                }
            }
            for (int c = 0; c < 3; c++) {
                const int value = (int)(sum[c] / count);

                out->rgb[3 * (y * w + x) + c] = (uint8_t)value;
                brightest = value > brightest ? value : brightest;
            }
        }
    }
    if (brightest > DARK) {
        out->width = w;
        out->height = h;
    }
}

void port_save_picture_take(const uint32_t *rgba, int width, int height) {
    const PortShape shape = port_picture_shape();

    if (!waiting || width <= 0 || height <= 0) {
        return;
    }
    waiting = 0;
    port_save_picture_shrink(&taken, rgba, width, height, shape.across, shape.down);
    if (wanted_path[0] == 0) {
        kept = taken;
    } else if (taken.width > 0) {
        write_picture(wanted_path, &taken);
    }
}
