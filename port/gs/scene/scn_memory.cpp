// The scene renderer's CPU copy of the GS's memory (scn_memory.h). The arithmetic is the native renderer's shaders'
// (port/gs/native/shaders/common.glsl, upload.comp, clut.comp, raster.comp's texel), done on the CPU.
#include "scn_memory.h"

#include <algorithm>
#include <cstring>

extern "C" {
#include "gs_swizzle.h"
}

namespace scn {
namespace {

uint32_t field(uint64_t v, int lo, int bits) {
    return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1));
}

// The bits of the format's own field in its layout's unit (24-bit formats: the word's low 24)
uint32_t storage_bits(uint32_t psm) {
    switch (gs_layout_of(psm)) {
    case GS_LAYOUT_16:
    case GS_LAYOUT_16S:
    case GS_LAYOUT_Z16:
    case GS_LAYOUT_Z16S: return 16;
    case GS_LAYOUT_8: return 8;
    case GS_LAYOUT_4: return 4;
    default: return 32;
    }
}

uint32_t unpack16(uint32_t c, uint32_t ta0, uint32_t ta1, bool aem) {
    uint32_t r = (c & 0x1Fu) << 3, g = ((c >> 5) & 0x1Fu) << 3, b = ((c >> 10) & 0x1Fu) << 3, a;

    if (c & 0x8000u) {
        a = ta1;
    } else {
        a = aem && (c & 0x7FFFu) == 0 ? 0 : ta0;
    }
    return r | g << 8 | b << 16 | a << 24;
}

} // namespace

uint32_t bits_per_pixel(uint32_t psm) {
    switch (psm) {
    case GS_PSMCT32:
    case GS_PSMZ32: return 32;
    case GS_PSMCT24:
    case GS_PSMZ24: return 24;
    case GS_PSMCT16:
    case GS_PSMCT16S:
    case GS_PSMZ16:
    case GS_PSMZ16S: return 16;
    case GS_PSMT8:
    case GS_PSMT8H: return 8;
    case GS_PSMT4:
    case GS_PSMT4HL:
    case GS_PSMT4HH: return 4;
    default: return 0;
    }
}

bool is_palette(uint32_t psm) {
    return psm == GS_PSMT8 || psm == GS_PSMT4 || psm == GS_PSMT8H || psm == GS_PSMT4HL || psm == GS_PSMT4HH;
}

TextureFormat texture_format(uint64_t tex0, uint64_t texa) {
    TextureFormat f;

    f.tbp = field(tex0, 0, 14);
    f.tbw = field(tex0, 14, 6);
    f.psm = field(tex0, 20, 6);
    f.width = 1u << std::min(field(tex0, 26, 4), 10u);
    f.height = 1u << std::min(field(tex0, 30, 4), 10u);
    f.cpsm = field(tex0, 51, 4);
    f.csa = field(tex0, 56, 5);
    f.ta0 = field(texa, 0, 8);
    f.aem = field(texa, 15, 1) != 0;
    f.ta1 = field(texa, 32, 8);
    if (!is_palette(f.psm)) {
        f.cpsm = f.csa = 0;
    }
    return f;
}

Memory::Memory() : bytes_(GS_VRAM_BYTES, 0), clut_(512, 0) {}

bool Memory::restore(std::span<const uint8_t> bytes, std::span<const uint16_t> clut) {
    if (bytes.size() != bytes_.size() || clut.size() != clut_.size()) {
        return false;
    }
    std::copy(bytes.begin(), bytes.end(), bytes_.begin());
    std::copy(clut.begin(), clut.end(), clut_.begin());
    return true;
}

uint32_t Memory::read(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y) const {
    GsLayout layout = gs_layout_of(psm);

    if (layout == GS_LAYOUT_COUNT) {
        return 0;
    }
    uint32_t a = gs_swizzle_address(layout, base_block, width_64, x & 2047u, y & 2047u);
    switch (storage_bits(psm)) {
    case 16: {
        uint16_t v;
        std::memcpy(&v, &bytes_[a * 2u], 2);
        return v;
    }
    case 8: return bytes_[a];
    case 4: return (bytes_[a >> 1] >> ((a & 1u) * 4u)) & 0xFu;
    default: break;
    }
    uint32_t w;
    std::memcpy(&w, &bytes_[a * 4u], 4);
    switch (psm) {
    case GS_PSMCT24:
    case GS_PSMZ24: return w & 0xFFFFFFu;
    case GS_PSMT8H: return w >> 24;
    case GS_PSMT4HL: return (w >> 24) & 0xFu;
    case GS_PSMT4HH: return w >> 28;
    default: return w;
    }
}

