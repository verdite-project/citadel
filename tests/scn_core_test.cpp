// The scene renderer's CPU side (port/gs/scene: scn_memory, scn_blocks, scn_blend, scn_build), without a GPU.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "scn_blend.h"
#include "scn_blocks.h"
#include "scn_build.h"
#include "scn_memory.h"

extern "C" {
#include "gs_swizzle.h"
}

using namespace scn;

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static uint64_t bitbltbuf(uint32_t dbp, uint32_t dbw, uint32_t psm) {
    return static_cast<uint64_t>(dbp) << 32 | static_cast<uint64_t>(dbw) << 48 | static_cast<uint64_t>(psm) << 56;
}
static uint64_t trxpos(uint32_t x, uint32_t y) {
    return static_cast<uint64_t>(x) << 32 | static_cast<uint64_t>(y) << 48;
}
static uint64_t trxreg(uint32_t w, uint32_t h) {
    return static_cast<uint64_t>(w) | static_cast<uint64_t>(h) << 32;
}

// A transfer's pixels read back as written, in every format; whole and part blocks as counted by hand
static void test_upload() {
    static const uint32_t formats[] = {GS_PSMCT32, GS_PSMCT24, GS_PSMCT16, GS_PSMCT16S, GS_PSMT8, GS_PSMT4,
                                       GS_PSMT8H,  GS_PSMT4HL, GS_PSMT4HH, GS_PSMZ32,   GS_PSMZ16S};
    std::mt19937 rng(7);

    for (uint32_t psm : formats) {
        for (int round = 0; round < 20; round++) {
            Memory mem;
            uint32_t bpp = bits_per_pixel(psm), dbw = 2 + rng() % 4 * 2, w = 1 + rng() % 70, h = 1 + rng() % 40;
            uint32_t x = rng() % 64, y = rng() % 64, dbp = rng() % 512 * 32;
            std::vector<uint8_t> data((static_cast<size_t>(w) * h * bpp + 7) / 8);
            for (uint8_t &b : data) {
                b = static_cast<uint8_t>(rng());
            }
            std::vector<uint32_t> whole, part;
            mem.upload(bitbltbuf(dbp, dbw, psm), trxpos(x, y), trxreg(w, h), data, whole, part);
            // every pixel reads back
            std::vector<uint32_t> per_block(block_count, 0);
            const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));
            for (uint32_t n = 0; n < w * h; n++) {
                uint64_t bit = static_cast<uint64_t>(n) * bpp;
                uint32_t v = 0;
                for (uint32_t i = 0; i < bpp; i++) {
                    v |= ((data[(bit + i) >> 3] >> ((bit + i) & 7)) & 1u) << i;
                }
                uint32_t px = x + n % w, py = y + n / w;
                CHECK(mem.read(psm, dbp, dbw, px, py) == v);
                per_block[gs_swizzle_address(gs_layout_of(psm), dbp, dbw, px, py) / info->units_per_block]++;
            }
            for (uint32_t b = 0; b < block_count; b++) {
                bool in_whole = std::find(whole.begin(), whole.end(), b) != whole.end();
                bool in_part = std::find(part.begin(), part.end(), b) != part.end();
                CHECK(in_whole == (per_block[b] == info->units_per_block));
                CHECK(in_part == (per_block[b] != 0 && per_block[b] < info->units_per_block));
            }
            CHECK(std::is_sorted(whole.begin(), whole.end()) && std::is_sorted(part.begin(), part.end()));
        }
    }
}

// A palette texture decoded through a CLUT loaded as the GS loads it (CSM1, 32-bit colours)
static void test_decode() {
    Memory mem;
    std::vector<uint32_t> whole, part;
    // the CLUT: 256 colours at block 1000 as a 16x16 CT32 buffer, entry i where CSM1 puts it
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t x = (i & 7u) | ((i & 0x10u) >> 1), y = ((i >> 3) & 1u) | ((i >> 5) << 1);
        mem.write(GS_PSMCT32, 1000, 1, x, y, 0x80000000u | i * 0x010203u);
    }
    // a 16x16 T8 texture at block 2000, texel (u, v) index u + 16 v
    std::vector<uint8_t> texels(256);
    for (uint32_t i = 0; i < 256; i++) {
        texels[i] = static_cast<uint8_t>(i);
    }
    mem.upload(bitbltbuf(2000, 2, GS_PSMT8), trxpos(0, 0), trxreg(16, 16), texels, whole, part);
    uint64_t tex0 = 2000ull | 2ull << 14 | static_cast<uint64_t>(GS_PSMT8) << 20 | 4ull << 26 | 4ull << 30 |
                    1000ull << 37;
    mem.load_clut(tex0, 0);
    TextureFormat f = texture_format(tex0, 0);
    std::vector<uint32_t> rgba;
    mem.decode(f, rgba);
    CHECK(rgba.size() == 256);
    for (uint32_t i = 0; i < 256; i++) {
        CHECK(rgba[i] == (0x80000000u | i * 0x010203u));
    }
    // a 16-bit texture: alpha from TEXA by bit 15, AEM makes black transparent
    std::vector<uint8_t> h16 = {0x1F, 0x80, 0x00, 0x00, 0xE0, 0x03, 0x00, 0x80};
    mem.upload(bitbltbuf(3000, 1, GS_PSMCT16), trxpos(0, 0), trxreg(4, 1), h16, whole, part);
    uint64_t t16 = 3000ull | 1ull << 14 | static_cast<uint64_t>(GS_PSMCT16) << 20 | 2ull << 26;
    uint64_t texa = 0x10ull | 1ull << 15 | 0x70ull << 32;
    mem.decode(texture_format(t16, texa), rgba);
    CHECK(rgba[0] == (0xF8u | 0x70u << 24)); // red, bit 15: TA1
    CHECK(rgba[1] == 0u);                    // black, AEM: transparent
    CHECK(rgba[2] == (0xF800u | 0x10u << 24)); // green, TA0
    CHECK(rgba[3] == (0x70u << 24));          // black with bit 15: TA1
}

