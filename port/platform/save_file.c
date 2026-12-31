/* A save's file (port/include/port/save_file.h) */
#include "port/save_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/file_replace.h"
#include "port/quick_info.h"

#define VERSION 1u
#define HEADER_SIZE 40u
#define INFO_SIZE_MAX 0x10000u
#define HASH_START 0xCBF29CE484222325ull
#define PATH_SIZE 1100

static const uint8_t magic[8] = {'S', 'T', 'A', 'Q', 'U', 'I', 'C', 'K'};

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

static uint32_t get16(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p) {
    return get16(p) | get16(p + 2) << 16;
}

static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

static uint64_t hash_bytes(uint64_t h, const uint8_t *data, size_t size) {
    for (size_t i = 0; i < size; i++) {
        h = (h ^ data[i]) * 0x100000001B3ull;
    }
    return h;
}

/* ---- Writing ---------------------------------------------------------------------------------- */
int save_file_write(const char *path, const uint8_t *image, size_t size, const PortQuickInfo *info) {
    uint8_t header[HEADER_SIZE] = {0}, block[PORT_QUICK_INFO_SIZE];
    char temp[PATH_SIZE];
    FILE *file;
    int ok, n = snprintf(temp, sizeof(temp), "%s.part", path);

    if (n < 0 || (size_t)n >= sizeof(temp) || size < 0x100 || size > SAVE_FILE_IMAGE_MAX ||
        get32(image) != SAVE_FILE_IMAGE_TAG) {
        return 0;
    }
    port_quick_info_pack(block, info);
    memcpy(header, magic, sizeof(magic));
    put32(header + 8, VERSION);
    put32(header + 12, HEADER_SIZE);
    put32(header + 16, SAVE_FILE_IMAGE_TAG);
    put32(header + 20, (uint32_t)size);
    put32(header + 24, sizeof(block));
    put64(header + 32, hash_bytes(hash_bytes(HASH_START, block, sizeof(block)), image, size));
    file = fopen(temp, "wb");
    ok = file != NULL;
    if (ok) {
        ok = fwrite(header, sizeof(header), 1, file) == 1 && fwrite(block, sizeof(block), 1, file) == 1 &&
             fwrite(image, 1, size, file) == size && port_sync_file(file);
        ok = fclose(file) == 0 && ok;
    }
    ok = ok && port_replace_file(temp, path);
    if (!ok) {
        remove(temp);
    }
    return ok;
}

int save_file_copy(const char *from, const char *to) {
    static char chunk[1 << 16];
    char temp[PATH_SIZE];
    FILE *in, *out;
    size_t got;
    int ok, n = snprintf(temp, sizeof(temp), "%s.part", to);

    if (n < 0 || (size_t)n >= sizeof(temp) || (in = fopen(from, "rb")) == NULL) {
        return 0;
    }
    out = fopen(temp, "wb");
    ok = out != NULL;
    while (ok) {
        got = fread(chunk, 1, sizeof(chunk), in);
        ok = got == 0 || fwrite(chunk, 1, got, out) == got;
        if (got < sizeof(chunk)) {
            ok = ok && !ferror(in);
            break;
        }
    }
    fclose(in);
    if (out != NULL) {
        ok = ok && port_sync_file(out);
        ok = fclose(out) == 0 && ok;
    }
    ok = ok && port_replace_file(temp, to);
    if (!ok) {
        remove(temp);
    }
    return ok;
}

/* ---- Reading ---------------------------------------------------------------------------------- */
/* Checks a header: NULL, or why the file is not one this program reads */
static const char *check_header(const uint8_t *h, uint32_t *image_size, uint32_t *info_size) {
    if (memcmp(h, magic, sizeof(magic)) != 0) {
        return "it is not a save";
    }
    if (get32(h + 8) != VERSION || get32(h + 12) != HEADER_SIZE) {
        return "it is a save of another version of the format";
    }
    if (get32(h + 16) != SAVE_FILE_IMAGE_TAG) {
        return "its save image is not the game's";
    }
    *image_size = get32(h + 20);
    *info_size = get32(h + 24);
    if (*image_size < 0x100 || *image_size > SAVE_FILE_IMAGE_MAX || *info_size < PORT_QUICK_INFO_SIZE_MIN ||
        *info_size > INFO_SIZE_MAX) {
        return "the file is damaged";
    }
    return NULL;
}

