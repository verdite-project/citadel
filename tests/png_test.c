/* The PNG writer (port/platform/png.c): a 3x2 picture is written, read back and checked: the signature,
   IHDR, each chunk's CRC (against a bit-by-bit CRC-32), the zlib stream's stored blocks and Adler-32, and
   the pixels. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/png.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

static uint32_t get32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t crc32_slow(const uint8_t *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;

    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

int main(int argc, char **argv) {
    const uint32_t width = 3, height = 2;
    const uint32_t pixels[6] = {0xFF0000FFu, 0xFF00FF00u, 0xFFFF0000u, 0x00123456u, 0xFFFFFFFFu, 0xFF000000u};
    const char *path = argc > 1 ? argv[1] : "png_test.png";
    uint8_t file[4096];
    size_t size, at;
    FILE *f;

    CHECK(port_png_write(path, pixels, width, height) == 1);
    CHECK(port_png_write(path, pixels, 0, height) == 0);
    CHECK(port_png_write(path, pixels, width, height) == 1);
    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    size = fread(file, 1, sizeof(file), f);
    fclose(f);
    remove(path);

    CHECK(size > 8 && memcmp(file, "\x89PNG\r\n\x1a\n", 8) == 0);
    uint8_t raw[64];
    size_t raw_size = 0;
    int ended = 0;
    for (at = 8; at + 12 <= size && !ended;) {
        uint32_t length = get32(file + at);
        const uint8_t *type = file + at + 4, *data = file + at + 8;

        CHECK(at + 12 + length <= size);
        CHECK(get32(data + length) == crc32_slow(type, length + 4));
        if (memcmp(type, "IHDR", 4) == 0) {
            CHECK(length == 13);
            CHECK(get32(data) == width && get32(data + 4) == height);
            CHECK(data[8] == 8 && data[9] == 2 && data[10] == 0 && data[11] == 0 && data[12] == 0);
        } else if (memcmp(type, "IDAT", 4) == 0) {
            size_t z = 2;
            int final = 0;

            CHECK(data[0] == 0x78 && ((data[0] << 8) | data[1]) % 31 == 0);
            while (!final && z + 5 <= length) {
                uint32_t n = data[z + 1] | (data[z + 2] << 8);

                final = data[z] & 1;
                CHECK((data[z] & 6) == 0); /* stored */
                CHECK((uint16_t)~n == (data[z + 3] | (data[z + 4] << 8)));
                CHECK(raw_size + n <= sizeof(raw));
                memcpy(raw + raw_size, data + z + 5, n);
                raw_size += n;
                z += 5 + n;
            }
            uint32_t a = 1, b = 0;
            for (size_t i = 0; i < raw_size; i++) {
                a = (a + raw[i]) % 65521;
                b = (b + a) % 65521;
            }
            CHECK(final && z + 4 == length && get32(data + z) == ((b << 16) | a));
        } else if (memcmp(type, "IEND", 4) == 0) {
            ended = 1;
        }
        at += 12 + length;
    }
    CHECK(ended && at == size);
    CHECK(raw_size == height * (width * 3 + 1));
    for (uint32_t y = 0; y < height && raw_size == height * (width * 3 + 1); y++) {
        const uint8_t *row = raw + y * (width * 3 + 1);

        CHECK(row[0] == 0);
        for (uint32_t x = 0; x < width; x++) {
            uint32_t p = pixels[y * width + x];

            CHECK(row[1 + x * 3] == (uint8_t)p && row[2 + x * 3] == (uint8_t)(p >> 8) &&
                  row[3 + x * 3] == (uint8_t)(p >> 16));
        }
    }
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("png: ok");
    return 0;
}
