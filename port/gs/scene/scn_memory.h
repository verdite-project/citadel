// The scene renderer's copy of the GS's 4 MB on the CPU (docs/SCENE_RENDERER.md): image transfers written into it in
// the GS's layout (port/gs/native/gs_swizzle.h), the CLUT loaded from it as the GS loads its own, and textures read out
// of it as RGBA8. What it holds is the newest content of a block only where scn::Blocks says so.
//
// One thread: the game's.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "gs_front.h"

namespace scn {

inline constexpr uint32_t block_count = 16384; // 256 bytes each

// The GS's storage formats' bits a pixel (24 for CT24 and Z24, which take a word), 0 for none
uint32_t bits_per_pixel(uint32_t psm);
// The formats that index a CLUT
bool is_palette(uint32_t psm);

// TEX0's fields the decode reads
struct TextureFormat {
    uint32_t tbp = 0, tbw = 0, psm = 0;
    uint32_t width = 1, height = 1; // texels: 1 << TW, 1 << TH (TW and TH at most 10)
    uint32_t cpsm = 0, csa = 0;     // the CLUT's format and its offset (palettes)
    uint32_t ta0 = 0, ta1 = 0x80;   // TEXA's alphas for 24- and 16-bit texels
    bool aem = false;               // TEXA's AEM: a black 16-bit or 24-bit texel is transparent
};
TextureFormat texture_format(uint64_t tex0, uint64_t texa);

class Memory {
public:
    Memory();

    // A whole image transfer (BITBLTBUF, TRXPOS, TRXREG and its rectangle's bytes, packed at the format's size).
    // The blocks it wrote all of are appended to `whole`, those it wrote part of to `part`.
    void upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, std::span<const uint8_t> data,
                std::vector<uint32_t> &whole, std::vector<uint32_t> &part);
    // The bytes a transfer's rectangle takes
    static uint32_t upload_bytes(uint64_t bitbltbuf, uint64_t trxreg);

    // A pixel's raw bits in a format, and a write of them (24-bit formats keep the word's top byte)
    uint32_t read(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y) const;
    void write(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x, uint32_t y, uint32_t value);

    // The CLUT load TEX0 asks for (its CLD decided by the front end), with TEXCLUT for CSM2 (GS User's Manual 3.4.7)
    void load_clut(uint64_t tex0, uint64_t texclut, std::span<const uint8_t> palette = {});
    // The CLUT as the GS keeps it: 512 halfwords (a 32-bit colour's low half at its entry, its high half 256 on)
    std::span<const uint16_t> clut() const { return clut_; }

    // The texture as RGBA8 (R in the low byte), width * height texels, row by row
    void decode(const TextureFormat &f, std::vector<uint32_t> &out) const;

    // A block's 256 bytes (to copy to the GPU's copy)
    std::span<const uint8_t> block(uint32_t index) const;
    // The whole 4 MB
    std::span<const uint8_t> bytes() const { return bytes_; }

    // A save state's (port/include/port/savestate.h): the 4 MB and the CLUT put back whole (sizes as bytes() and
    // clut() give them; false, and nothing changed, for others)
    bool restore(std::span<const uint8_t> bytes, std::span<const uint16_t> clut);

private:
    // a pixel's raw bits written at its address (in its layout's units)
    void write_at(uint32_t psm, uint32_t address, uint32_t value);

    std::vector<uint8_t> bytes_;
    std::vector<uint16_t> upload_counts_; // (upload's: pixels written in each block, zero between calls)
    std::vector<uint16_t> clut_;
};

// A rectangle of a buffer in the GS's pixels (the drawer scales it)
struct PixelRect {
    uint32_t x = 0, y = 0, width = 0, height = 0;
};

// A surface: an image a frame or depth buffer is drawn into, at the renderer's scale
struct SurfaceDesc {
    uint32_t base = 0, width_64 = 0, psm = 0; // the GS buffer it is (FRAME's FBP * 32 or ZBUF's ZBP * 32, FBW, PSM)
    uint32_t width = 0, height = 0;           // GS pixels (width_64 * 64; rows, a whole number of pages)
    bool depth = false;                       // a depth image (the Z formats)
};

// The pixels of a buffer that the blocks lie in, by whole pages: the smallest rectangle holding them (empty when none
// is inside the buffer; the whole buffer when its pages cannot be told apart)
PixelRect blocks_rect(const SurfaceDesc &buffer, std::span<const uint32_t> blocks);

// The blocks a buffer's rectangle (x0..x1, y0..y1 inclusive, pixels) lies in, by whole pages, appended as a sorted
// list without repeats
void rect_blocks(uint32_t psm, uint32_t base_block, uint32_t width_64, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                 std::vector<uint32_t> &out);

} // namespace scn