const char *save_file_read(const char *path, uint8_t *image, size_t size, PortQuickInfo *info) {
    static uint8_t body[INFO_SIZE_MAX + SAVE_FILE_IMAGE_MAX];
    uint8_t header[HEADER_SIZE];
    uint32_t image_size = 0, info_size = 0;
    const char *why;
    FILE *file = fopen(path, "rb");

    if (file == NULL) {
        return "there is no such save";
    }
    why = fread(header, sizeof(header), 1, file) == 1 ? check_header(header, &image_size, &info_size)
                                                      : "it is not a save";
    if (why == NULL && image != NULL && image_size != size) {
        why = "its save image is of another size than the game's";
    }
    if (why == NULL) {
        const size_t whole = (size_t)info_size + image_size;

        if (fread(body, 1, whole, file) != whole) {
            why = "the file is cut short";
        } else if (hash_bytes(HASH_START, body, whole) != get64(header + 32)) {
            why = "the file is damaged (its hash does not match)";
        }
    }
    fclose(file);
    if (why == NULL) {
        port_quick_info_unpack(body, info_size, info);
        if (image != NULL) {
            memcpy(image, body + info_size, image_size);
        }
    }
    return why;
}

const char *save_file_image_size(const char *path, size_t *size) {
    uint8_t header[HEADER_SIZE];
    uint32_t image_size = 0, info_size = 0;
    FILE *file = fopen(path, "rb");
    const char *why;

    if (file == NULL) {
        return "there is no such save";
    }
    why = fread(header, sizeof(header), 1, file) == 1 ? check_header(header, &image_size, &info_size)
                                                      : "it is not a save";
    fclose(file);
    *size = image_size;
    return why;
}

/* ---- The image's own words -------------------------------------------------------------------- */
/* PlayerData (game/save.h), after its chunk's header: PlayerSummary, the place, and the play time as a sceCdCLOCK */
#define PLAYER 0x20u
#define PLAY_TIME (PLAYER + 0x98u)

static int get_s16(const uint8_t *p) {
    return (int16_t)get16(p);
}

int save_file_image_info(const uint8_t *image, size_t size, PortQuickInfo *info) {
    const uint8_t *p = image + PLAYER, *time = image + PLAY_TIME;

    memset(info, 0, sizeof(*info));
    if (size < PLAY_TIME + 8 || get32(image) != SAVE_FILE_IMAGE_TAG) {
        return 0;
    }
    info->hp_max = get_s16(p);
    info->mp_max = get_s16(p + 2);
    info->hp = get_s16(p + 4);
    info->mp = get_s16(p + 6);
    info->cunes = get_s16(p + 12);
    info->new_game_plus = p[14];
    info->area = p[15];
    for (int i = 0; i < 3; i++) {
        info->position[i] = (float)get_s16(p + 16 + 2 * i);
    }
    for (int i = 0; i < 2; i++) {
        info->rotation[i] = (float)get_s16(p + 22 + 2 * i) / 4096.0f;
    }
    /* second, minute, hour and the day, which the game counts in 99 hours */
    info->play_seconds = time[1] + 60u * (time[2] + 60u * time[3]) + 356400u * time[5];
    return 1;
}

int save_file_beside(char *out, size_t size, const char *save_path, const char *extension) {
    static const char *const suffixes[] = {".staquick", ".stasave"};
    size_t length = strlen(save_path), stem = length;
    int n;

    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        size_t suffix = strlen(suffixes[i]);

        if (length > suffix && strcmp(save_path + length - suffix, suffixes[i]) == 0) {
            stem = length - suffix;
        }
    }
    n = snprintf(out, size, "%.*s%s", (int)stem, save_path, extension);
    return n > 0 && (size_t)n < size;
}

/* ---- A memory card's file --------------------------------------------------------------------- */
int save_file_card_read(const char *path, uint8_t *data, size_t size) {
    uint8_t block[1024];
    size_t at = 0;
    FILE *file = fopen(path, "rb");
    int ok;

    if (file == NULL) {
        return 0;
    }
    ok = fread(block, 4, 1, file) == 1 && get32(block) == size;
    while (ok && at < size) {
        const size_t most = at == 0 ? 0x3FB : 0x3FF; /* (the size and a checksum are of the first block's 1024) */
        const size_t part = size - at < most ? size - at : most;
        uint8_t checksum = 0;

        ok = fread(block, 1, part + 1, file) == part + 1;
        for (size_t i = 0; ok && i < part; i++) {
            checksum = (uint8_t)(checksum + (uint8_t)~block[i]);
        }
        ok = ok && checksum == block[part];
        if (ok) {
            memcpy(data + at, block, part);
            at += part;
        }
    }
    fclose(file);
    return ok;
}
