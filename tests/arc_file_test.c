/* The archive's files read apart from the game (port/platform/arc_file.c): names, the two packings, and a small archive
   on a small image, whole and damaged. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/arc_file.h"

static int failures;
#define CHECK(ok) ((ok) ? (void)0 : (void)(failures++, printf("line %d: %s\n", __LINE__, #ok)))

/* the image: sectors in memory */
struct DiscImage {
    uint8_t sectors[8][DISC_IMAGE_SECTOR_SIZE];
};
uint32_t disc_image_read(DiscImage *image, uint32_t lsn, uint32_t count, void *buffer) {
    if (lsn >= 8 || count > 8 - lsn) {
        return 0;
    }
    memcpy(buffer, image->sectors[lsn], (size_t)count * DISC_IMAGE_SECTOR_SIZE);
    return count;
}

/* a packed file made by hand: bits from the lowest, literals after them */
static struct {
    uint32_t words[8];
    int bits;
    uint8_t literals[32];
    int count;
} made;

static void put(uint32_t value, int bits) {
    for (int i = 0; i < bits; i++, made.bits++) {
        made.words[made.bits / 32] |= (value >> i & 1u) << (made.bits % 32);
    }
}
static void literal(char c) {
    put(0, 1);
    made.literals[made.count++] = (uint8_t)c;
}
static void put16(uint8_t *at, unsigned v) {
    at[0] = (uint8_t)v;
    at[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *at, uint32_t v) {
    put16(at, v & 0xffff);
    put16(at + 2, v >> 16);
}
/* the chunk of `size` bytes unpacked, at out: its length */
static size_t chunk(uint8_t *out, unsigned size) {
    const size_t words = (size_t)(made.bits + 31) / 32 * 4;

    memset(out, 0, 8);
    put16(out, size);
    put16(out + 2, (unsigned)(8 + words) + (unsigned)made.count);
    put16(out + 4, (unsigned)words);
    for (size_t i = 0; i < words; i += 4) {
        put32(out + 8 + i, made.words[i / 4]);
    }
    memcpy(out + 8 + words, made.literals, (size_t)made.count);
    return 8 + words + (size_t)made.count;
}

/* "abcabcabcXccc": three literals, a match of 6 from 3 back, one literal, then one of 3 */
static size_t pack(uint8_t *out, int packing) {
    memset(&made, 0, sizeof(made));
    literal('a');
    literal('b');
    literal('c');
    put(1, 1);              /* a match */
    put(1, 1), put(0, 1);   /* its place: 3 bits + 1 */
    put(1, 3);              /* the third: 3 back */
    put(1, 1), put(1, 1), put(0, 1), put(2, 3); /* 6 long */
    literal('X');
    /* 2 back, a "c" and "X"... the list now has 3 at its second place (index 1), and 2 behind it */
    put(1, 1);
    put(1, 1), put(0, 1);
    put(packing == ARC_LZ ? 1 : 0, 3);
    put(1, 1), put(0, 1), put(1, 1); /* 3 long */
    return chunk(out, 13);
}

int main(void) {
    static struct DiscImage image;
    uint8_t packed[128], out[64];
    uint8_t *file;
    size_t size, got = 1;

    CHECK(arc_name_hash("a") == 'A' && arc_name_hash("map/ab") == (('A' << 6) ^ 'B'));
    CHECK(arc_name_hash("map/m0010m.stm") == arc_name_hash("X\\M0010M.STM"));

    for (int packing = ARC_LZ_NEAR; packing <= ARC_LZ; packing++) {
        size = pack(packed, packing);
        memset(out, 0, sizeof(out));
        CHECK(arc_unpack(packing, packed, size, out, 13) == 1);
        CHECK(memcmp(out, "abcabcabcXcXc", 13) == 0);
        CHECK(arc_unpack(packing, packed, size, out, 5) == 0 || out[4] == 'b'); /* (cut short: never past it) */
        CHECK(arc_unpack(packing, packed, size, out, 14) == 0); /* (it has not as many) */
        for (size_t cut = 0; cut < size; cut++) {
            CHECK(arc_unpack(packing, packed, cut, out, 13) == 0);
        }
    }
    CHECK(arc_unpack(ARC_STORED, (const uint8_t *)"xyz", 3, out, 3) == 1 && memcmp(out, "xyz", 3) == 0);
    CHECK(arc_unpack(ARC_STORED, packed, 2, out, 3) == 0 && arc_unpack(7, packed, 2, out, 1) == 0);

    /* an archive at sector 2, its one file at its sector 1 */
    size = pack(packed, ARC_LZ);
    memcpy(image.sectors[2], "STAZ", 4);
    put32(image.sectors[2] + 8, 1);
    memcpy(image.sectors[2] + 16, "LZ_2", 4);
    put32(image.sectors[2] + 20, 13);
    put32(image.sectors[2] + 24, (uint32_t)size);
    put32(image.sectors[2] + 36, arc_name_hash("map/one.stm"));
    put32(image.sectors[2] + 40, 1);
    memcpy(image.sectors[3], packed, size);
    file = arc_file_read(&image, 2, 2 * DISC_IMAGE_SECTOR_SIZE, "map/one.stm", &got);
    CHECK(file != NULL && got == 13 && memcmp(file, "abcabcabcXcXc", 13) == 0 && (uintptr_t)file % 16 == 0);
    arc_file_free(file);
    CHECK(arc_file_read(&image, 2, 2 * DISC_IMAGE_SECTOR_SIZE, "map/two.stm", &got) == NULL && got == 0);
    CHECK(arc_file_read(&image, 1, 2 * DISC_IMAGE_SECTOR_SIZE, "map/one.stm", &got) == NULL);
    CHECK(arc_file_read(NULL, 2, 2 * DISC_IMAGE_SECTOR_SIZE, "map/one.stm", &got) == NULL);
    put32(image.sectors[2] + 40, 900); /* (past the archive) */
    CHECK(arc_file_read(&image, 2, 2 * DISC_IMAGE_SECTOR_SIZE, "map/one.stm", &got) == NULL);
    put32(image.sectors[2] + 8, 0xffffffffu);
    CHECK(arc_file_read(&image, 2, 2 * DISC_IMAGE_SECTOR_SIZE, "map/one.stm", &got) == NULL);
    printf("arc_file: %d failures\n", failures);
    return failures != 0;
}
