// The native renderer's shared shader code: GS local memory (binding 0, 4 MB as words), the layout tables
// (binding 1: 8 layouts' page width, height, units per block and table offset, then the tables, gs_swizzle.c)
// and the CLUT (binding 2: 512 halfwords, one a word).

layout(std430, binding = 0) buffer Vram { uint vram[]; };
layout(std430, binding = 1) readonly buffer Tables { uint tables[]; };
layout(std430, binding = 2) buffer Clut { uint clut[]; };

#define VRAM_WORDS (1024u * 1024u)
#define LAYOUT_INFO_WORDS 32u

const uint PSMCT32 = 0x00u, PSMCT24 = 0x01u, PSMCT16 = 0x02u, PSMCT16S = 0x0Au, PSMT8 = 0x13u, PSMT4 = 0x14u,
           PSMT8H = 0x1Bu, PSMT4HL = 0x24u, PSMT4HH = 0x2Cu, PSMZ32 = 0x30u, PSMZ24 = 0x31u, PSMZ16 = 0x32u,
           PSMZ16S = 0x3Au;
const uint L32 = 0u, LZ32 = 1u, L16 = 2u, L16S = 3u, LZ16 = 4u, LZ16S = 5u, L8 = 6u, L4 = 7u;

uint bits(uint v, uint lo, uint n) {
    return (v >> lo) & ((1u << n) - 1u);
}

uint layout_of(uint psm) {
    switch (psm) {
    case PSMZ32: case PSMZ24: return LZ32;
    case PSMCT16: return L16;
    case PSMCT16S: return L16S;
    case PSMZ16: return LZ16;
    case PSMZ16S: return LZ16S;
    case PSMT8: return L8;
    case PSMT4: return L4;
    default: return L32; // CT32, CT24, T8H, T4HL, T4HH
    }
}

// The address of (x, y) in a buffer, in the layout's units (gs_swizzle_address).
uint swizzle(uint layout_id, uint base_block, uint width_64, uint x, uint y) {
    uint page_w = tables[layout_id * 4u], page_h = tables[layout_id * 4u + 1u];
    uint upb = tables[layout_id * 4u + 2u], offset = tables[layout_id * 4u + 3u];
    uint across = page_w == 128u ? width_64 >> 1 : width_64;
    uint page = (y / page_h) * across + x / page_w;
    uint in_page = tables[LAYOUT_INFO_WORDS + offset + (y % page_h) * page_w + x % page_w];
    uint units = (4u * 1024u * 1024u / 256u) * upb;

    return (base_block * upb + page * 32u * upb + in_page) & (units - 1u);
}

uint bits_of(uint psm) {
    switch (layout_of(psm)) {
    case L16: case L16S: case LZ16: case LZ16S: return 16u;
    case L8: return 8u;
    case L4: return 4u;
    default: return 32u;
    }
}

// A pixel's raw value: the 32-, 24-, 16-, 8- or 4-bit field, by format.
uint read_pixel(uint psm, uint base_block, uint width_64, uint x, uint y) {
    uint a = swizzle(layout_of(psm), base_block, width_64, x, y);
    switch (bits_of(psm)) {
    case 16u: return bits(vram[a >> 1], (a & 1u) * 16u, 16u);
    case 8u: return bits(vram[a >> 2], (a & 3u) * 8u, 8u);
    case 4u: return bits(vram[a >> 3], (a & 7u) * 4u, 4u);
    }
    uint w = vram[a];
    switch (psm) {
    case PSMCT24: case PSMZ24: return w & 0xFFFFFFu;
    case PSMT8H: return w >> 24;
    case PSMT4HL: return (w >> 24) & 0xFu;
    case PSMT4HH: return w >> 28;
    }
    return w;
}

// Writes the bits of `value` that `keep` (in the pixel's own field) does not mask off.
void write_bits(uint word, uint shift, uint field_mask, uint value) {
    atomicAnd(vram[word], ~(field_mask << shift));
    atomicOr(vram[word], (value & field_mask) << shift);
}

void write_pixel(uint psm, uint base_block, uint width_64, uint x, uint y, uint value, uint write_mask) {
    uint a = swizzle(layout_of(psm), base_block, width_64, x, y);
    switch (bits_of(psm)) {
    case 16u: write_bits(a >> 1, (a & 1u) * 16u, 0xFFFFu & write_mask, value); return;
    case 8u: write_bits(a >> 2, (a & 3u) * 8u, 0xFFu & write_mask, value); return;
    case 4u: write_bits(a >> 3, (a & 7u) * 4u, 0xFu & write_mask, value); return;
    }
    switch (psm) {
    case PSMCT24: case PSMZ24: write_bits(a, 0u, 0xFFFFFFu & write_mask, value); return;
    case PSMT8H: write_bits(a, 24u, 0xFFu & write_mask, value); return;
    case PSMT4HL: write_bits(a, 24u, 0xFu & write_mask, value); return;
    case PSMT4HH: write_bits(a, 28u, 0xFu & write_mask, value); return;
    }
    if (write_mask == 0xFFFFFFFFu) {
        vram[a] = value;
    } else {
        write_bits(a, 0u, write_mask, value);
    }
}

// 16-bit colour to RGBA (alpha from TEXA when it is a texture; 0x80 for bit 15 otherwise).
uvec4 unpack16(uint c, uint ta0, uint ta1, bool aem) {
    uvec4 o = uvec4((c & 0x1Fu) << 3, ((c >> 5) & 0x1Fu) << 3, ((c >> 10) & 0x1Fu) << 3, 0u);
    if ((c & 0x8000u) != 0u) {
        o.a = ta1;
    } else {
        o.a = (aem && (c & 0x7FFFu) == 0u) ? 0u : ta0;
    }
    return o;
}

uvec4 unpack32(uint c) {
    return uvec4(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, c >> 24);
}

uint pack32(uvec4 c) {
    return (c.r & 0xFFu) | (c.g & 0xFFu) << 8 | (c.b & 0xFFu) << 16 | (c.a & 0xFFu) << 24;
}

uint pack16(uvec4 c) {
    return ((c.r >> 3) & 0x1Fu) | ((c.g >> 3) & 0x1Fu) << 5 | ((c.b >> 3) & 0x1Fu) << 10 | ((c.a >> 7) & 1u) << 15;
}