void Memory::write(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y, uint32_t value) {
    GsLayout layout = gs_layout_of(psm);

    if (layout == GS_LAYOUT_COUNT) {
        return;
    }
    write_at(psm, gs_swizzle_address(layout, base_block, width_64, x & 2047u, y & 2047u), value);
}

void Memory::write_at(uint32_t psm, uint32_t a, uint32_t value) {
    switch (storage_bits(psm)) {
    case 16: {
        auto v = static_cast<uint16_t>(value);
        std::memcpy(&bytes_[a * 2u], &v, 2);
        return;
    }
    case 8: bytes_[a] = static_cast<uint8_t>(value); return;
    case 4: {
        uint8_t &b = bytes_[a >> 1];
        uint32_t shift = (a & 1u) * 4u;
        b = static_cast<uint8_t>((b & ~(0xFu << shift)) | ((value & 0xFu) << shift));
        return;
    }
    default: break;
    }
    uint32_t w;
    std::memcpy(&w, &bytes_[a * 4u], 4);
    switch (psm) {
    case GS_PSMCT24:
    case GS_PSMZ24: w = (w & 0xFF000000u) | (value & 0xFFFFFFu); break;
    case GS_PSMT8H: w = (w & 0x00FFFFFFu) | (value & 0xFFu) << 24; break;
    case GS_PSMT4HL: w = (w & 0xF0FFFFFFu) | (value & 0xFu) << 24; break;
    case GS_PSMT4HH: w = (w & 0x0FFFFFFFu) | (value & 0xFu) << 28; break;
    default: w = value; break;
    }
    std::memcpy(&bytes_[a * 4u], &w, 4);
}

uint32_t Memory::upload_bytes(uint64_t bitbltbuf, uint64_t trxreg) {
    uint64_t pixels = static_cast<uint64_t>(field(trxreg, 0, 12)) * field(trxreg, 32, 12);

    return static_cast<uint32_t>(pixels * bits_per_pixel(field(bitbltbuf, 56, 6)) / 8);
}