// rect_blocks: sorted, no repeats, and every pixel's block in it
static void test_rect_blocks() {
    std::mt19937 rng(3);
    static const uint32_t formats[] = {GS_PSMCT32, GS_PSMCT16S, GS_PSMT8, GS_PSMT4, GS_PSMZ16S};
    for (uint32_t psm : formats) {
        for (int round = 0; round < 50; round++) {
            uint32_t base = rng() % block_count, w64 = 1 + rng() % 10;
            uint32_t x0 = rng() % 700, y0 = rng() % 500, x1 = x0 + rng() % 400, y1 = y0 + rng() % 300;
            std::vector<uint32_t> blocks;
            rect_blocks(psm, base, w64, x0, y0, x1, y1, blocks);
            CHECK(std::is_sorted(blocks.begin(), blocks.end()));
            CHECK(std::adjacent_find(blocks.begin(), blocks.end()) == blocks.end());
            const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));
            for (uint32_t y = y0; y <= y1; y += 7) {
                for (uint32_t x = x0; x <= x1; x += 5) {
                    uint32_t b = gs_swizzle_address(gs_layout_of(psm), base, w64, x, y) / info->units_per_block;
                    CHECK(std::binary_search(blocks.begin(), blocks.end(), b));
                }
            }
        }
    }
}

static void test_blocks() {
    Blocks books;
    Holder s0 = surface_holder(0), s1 = surface_holder(1);

    CHECK(books.in_sync(cpu_holder, 5));
    CHECK(!books.in_sync(gpu_holder, 5));
    CHECK(books.source(5) == cpu_holder);
    // a surface writes: only it in sync
    books.wrote(s0, 5);
    CHECK(books.in_sync(s0, 5) && !books.in_sync(cpu_holder, 5));
    CHECK(books.writer(5) == s0 && books.source(5) == s0);
    // spilled to the GPU's copy: both in sync, and its next write bumps the version again
    books.copied(gpu_holder, 5);
    CHECK(books.in_sync(gpu_holder, 5) && books.in_sync(s0, 5));
    CHECK(books.writer(5) == Blocks::none_holder);
    uint64_t before = books.changes();
    books.wrote(s0, 5);
    CHECK(!books.in_sync(gpu_holder, 5));
    CHECK(books.changes() != before);
    // a surface writing again what only it holds changes nothing
    before = books.changes();
    books.wrote(s0, 5);
    CHECK(books.changes() == before);
    // the CPU's copy's writes always count (its versions are compared)
    books.wrote(cpu_holder, 6);
    uint32_t v1 = books.newest(std::vector<uint32_t>{6});
    books.wrote(cpu_holder, 6);
    CHECK(books.newest(std::vector<uint32_t>{6}) != v1);
    // forgetting a holder
    books.wrote(s1, 7);
    books.forget(s1);
    CHECK(!books.in_sync(s1, 7));
}

