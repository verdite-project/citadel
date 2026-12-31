/* A file of the game's archive read apart from the game (port/include/port/arc_file.h). The formats are the game's:
   ArcDir and ArcEntry (include/game/core.h), and the two LZs of src/game/core/lz.c. */
#include "port/arc_file.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR DISC_IMAGE_SECTOR_SIZE
#define DIRECTORY_HEADER 16
#define DIRECTORY_ENTRY 32
#define DIRECTORY_MOST 3072          /* (ArcDir.entries) */
#define FILE_MOST (64u << 20)        /* the disc's largest map is far below */
#define ALIGNED 64

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

uint32_t arc_name_hash(const char *name) {
    uint32_t hash = 0;

    for (const char *p = name; *p != 0; p++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    for (; *name != 0; name++) {
        hash = hash >> 26 | hash << 6;
        hash ^= (uint32_t)toupper((unsigned char)*name);
    }
    return hash;
}

/* ---- Unpacking ----------------------------------------------------------------------------------------------------
   Chunks: u16 bytes unpacked, u16 bytes packed (the step to the next), u16 where the literals start after the bits, u16
   none; at 8 the bits, 32 at a time from the lowest. */
#define CHUNK_HEADER 8
#define RECENT 1024 /* 9 + 10 bits' most, and more */

typedef struct {
    const uint8_t *at, *end;
    uint32_t bits;
    unsigned left;
    int past; /* read past the end */
} Bits;

static uint32_t bits_read(Bits *b, unsigned count) {
    uint32_t value = 0;

    for (unsigned got = 0; got < count;) {
        unsigned take;

        if (b->left == 0) {
            if (b->end - b->at < 4) {
                b->past = 1;
                return 0;
            }
            b->bits = get32(b->at);
            b->at += 4;
            b->left = 32;
        }
        take = count - got < b->left ? count - got : b->left;
        value |= (b->bits & (0xffffffffu >> (32 - take))) << got;
        b->bits = take < 32 ? b->bits >> take : 0;
        b->left -= take;
        got += take;
    }
    return value;
}

static uint32_t read_length(Bits *b, uint32_t base) {
    if (bits_read(b, 1) == 0) {
        return base + 1;
    }
    if (bits_read(b, 1) == 0) {
        return bits_read(b, 1) + base + 2;
    }
    if (bits_read(b, 1) == 0) {
        return bits_read(b, 3) + base + 4;
    }
    return bits_read(b, 5) + base + 12;
}

/* one chunk's `size` bytes at out + *done (what is before them is there to copy from): 1, or 0 when damaged */
static int unpack_chunk(int packing, const uint8_t *chunk, const uint8_t *end, uint8_t *out, size_t *done, size_t size) {
    const size_t stop = *done + size;
    const uint8_t *literals = chunk + CHUNK_HEADER + get16(chunk + 4);
    Bits bits = {chunk + CHUNK_HEADER, end, 0, 0, 0};
    uint16_t recent[RECENT];
    size_t at = *done;

    for (uint32_t i = 0; i < RECENT; i++) {
        recent[i] = (uint16_t)(i + 1);
    }
    while (at < stop) {
        uint32_t index, length, distance;

        if (bits_read(&bits, 1) == 0) {
            if (bits.past || literals >= end) {
                return 0;
            }
            out[at++] = *literals++;
            continue;
        }
        if (bits_read(&bits, 1) == 0) {
            index = 0;
            length = read_length(&bits, 0);
        } else if (bits_read(&bits, 1) == 0) {
            index = bits_read(&bits, 3) + 1;
            length = read_length(&bits, 0);
        } else {
            index = bits_read(&bits, 10) + 9;
            length = read_length(&bits, 1);
        }
        if (packing == ARC_LZ && index >= RECENT) {
            return 0;
        }
        distance = packing == ARC_LZ ? recent[index] : index + 1;
        if (bits.past || distance > at || length > stop - at) {
            return 0;
        }
        for (uint32_t i = 0; i < length; i++, at++) {
            out[at] = out[at - distance];
        }
        if (packing == ARC_LZ && index != 0 && length >= 2) { /* (half way to the front) */
            const uint32_t half = index >> 1;

            memmove(&recent[half + 1], &recent[half], (index - half) * sizeof(recent[0]));
            recent[half] = (uint16_t)distance;
        }
    }
    *done = at;
    return 1;
}

int arc_unpack(int packing, const uint8_t *packed, size_t packed_size, uint8_t *out, size_t size) {
    const uint8_t *end = packed + packed_size;
    size_t done = 0;

    if (packing == ARC_STORED) {
        if (packed_size < size) {
            return 0;
        }
        memcpy(out, packed, size);
        return 1;
    }
    if (packing != ARC_LZ && packing != ARC_LZ_NEAR) {
        return 0;
    }
    while (done < size) {
        size_t length, step;

        if (end - packed < CHUNK_HEADER) {
            return 0;
        }
        length = get16(packed);
        step = get16(packed + 2);
        if (length > size - done) {
            length = size - done;
        }
        if (length == 0 || step < CHUNK_HEADER || step > (size_t)(end - packed) ||
            !unpack_chunk(packing, packed, end, out, &done, length)) {
            return 0;
        }
        packed += step;
    }
    return 1;
}

/* ---- The archive -------------------------------------------------------------------------------------------------- */
static uint32_t sectors_of(uint32_t bytes) { return bytes / SECTOR + (bytes % SECTOR != 0); }

/* `bytes` from the archive's sector `from`, a whole number of sectors read: malloc'd, or NULL */
static uint8_t *read_sectors(DiscImage *image, uint32_t lsn, uint32_t from, uint32_t bytes) {
    const uint32_t count = sectors_of(bytes);
    uint8_t *data = malloc((size_t)count * SECTOR);

    if (data != NULL && disc_image_read(image, lsn + from, count, data) != count) {
        free(data);
        return NULL;
    }
    return data;
}

/* malloc's block, its address kept before the aligned bytes */
static uint8_t *aligned_block(size_t size) {
    uint8_t *block = malloc(size + ALIGNED + sizeof(void *)), *at;

    if (block == NULL) {
        return NULL;
    }
    at = block + sizeof(void *);
    at += (ALIGNED - (uintptr_t)at % ALIGNED) % ALIGNED;
    memcpy(at - sizeof(void *), &block, sizeof(block));
    return at;
}

void arc_file_free(uint8_t *file) {
    void *block;

    if (file != NULL) {
        memcpy(&block, file - sizeof(void *), sizeof(block));
        free(block);
    }
}

/* the directory's entry for the name's number: copied to `out`, or 0 */
static int find_entry(DiscImage *image, uint32_t lsn, uint32_t bytes, uint32_t hash, uint8_t out[DIRECTORY_ENTRY]) {
    uint8_t *directory;
    uint32_t count;
    int found = 0;

    if (bytes < SECTOR || (directory = read_sectors(image, lsn, 0, SECTOR)) == NULL) {
        return 0;
    }
    count = memcmp(directory, "STAZ", 4) == 0 ? get32(directory + 8) : 0;
    free(directory);
    if (count == 0 || count > DIRECTORY_MOST || DIRECTORY_HEADER + count * DIRECTORY_ENTRY > bytes ||
        (directory = read_sectors(image, lsn, 0, DIRECTORY_HEADER + count * DIRECTORY_ENTRY)) == NULL) {
        return 0;
    }
    for (uint32_t i = 0; i < count && !found; i++) {
        const uint8_t *entry = directory + DIRECTORY_HEADER + i * DIRECTORY_ENTRY;

        if (get32(entry + 20) == hash) {
            memcpy(out, entry, DIRECTORY_ENTRY);
            found = 1;
        }
    }
    free(directory);
    return found;
}

uint8_t *arc_file_read(DiscImage *image, uint32_t lsn, uint32_t bytes, const char *name, size_t *size) {
    uint8_t entry[DIRECTORY_ENTRY], *packed, *file;
    uint32_t unpacked_size, packed_size, sector;

    *size = 0;
    if (image == NULL || !find_entry(image, lsn, bytes, arc_name_hash(name), entry)) {
        return NULL;
    }
    unpacked_size = get32(entry + 4);
    packed_size = get32(entry + 8);
    sector = get32(entry + 24);
    if (unpacked_size == 0 || unpacked_size > FILE_MOST || packed_size == 0 || packed_size > FILE_MOST ||
        sector > bytes / SECTOR || sectors_of(packed_size) > sectors_of(bytes) - sector) {
        return NULL;
    }
    packed = read_sectors(image, lsn, sector, packed_size);
    file = packed != NULL ? aligned_block(unpacked_size) : NULL;
    if (file != NULL && !arc_unpack(entry[3] - '0', packed, packed_size, file, unpacked_size)) {
        arc_file_free(file);
        file = NULL;
    }
    free(packed);
    *size = file != NULL ? unpacked_size : 0;
    return file;
}
