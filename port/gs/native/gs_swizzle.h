/* The GS's local memory layout (GS User's Manual 8.1): where each pixel of a buffer lives in the 4 MB, for every
   storage format. Each format arranges pixels in pages of 32 blocks of 256 bytes; a buffer is a row of pages
   `width_64` 64-pixel units wide (half as many pages for the 8- and 4-bit formats, whose pages are 128 wide) from
   the block `base_block`. Addresses are in the format's units: words (32 and 24 bits), halfwords (16), bytes (8)
   or nibbles (4). The renderer's shaders look the offsets up in gs_swizzle_tables (port/gs/native/). */
#ifndef PORT_GS_SWIZZLE_H
#define PORT_GS_SWIZZLE_H

#include <stdint.h>

/* The storage formats (PSM) */
enum {
    GS_PSMCT32 = 0x00,
    GS_PSMCT24 = 0x01,
    GS_PSMCT16 = 0x02,
    GS_PSMCT16S = 0x0A,
    GS_PSMT8 = 0x13,
    GS_PSMT4 = 0x14,
    GS_PSMT8H = 0x1B,
    GS_PSMT4HL = 0x24,
    GS_PSMT4HH = 0x2C,
    GS_PSMZ32 = 0x30,
    GS_PSMZ24 = 0x31,
    GS_PSMZ16 = 0x32,
    GS_PSMZ16S = 0x3A
};

#define GS_VRAM_BYTES (4u * 1024u * 1024u)
#define GS_BLOCK_BYTES 256u
#define GS_PAGE_BLOCKS 32u

/* The arrangements: formats that share one store their pixels at the same places (24 bits in a 32-bit word,
   8H and 4HL/4HH in a word's high bits). */
typedef enum {
    GS_LAYOUT_32,
    GS_LAYOUT_Z32,
    GS_LAYOUT_16,
    GS_LAYOUT_16S,
    GS_LAYOUT_Z16,
    GS_LAYOUT_Z16S,
    GS_LAYOUT_8,
    GS_LAYOUT_4,
    GS_LAYOUT_COUNT
} GsLayout;

typedef struct {
    uint32_t page_width, page_height; /* pixels */
    uint32_t units_per_block;         /* 64 words, 128 halfwords, 256 bytes or 512 nibbles */
    uint32_t table_offset;            /* the layout's first entry in gs_swizzle_tables */
} GsLayoutInfo;

/* The layout a storage format uses; GS_LAYOUT_COUNT for a format the GS does not have. */
GsLayout gs_layout_of(uint32_t psm);
const GsLayoutInfo *gs_layout_info(GsLayout layout);

/* Every layout's offsets within a page, row by row (page_width * page_height entries each, at table_offset), in
   the layout's units. */
#define GS_SWIZZLE_TABLE_ENTRIES (2u * 64 * 32 + 4u * 64 * 64 + 128 * 64 + 128 * 128)
extern const uint32_t *gs_swizzle_tables(void);

/* The address of pixel (x, y) of a buffer, in the layout's units, wrapped to the 4 MB. */
uint32_t gs_swizzle_address(GsLayout layout, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y);

#endif