void Memory::upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, std::span<const uint8_t> data,
                    std::vector<uint32_t> &whole, std::vector<uint32_t> &part) {
    uint32_t dbp = field(bitbltbuf, 32, 14), dbw = field(bitbltbuf, 48, 6), psm = field(bitbltbuf, 56, 6);
    uint32_t dsax = field(trxpos, 32, 11), dsay = field(trxpos, 48, 11);
    uint32_t rrw = field(trxreg, 0, 12), rrh = field(trxreg, 32, 12);
    uint32_t bpp = bits_per_pixel(psm);
    GsLayout layout = gs_layout_of(psm);

    if (rrw == 0 || rrh == 0 || bpp == 0 || layout == GS_LAYOUT_COUNT) {
        return;
    }
    const GsLayoutInfo *info = gs_layout_info(layout);
    // pixels a block holds, and how many this transfer wrote in each
    uint32_t per_block = info->units_per_block;
    std::vector<uint16_t> &counts = upload_counts_;
    std::vector<uint32_t> touched;
    uint64_t total_bits = static_cast<uint64_t>(data.size()) * 8;
    uint32_t last_block = 0xFFFFFFFFu;

    counts.resize(block_count);
    // gs_swizzle_address's arithmetic, a row at a time (page and block sizes are powers of two), with the format's
    // store chosen once
    const uint32_t *table = gs_swizzle_tables() + info->table_offset;
    uint32_t pw = info->page_width, ph = info->page_height, upb = info->units_per_block;
    uint32_t pw_shift = pw == 128 ? 7 : 6, block_shift = upb == 64 ? 6 : upb == 128 ? 7 : upb == 256 ? 8 : 9;
    uint32_t across = pw == 128 ? dbw >> 1 : dbw;
    uint32_t units_mask = GS_VRAM_BYTES / GS_BLOCK_BYTES * upb - 1;
    uint64_t pixels = std::min<uint64_t>(static_cast<uint64_t>(rrw) * rrh, total_bits / bpp);
    auto rows = [&](auto read_value, auto store) {
        uint64_t n = 0;
        for (uint32_t y = 0; y < rrh && n < pixels; y++) {
            uint32_t py = (dsay + y) & 2047u;
            uint32_t row_base = dbp * upb + (py / ph) * across * GS_PAGE_BLOCKS * upb;
            const uint32_t *trow = table + (py % ph) * pw;
            for (uint32_t x = 0; x < rrw && n < pixels; x++, n++) {
                uint32_t px = (dsax + x) & 2047u;
                uint32_t a = (row_base + ((px >> pw_shift) << 5) * upb + trow[px & (pw - 1)]) & units_mask;
                store(a, read_value(n));
                uint32_t block = a >> block_shift;
                if (block != last_block) {
                    if (counts[block] == 0) {
                        touched.push_back(block);
                    }
                    last_block = block;
                }
                counts[block]++;
            }
        }
    };
    uint8_t *mem = bytes_.data();
    const uint8_t *src = data.data();
    switch (psm) {
    case GS_PSMCT32:
    case GS_PSMZ32:
        rows([&](uint64_t n) { uint32_t v; std::memcpy(&v, src + n * 4, 4); return v; },
             [&](uint32_t a, uint32_t v) { std::memcpy(mem + a * 4u, &v, 4); });
        break;
    case GS_PSMCT16:
    case GS_PSMCT16S:
    case GS_PSMZ16:
    case GS_PSMZ16S:
        rows([&](uint64_t n) { uint16_t v; std::memcpy(&v, src + n * 2, 2); return static_cast<uint32_t>(v); },
             [&](uint32_t a, uint32_t v) { auto h = static_cast<uint16_t>(v); std::memcpy(mem + a * 2u, &h, 2); });
        break;
    case GS_PSMT8:
        rows([&](uint64_t n) { return static_cast<uint32_t>(src[n]); },
             [&](uint32_t a, uint32_t v) { mem[a] = static_cast<uint8_t>(v); });
        break;
    case GS_PSMT4:
        rows([&](uint64_t n) { return static_cast<uint32_t>((src[n >> 1] >> ((n & 1u) * 4u)) & 0xFu); },
             [&](uint32_t a, uint32_t v) {
                 uint8_t &b = mem[a >> 1];
                 uint32_t shift = (a & 1u) * 4u;
                 b = static_cast<uint8_t>((b & ~(0xFu << shift)) | (v << shift));
             });
        break;
    default: // 24 bits, 8H, 4HL, 4HH: packed at their size, stored in a word's bits
        rows(
            [&](uint64_t n) {
                uint64_t bit = n * bpp;
                if (bpp == 4) {
                    return static_cast<uint32_t>((src[bit >> 3] >> (bit & 4u)) & 0xFu);
                }
                uint32_t v = 0;
                for (uint32_t i = 0; i < bpp; i += 8) {
                    v |= static_cast<uint32_t>(src[(bit >> 3) + i / 8]) << i;
                }
                return v;
            },
            [&](uint32_t a, uint32_t v) { write_at(psm, a, v); });
        break;
    }
    std::sort(touched.begin(), touched.end());
    for (uint32_t block : touched) {
        (counts[block] >= per_block ? whole : part).push_back(block);
        counts[block] = 0;
    }
}

void Memory::load_clut(uint64_t tex0, uint64_t texclut, std::span<const uint8_t> palette) {
    uint32_t psm = field(tex0, 20, 6), cbp = field(tex0, 37, 14), cpsm = field(tex0, 51, 4);
    uint32_t csm = field(tex0, 55, 1), csa = field(tex0, 56, 5);
    uint32_t entries = psm == GS_PSMT8 || psm == GS_PSMT8H ? 256 : 16;

    for (uint32_t i = 0; i < entries; i++) {
        uint32_t x, y, width = 1;

        if (csm == 0) {
            x = (i & 7u) | ((i & 0x10u) >> 1);
            y = ((i >> 3) & 1u) | ((i >> 5) << 1);
        } else {
            width = field(texclut, 0, 6);
            x = field(texclut, 6, 6) * 16u + i;
            y = field(texclut, 12, 10);
        }
        if (cpsm == GS_PSMCT32 || cpsm == GS_PSMCT24) {
            uint32_t c, e = (csa * 16u + i) & 0xFFu;
            if (!csm && (palette.size() == 1024 || (palette.size() == 64 && entries == 16))) {
                const uint32_t pitch = palette.size() == 1024 ? 16 : 8;
                std::memcpy(&c, palette.data() + (y * pitch + x) * 4, 4);
            } else {
                c = read(GS_PSMCT32, cbp, width, x, y);
            }
            clut_[e] = static_cast<uint16_t>(c);
            clut_[e + 256] = static_cast<uint16_t>(c >> 16);
        } else {
            clut_[(csa * 16u + i) & 0x1FFu] = static_cast<uint16_t>(read(cpsm, cbp, width, x, y));
        }
    }
}

