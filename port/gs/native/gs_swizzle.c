/* The GS's local memory layout (gs_swizzle.h). Each layout's page is built from two arrangements, written as which
   bit of the pixel's coordinates goes to which bit of the offset: the blocks in a page, and the pixels in a block
   (a block is 4 columns of 2 or 4 rows; the 8- and 4-bit formats swap halves of alternate rows within a column). */
#include <stddef.h>

#include "gs_swizzle.h"

static const GsLayoutInfo layouts[GS_LAYOUT_COUNT] = {
    [GS_LAYOUT_32] = {64, 32, 64, 0},
    [GS_LAYOUT_Z32] = {64, 32, 64, 64 * 32},
    [GS_LAYOUT_16] = {64, 64, 128, 2 * 64 * 32},
    [GS_LAYOUT_16S] = {64, 64, 128, 2 * 64 * 32 + 64 * 64},
    [GS_LAYOUT_Z16] = {64, 64, 128, 2 * 64 * 32 + 2 * 64 * 64},
    [GS_LAYOUT_Z16S] = {64, 64, 128, 2 * 64 * 32 + 3 * 64 * 64},
    [GS_LAYOUT_8] = {128, 64, 256, 2 * 64 * 32 + 4 * 64 * 64},
    [GS_LAYOUT_4] = {128, 128, 512, 2 * 64 * 32 + 4 * 64 * 64 + 128 * 64},
};

static uint32_t bit(uint32_t value, int n) {
    return (value >> n) & 1u;
}

/* The block in its page, from the block's column bx and row by in the page. */
static uint32_t block_of(GsLayout layout, uint32_t bx, uint32_t by) {
    /* 8 blocks across and 4 down (32-bit and 8-bit), or 4 across and 8 down (16-bit and 4-bit) */
    uint32_t wide = bit(bx, 0) | bit(by, 0) << 1 | bit(bx, 1) << 2 | bit(by, 1) << 3 | bit(bx, 2) << 4;
    uint32_t tall = bit(by, 0) | bit(bx, 0) << 1 | bit(by, 1) << 2 | bit(bx, 1) << 3 | bit(by, 2) << 4;
    uint32_t tall_s = bit(by, 0) | bit(bx, 0) << 1 | bit(by, 2) << 2 | bit(by, 1) << 3 | bit(bx, 1) << 4;

    switch (layout) {
    case GS_LAYOUT_32:
    case GS_LAYOUT_8:
        return wide;
    case GS_LAYOUT_Z32:
        return wide ^ 0x18;
    case GS_LAYOUT_16:
    case GS_LAYOUT_4:
        return tall;
    case GS_LAYOUT_Z16:
        return tall ^ 0x18;
    case GS_LAYOUT_16S:
        return tall_s;
    case GS_LAYOUT_Z16S:
        return tall_s ^ 0x18;
    case GS_LAYOUT_COUNT:
        break;
    }
    return 0;
}

/* The pixel in its block, from its x and y in the block. */
static uint32_t pixel_of(GsLayout layout, uint32_t x, uint32_t y) {
    switch (layout) {
    case GS_LAYOUT_32:
    case GS_LAYOUT_Z32: /* 8x8: columns of 8x2, 16 words */
        return (y >> 1) * 16 + (bit(x, 0) | bit(y, 0) << 1 | bit(x, 1) << 2 | bit(x, 2) << 3);
    case GS_LAYOUT_16:
    case GS_LAYOUT_16S:
    case GS_LAYOUT_Z16:
    case GS_LAYOUT_Z16S: /* 16x8: columns of 16x2, 32 halfwords */
        return (y >> 1) * 32 + (bit(x, 3) | bit(x, 0) << 1 | bit(y, 0) << 2 | bit(x, 1) << 3 | bit(x, 2) << 4);
    case GS_LAYOUT_8: { /* 16x16: columns of 16x4, 64 bytes */
        uint32_t column = y >> 2;

        return column * 64 + (bit(y, 1) | bit(x, 3) << 1 | bit(x, 0) << 2 | bit(y, 0) << 3 | bit(x, 1) << 4 |
                              (bit(x, 2) ^ bit(y, 1) ^ (column & 1)) << 5);
    }
    case GS_LAYOUT_4: { /* 32x16: columns of 32x4, 128 nibbles */
        uint32_t column = y >> 2;

        return column * 128 + (bit(y, 1) | bit(x, 3) << 1 | bit(x, 4) << 2 | bit(x, 0) << 3 | bit(y, 0) << 4 |
                               bit(x, 1) << 5 | (bit(x, 2) ^ bit(y, 1) ^ (column & 1)) << 6);
    }
    case GS_LAYOUT_COUNT:
        break;
    }
    return 0;
}

static const uint32_t block_width[GS_LAYOUT_COUNT] = {8, 8, 16, 16, 16, 16, 16, 32};
static const uint32_t block_height[GS_LAYOUT_COUNT] = {8, 8, 8, 8, 8, 8, 16, 16};

static uint32_t tables[GS_SWIZZLE_TABLE_ENTRIES];
static int built;

const uint32_t *gs_swizzle_tables(void) {
    if (!built) {
        for (int l = 0; l < GS_LAYOUT_COUNT; l++) {
            const GsLayoutInfo *info = &layouts[l];
            uint32_t bw = block_width[l], bh = block_height[l];

            for (uint32_t y = 0; y < info->page_height; y++) {
                for (uint32_t x = 0; x < info->page_width; x++) {
                    tables[info->table_offset + y * info->page_width + x] =
                        block_of((GsLayout)l, x / bw, y / bh) * info->units_per_block +
                        pixel_of((GsLayout)l, x % bw, y % bh);
                }
            }
        }
        built = 1;
    }
    return tables;
}

GsLayout gs_layout_of(uint32_t psm) {
    switch (psm) {
    case GS_PSMCT32:
    case GS_PSMCT24:
    case GS_PSMT8H:
    case GS_PSMT4HL:
    case GS_PSMT4HH:
        return GS_LAYOUT_32;
    case GS_PSMZ32:
    case GS_PSMZ24:
        return GS_LAYOUT_Z32;
    case GS_PSMCT16:
        return GS_LAYOUT_16;
    case GS_PSMCT16S:
        return GS_LAYOUT_16S;
    case GS_PSMZ16:
        return GS_LAYOUT_Z16;
    case GS_PSMZ16S:
        return GS_LAYOUT_Z16S;
    case GS_PSMT8:
        return GS_LAYOUT_8;
    case GS_PSMT4:
        return GS_LAYOUT_4;
    default:
        return GS_LAYOUT_COUNT;
    }
}

const GsLayoutInfo *gs_layout_info(GsLayout layout) {
    return layout < GS_LAYOUT_COUNT ? &layouts[layout] : NULL;
}

uint32_t gs_swizzle_address(GsLayout layout, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y) {
    const GsLayoutInfo *info = &layouts[layout];
    uint32_t pages_across = info->page_width == 128 ? width_64 >> 1 : width_64;
    uint32_t page = (y / info->page_height) * pages_across + x / info->page_width;
    uint32_t in_page = gs_swizzle_tables()[info->table_offset + (y % info->page_height) * info->page_width +
                                           x % info->page_width];
    uint32_t vram_units = GS_VRAM_BYTES / GS_BLOCK_BYTES * info->units_per_block;

    return (base_block * info->units_per_block + page * GS_PAGE_BLOCKS * info->units_per_block + in_page) &
           (vram_units - 1);
}