// Each blend chosen does what the GS's formula does, where it says it is exact
static void test_blend() {
    std::mt19937 rng(11);
    for (uint32_t a = 0; a < 3; a++) {
        for (uint32_t b = 0; b < 3; b++) {
            for (uint32_t c = 0; c < 3; c++) {
                for (uint32_t d = 0; d < 3; d++) {
                    uint32_t fix = 0x40;
                    uint64_t alpha = a | b << 2 | c << 4 | d << 6 | static_cast<uint64_t>(fix) << 32;
                    BlendChoice k = choose_blend(alpha);
                    if (!k.exact) {
                        continue; // (C = Ad, or 1 + C: drawn approximately, said so)
                    }
                    for (int i = 0; i < 20; i++) {
                        float cs = static_cast<float>(rng() % 256), cd = static_cast<float>(rng() % 256);
                        float as = static_cast<float>(rng() % 129), ad = static_cast<float>(rng() % 129);
                        float C = (c == 0 ? as : c == 1 ? ad : static_cast<float>(fix)) / 128.0f;
                        auto pick = [&](uint32_t s) { return s == 0 ? cs : s == 1 ? cd : 0.0f; };
                        float gs = (pick(a) - pick(b)) * C + pick(d);
                        gs = std::min(std::max(gs, 0.0f), 255.0f);
                        float kc = k.c == BlendC::fix ? static_cast<float>(fix) / 128.0f : as / 128.0f;
                        float S = k.source == SourceScale::zero  ? 0.0f
                                  : k.source == SourceScale::one ? cs
                                  : k.source == SourceScale::c   ? cs * kc
                                                                 : cs * (1.0f - kc);
                        S = std::min(S, 255.0f);
                        float D = k.dest == DestFactor::zero  ? 0.0f
                                  : k.dest == DestFactor::one ? cd
                                  : k.dest == DestFactor::c   ? cd * std::min(kc, 1.0f)
                                                              : cd * (1.0f - std::min(kc, 1.0f));
                        float gpu = k.op == BlendOp::add        ? S + D
                                    : k.op == BlendOp::subtract ? S - D
                                                                : D - S;
                        gpu = std::min(std::max(gpu, 0.0f), 255.0f);
                        if (std::abs(gpu - gs) > 0.01f) {
                            std::fprintf(stderr, "blend A%u B%u C%u D%u: %f against %f\n", a, b, c, d, gpu, gs);
                            failures++;
                            i = 20;
                        }
                    }
                }
            }
        }
    }
}

// The builder: a texture uploaded and drawn as a sprite into a frame buffer, then shown
static void test_builder() {
    Builder builder(1);
    std::vector<uint8_t> texels(16 * 16 * 4, 0x7F);
    GsUpload u{bitbltbuf(4000, 1, GS_PSMCT32), trxpos(0, 0), trxreg(16, 16), 0, texels.data(), texels.size()};
    builder.upload(u);

    GsPrim p;
    std::memset(&p, 0, sizeof(p));
    p.type = GS_SPRITE;
    p.flags = GS_PRIM_TME | GS_PRIM_FST;
    p.v[0].x = 0;
    p.v[0].y = 0;
    p.v[1].x = 64 << 4;
    p.v[1].y = 32 << 4;
    p.v[1].uv = (16u << 4) | (16u << 4) << 16;
    p.v[1].rgba = 0x80808080u;
    p.ctx.frame = 10ull << 16; // FBP 0, FBW 10, CT32
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    p.ctx.tex0 = 4000ull | 1ull << 14 | 4ull << 26 | 4ull << 30;
    builder.draw(p);
    builder.draw(p); // the same state: the same batch

    uint64_t privileged[30] = {};
    privileged[0] = 2;                                             // PMODE: circuit 2
    privileged[9 * 2] = 10ull << 9;                                // DISPFB2: FBP 0, FBW 10, CT32
    privileged[10 * 2] = 2559ull << 32 | 447ull << 44 | 3ull << 23; // DISPLAY2: 640 x 448 (MAGH 4)
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);
    // the frame buffer: made for the sprite's rows, then remade taller for the display's 448
    CHECK(scene.surfaces_made.size() == 2 && scene.surfaces_made.back().second.height == 448);
    CHECK(scene.surfaces_dropped.size() == 1 && scene.surfaces_dropped[0] == scene.surfaces_made[0].first);
    CHECK(scene.textures.size() == 1 && scene.textures[0].rgba.size() == 256);
    CHECK(scene.draws.size() == 1 && scene.draws[0].vertex_count == 12);
    CHECK(scene.draws[0].source == TextureSource::texture);
    CHECK(scan.width == 640 && scan.height == 448 && scan.c[1].enabled);
    CHECK(scan.c[1].surface == scene.surfaces_made.back().first);

    // the same upload again changes nothing: skipped, and the texture kept
    builder.upload(u);
    builder.draw(p);
    builder.vblank(privileged, scene, scan);
    CHECK(builder.stats().uploads_skipped == 1);
    CHECK(scene.textures.empty());
    // another upload there, then the first again: not skipped
    std::vector<uint8_t> other(16 * 16 * 4, 0x20);
    GsUpload u2 = u;
    u2.data = other.data();
    builder.upload(u2);
    builder.upload(u);
    CHECK(builder.stats().uploads_skipped == 1);
    // the frame read as a texture where it was drawn: a copy of it first
    GsPrim self = p;
    self.ctx.tex0 = 0ull | 10ull << 14 | 10ull << 26 | 9ull << 30;
    builder.draw(self);
    builder.vblank(privileged, scene, scan);
    bool copied = false;
    for (const Step &st : scene.steps) {
        copied |= st.kind == Step::Kind::feedback_copy;
    }
    CHECK(copied);
    CHECK(!scene.draws.empty() && scene.draws.back().source == TextureSource::copy);
}

int main() {
    test_upload();
    test_decode();
    test_rect_blocks();
    test_blocks();
    test_blend();
    test_builder();
    if (failures != 0) {
        std::fprintf(stderr, "scn_core_test: %d failed\n", failures);
        return 1;
    }
    std::printf("scn_core_test: all passed\n");
    return 0;
}