void Memory::decode(const TextureFormat &f, std::vector<uint32_t> &out) const {
    out.resize(static_cast<size_t>(f.width) * f.height);
    for (uint32_t v = 0; v < f.height; v++) {
        uint32_t *row = &out[static_cast<size_t>(v) * f.width];

        for (uint32_t u = 0; u < f.width; u++) {
            uint32_t raw = read(f.psm, f.tbp, f.tbw, u, v);

            switch (f.psm) {
            case GS_PSMCT32:
            case GS_PSMZ32: row[u] = raw; break;
            case GS_PSMCT24:
            case GS_PSMZ24: row[u] = raw | (f.aem && raw == 0 ? 0u : f.ta0) << 24; break;
            case GS_PSMCT16:
            case GS_PSMCT16S:
            case GS_PSMZ16:
            case GS_PSMZ16S: row[u] = unpack16(raw, f.ta0, f.ta1, f.aem); break;
            default:
                if (f.cpsm == GS_PSMCT32 || f.cpsm == GS_PSMCT24) {
                    uint32_t e = (raw + f.csa * 16u) & 0xFFu;
                    row[u] = clut_[e] | static_cast<uint32_t>(clut_[e + 256]) << 16;
                } else {
                    row[u] = unpack16(clut_[(raw + f.csa * 16u) & 0x1FFu], f.ta0, f.ta1, f.aem);
                }
                break;
            }
        }
    }
}

std::span<const uint8_t> Memory::block(uint32_t index) const {
    return std::span<const uint8_t>(bytes_).subspan(static_cast<size_t>(index % block_count) * GS_BLOCK_BYTES,
                                                    GS_BLOCK_BYTES);
}

void rect_blocks(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                 std::vector<uint32_t> &out) {
    const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));

    if (info == nullptr || x1 < x0 || y1 < y0) {
        return;
    }
    // (as gs_swizzle_address counts pages: an 8- or 4-bit buffer one unit wide has none across, every row the same)
    uint32_t across = info->page_width == 128 ? width_64 / 2 : width_64;
    // the pages, in order (a rectangle wider than the buffer runs into the next rows' pages: sorted, once each)
    uint32_t pages[2048];
    size_t n = 0;
    bool in_order = true;
    for (uint32_t py = y0 / info->page_height; py <= y1 / info->page_height; py++) {
        for (uint32_t px = x0 / info->page_width; px <= x1 / info->page_width && n < 2048; px++) {
            uint32_t page = py * across + px;
            in_order &= n == 0 || page > pages[n - 1];
            pages[n++] = page;
        }
    }
    if (!in_order) {
        std::sort(pages, pages + n);
        n = static_cast<size_t>(std::unique(pages, pages + n) - pages);
    }
    size_t first = out.size();
    bool wrapped = false;
    for (size_t i = 0; i < n; i++) {
        uint32_t page_block = base_block + pages[i] * GS_PAGE_BLOCKS;
        wrapped |= page_block + GS_PAGE_BLOCKS > block_count;
        for (uint32_t b = 0; b < GS_PAGE_BLOCKS; b++) {
            out.push_back((page_block + b) % block_count);
        }
    }
    if (wrapped) {
        std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end());
        out.erase(std::unique(out.begin() + static_cast<std::ptrdiff_t>(first), out.end()), out.end());
    }
}

PixelRect blocks_rect(const SurfaceDesc &buffer, std::span<const uint32_t> blocks) {
    const uint32_t width = buffer.width, height = buffer.height, width_64 = buffer.width_64;
    const uint32_t base_block = buffer.base;
    const GsLayoutInfo *info = gs_layout_info(gs_layout_of(buffer.psm));
    const PixelRect whole{0, 0, width, height};

    if (info == nullptr || width == 0 || height == 0) {
        return PixelRect{};
    }
    uint32_t across = info->page_width == 128 ? width_64 / 2 : width_64;
    if (across == 0) {
        return whole;
    }
    uint32_t x0 = width, y0 = height, x1 = 0, y1 = 0; // (x1, y1 past the end)
    for (uint32_t b : blocks) {
        uint32_t page = ((b % block_count) + block_count - base_block % block_count) % block_count / GS_PAGE_BLOCKS;
        uint32_t px = page % across * info->page_width, py = page / across * info->page_height;
        if (px >= width || py >= height) {
            continue;
        }
        x0 = std::min(x0, px);
        y0 = std::min(y0, py);
        x1 = std::max(x1, std::min(px + info->page_width, width));
        y1 = std::max(y1, std::min(py + info->page_height, height));
    }
    if (x1 <= x0 || y1 <= y0) {
        return PixelRect{};
    }
    return PixelRect{x0, y0, x1 - x0, y1 - y0};
}

} // namespace scn
