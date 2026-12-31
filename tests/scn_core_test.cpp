// The scene renderer's CPU side (port/gs/scene: scn_memory, scn_blocks, scn_blend, scn_build, scn_between, scn_budget, scn_pull, scn_repeat), without a
// GPU.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "scn_between.h"
#include "scn_blend.h"
#include "scn_blocks.h"
#include "scn_budget.h"
#include "scn_pull.h"
#include "scn_clear.h"
#include "scn_repeat.h"
#include "scn_turn_lead.h"
#include "scn_build.h"
#include "scn_memory.h"
#include "scn_shadow.h"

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

// The rectangle a block list lies in (blocks_rect): a rectangle's blocks give back that rectangle widened to whole
// pages and cut to the buffer; one block gives its page; none, or blocks outside the buffer, give nothing
static void test_blocks_rect() {
    std::mt19937 rng(5);
    static const uint32_t formats[] = {GS_PSMCT32, GS_PSMCT16S, GS_PSMZ16S, GS_PSMZ32};
    for (uint32_t psm : formats) {
        const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));
        for (int round = 0; round < 50; round++) {
            uint32_t base = rng() % block_count, w64 = 1 + rng() % 10;
            uint32_t width = w64 * 64, height = info->page_height * (1 + rng() % 8);
            uint32_t x0 = rng() % width, y0 = rng() % height;
            uint32_t x1 = std::min(width - 1, x0 + static_cast<uint32_t>(rng() % 200)), y1 = std::min(height - 1, y0 + static_cast<uint32_t>(rng() % 200));
            std::vector<uint32_t> blocks;
            rect_blocks(psm, base, w64, x0, y0, x1, y1, blocks);
            PixelRect r = blocks_rect(SurfaceDesc{base, w64, psm, width, height, false}, blocks);
            uint32_t pw = info->page_width, ph = info->page_height;
            CHECK(r.x == x0 / pw * pw && r.y == y0 / ph * ph);
            CHECK(r.x + r.width == std::min(width, (x1 / pw + 1) * pw));
            CHECK(r.y + r.height == std::min(height, (y1 / ph + 1) * ph));
        }
        PixelRect one = blocks_rect(SurfaceDesc{100, 4, psm, 256, 4 * info->page_height, false},
                                    std::vector<uint32_t>{100 + 32 * 5 + 7});
        CHECK(one.x == info->page_width && one.y == info->page_height && one.width == info->page_width &&
              one.height == info->page_height);
        CHECK(blocks_rect(SurfaceDesc{100, 4, psm, 256, 64, false}, std::vector<uint32_t>{}).width == 0);
        CHECK(blocks_rect(SurfaceDesc{100, 4, psm, 256, info->page_height, false}, std::vector<uint32_t>{100 + 32 * 9}).width ==
              0);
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
    Builder builder(1, 1);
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
    // only the texels it reads copied (0 to 15 across and down) and two more each side, inside the frame
    CHECK(scene.feedback_rects.size() == 1 && scene.feedback_rects[0].x == 0 && scene.feedback_rects[0].width == 18 &&
          scene.feedback_rects[0].height == 18);
}


// The world's triangles VU1 placed on the frame (PortGsRenderer::world_gif): kept in Scene::world_points (a textured
// triangle's S T Q to be turned with it, a sprite's texels not), and only between begin and end_world_points
static void test_builder_world_points() {
    Builder builder(1, 1);
    GsPrim tri;
    std::memset(&tri, 0, sizeof(tri));
    tri.type = GS_TRIANGLE;
    tri.flags = GS_PRIM_TME;
    tri.xyoffset[0] = 1728 << 4;
    tri.xyoffset[1] = 1824 << 4;
    const int corners[3][2] = {{10, 10}, {200, 30}, {90, 150}};
    for (int i = 0; i < 3; i++) {
        tri.v[i].x = corners[i][0] << 4;
        tri.v[i].y = corners[i][1] << 4;
        tri.v[i].q = 1.0f;
        tri.v[i].rgba = 0x80808080u;
    }
    tri.ctx.frame = 10ull << 16;
    tri.ctx.scissor = 639ull << 16 | 447ull << 48;
    tri.ctx.tex0 = 4000ull | 1ull << 14 | 4ull << 26 | 4ull << 30;
    GsPrim sprite = tri;
    sprite.type = GS_SPRITE;
    sprite.flags = GS_PRIM_TME | GS_PRIM_FST;

    builder.draw(tri); // (before: not the world's)
    builder.begin_world_points();
    builder.draw(tri);
    builder.draw(tri);
    builder.draw(sprite);
    builder.end_world_points();
    builder.draw(tri);

    uint64_t privileged[30] = {};
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);
    CHECK(scene.vertices.size() == 3 + 6 + 6 + 3);
    CHECK(scene.world_points.size() == 2);
    if (scene.world_points.size() == 2) {
        const ScreenPoints &a = scene.world_points[0], &b = scene.world_points[1];
        CHECK(a.first_vertex == 3 && a.vertex_count == 6 && a.texture == PointTexture::perspective);
        CHECK(a.offset[0] == 1728.0f && a.offset[1] == 1824.0f);
        CHECK(b.first_vertex == 9 && b.vertex_count == 6 && b.texture == PointTexture::unchanged);
    }
}

// A save state's io over a vector (port/include/port/savestate.h): appends when saving, reads in turn when loading
struct VectorIo {
    PortStateIo io{};
    std::vector<uint8_t> bytes;
    size_t at = 0;
    bool overrun = false;
};

static void vector_bytes(PortStateIo *io, void *data, size_t size) {
    VectorIo *v = reinterpret_cast<VectorIo *>(io);
    if (!io->loading) {
        const uint8_t *from = static_cast<const uint8_t *>(data);
        v->bytes.insert(v->bytes.end(), from, from + size);
        return;
    }
    if (v->bytes.size() - v->at < size) {
        v->overrun = true;
        return;
    }
    std::memcpy(data, v->bytes.data() + v->at, size);
    v->at += size;
}

// The builder's save state: what only a surface holds spilled first (no state without it), the GPU's copy taken
// for those blocks; loaded into a fresh builder, which saves the same bytes again with no GPU copy at all
static void test_builder_state() {
    Builder builder(1, 1);
    std::vector<uint8_t> texels(size_t(16) * 16 * 4, 0x7F);
    GsUpload u{bitbltbuf(4000, 1, GS_PSMCT32), trxpos(0, 0), trxreg(16, 16), 0, texels.data(), texels.size()};
    builder.upload(u);
    GsPrim p;
    std::memset(&p, 0, sizeof(p));
    p.type = GS_SPRITE;
    p.flags = GS_PRIM_TME | GS_PRIM_FST;
    p.v[1].x = 64 << 4;
    p.v[1].y = 32 << 4;
    p.v[1].uv = (16u << 4) | (16u << 4) << 16;
    p.ctx.frame = 10ull << 16;
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    p.ctx.tex0 = 4000ull | 1ull << 14 | 4ull << 26 | 4ull << 30;
    builder.draw(p);
    // a transfer under way, its first half in
    std::vector<uint8_t> half(size_t(8) * 16 * 4, 0x33);
    builder.upload(GsUpload{bitbltbuf(5000, 1, GS_PSMCT32), trxpos(0, 0), trxreg(16, 16), 0, half.data(), half.size()});

    VectorIo early;
    early.io.bytes = vector_bytes;
    CHECK(!builder.state(&early.io, {})); // (the sprite's blocks only its surface holds)

    Scene spill;
    builder.spill_for_state(spill);
    // (the vblank's work so far, the sprite's draw, then the spill)
    CHECK(!spill.steps.empty() && spill.steps.back().kind == Step::Kind::spill && spill.draws.size() == 1);
    std::vector<uint8_t> gpu_copy(GS_VRAM_BYTES, 0xAB); // (the drawer's read-back: the sprite's pixels)
    VectorIo saved;
    saved.io.bytes = vector_bytes;
    CHECK(builder.state(&saved.io, gpu_copy));
    CHECK(saved.bytes.size() > GS_VRAM_BYTES);
    CHECK(saved.bytes[0] == 0xAB);                         // block 0: the frame's, from the GPU's copy
    CHECK(saved.bytes[size_t(4000) * 256] == 0x7F);        // the texture's, from the CPU's copy
    CHECK(saved.bytes[size_t(100) * 256] == 0);            // untouched

    Builder loaded(1, 1);
    VectorIo in;
    in.io.bytes = vector_bytes;
    in.io.loading = 1;
    in.bytes = saved.bytes;
    CHECK(loaded.state(&in.io, {}) && !in.overrun && in.at == saved.bytes.size());
    VectorIo again;
    again.io.bytes = vector_bytes;
    CHECK(loaded.state(&again.io, {}));
    CHECK(again.bytes == saved.bytes);
    // the transfer goes on where it was: its second half completes it
    loaded.upload(GsUpload{bitbltbuf(5000, 1, GS_PSMCT32), trxpos(0, 0), trxreg(16, 16), uint32_t(half.size()),
                           half.data(), half.size()});
    CHECK(loaded.stats().uploads_done == 1);
}

// A texture decoded on the GPU (its blocks drawn into by a surface, read in another format) decoded once while its
// blocks stand, again once the surface draws there again
static void test_gpu_texture_reused() {
    Builder builder(1, 1);
    GsPrim fill;
    std::memset(&fill, 0, sizeof(fill));
    fill.type = GS_SPRITE;
    fill.v[1].x = 64 << 4;
    fill.v[1].y = 64 << 4;
    fill.v[1].rgba = 0x80402010u;
    fill.ctx.frame = 125ull | 1ull << 16; // FBP 125 (block 4000), FBW 1, CT32
    fill.ctx.scissor = 63ull << 16 | 63ull << 48;
    builder.draw(fill);

    GsPrim p;
    std::memset(&p, 0, sizeof(p));
    p.type = GS_SPRITE;
    p.flags = GS_PRIM_TME | GS_PRIM_FST;
    p.v[1].x = 16 << 4;
    p.v[1].y = 16 << 4;
    p.v[1].uv = (16u << 4) | (16u << 4) << 16;
    p.v[1].rgba = 0x80808080u;
    p.ctx.frame = 10ull << 16; // FBP 0, FBW 10, CT32
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    p.ctx.tex0 = 4000ull | 1ull << 14 | 2ull << 20 | 4ull << 26 | 4ull << 30; // CT16 16 x 16 over the CT32 surface
    auto decodes = [](const Scene &scene) {
        return std::count_if(scene.steps.begin(), scene.steps.end(),
                             [](const Step &st) { return st.kind == Step::Kind::texture_decode; });
    };
    uint64_t privileged[30] = {};
    Scene scene;
    Scanout scan;

    builder.draw(p);
    p.v[0].x = 32 << 4; // (another place: not the same draw)
    p.v[1].x = 48 << 4;
    builder.draw(p);
    builder.vblank(privileged, scene, scan);
    CHECK(decodes(scene) == 1);

    builder.draw(fill);
    builder.draw(p);
    builder.draw(fill); // the surface writes the blocks again: decoded again
    builder.draw(p);
    builder.vblank(privileged, scene, scan);
    CHECK(decodes(scene) == 2);
    // repeated (CLAMP 0): its edges wrap, so all of it decoded
    CHECK(scene.textures.back().decoded.width == 16 && scene.textures.back().decoded.height == 16);

    // clamped: only the texels read (0 to 7 across, 0 to 15 down) and two more each side, in the texture; a draw
    // reading more decodes again
    GsPrim c = p;
    c.ctx.clamp = 1u | 1u << 2;
    c.v[1].uv = (8u << 4) | (16u << 4) << 16;
    builder.draw(fill);
    builder.draw(c);
    GsPrim wider = c;
    wider.v[0].x = 32 << 4;
    wider.v[1].x = 48 << 4;
    wider.v[1].uv = (12u << 4) | (16u << 4) << 16;
    builder.draw(wider);
    builder.vblank(privileged, scene, scan);
    CHECK(decodes(scene) == 2);
    CHECK(scene.textures.size() == 2 && scene.textures[0].decoded.x == 0 && scene.textures[0].decoded.width == 10 &&
          scene.textures[0].decoded.height == 16 && scene.textures[1].decoded.width == 14);
}



// ---- Pictures between (scn_between) ----------------------------------------------------------------
// 4x4 matrices as the scene keeps them: column after column, m[column * 4 + row]
struct M4 {
    float m[16] = {};
};

static M4 mul(const M4 &a, const M4 &b) {
    M4 out;
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) {
                sum += a.m[k * 4 + r] * b.m[c * 4 + k];
            }
            out.m[c * 4 + r] = sum;
        }
    }
    return out;
}

static M4 identity() {
    M4 out;
    for (size_t i = 0; i < 16; i += 5) {
        out.m[i] = 1.0f;
    }
    return out;
}

struct Xyz {
    float x, y, z;
};

// a turn about the vertical axis, then a move
static M4 place(float angle, Xyz to) {
    M4 out = identity();
    out.m[0] = std::cos(angle);
    out.m[2] = -std::sin(angle);
    out.m[8] = std::sin(angle);
    out.m[10] = std::cos(angle);
    out.m[12] = to.x;
    out.m[13] = to.y;
    out.m[14] = to.z;
    return out;
}

// object to clip space (a perspective looking down +z, w = z) and to the GS's screen (2048 + 320 x / w, ...)
static MeshMatrices seen_from(float camera_turn, const M4 &object) {
    M4 projection;
    projection.m[0] = 1.0f;
    projection.m[5] = 1.0f;
    projection.m[10] = 1.02f;
    projection.m[11] = 1.0f;
    projection.m[14] = -2.0f;
    M4 viewport = identity();
    viewport.m[0] = 320.0f;
    viewport.m[5] = 224.0f;
    viewport.m[12] = 2048.0f;
    viewport.m[13] = 2048.0f;
    M4 clip = mul(projection, mul(place(camera_turn, {0.0f, 0.0f, 0.0f}), object));
    M4 screen = mul(viewport, clip);
    MeshMatrices out{};
    std::memcpy(out.clip, clip.m, sizeof(out.clip));
    std::memcpy(out.screen, screen.m, sizeof(out.screen));
    return out;
}

static bool near(const float a[16], const float b[16]) {
    for (int i = 0; i < 16; i++) {
        if (std::fabs(a[i] - b[i]) > 1e-4f * (1.0f + std::fabs(b[i]))) {
            return false;
        }
    }
    return true;
}

// A batch of a scene: its four matrices (the first as given, the others the same) and its instance
static void add_batch(Scene &scene, std::vector<MeshInstance> &instances, uint64_t shape, const MeshMatrices &m) {
    MeshInstance i;
    i.shape = shape;
    i.matrices = static_cast<uint32_t>(scene.mesh_matrices.size());
    i.used = 1;
    for (int k = 0; k < 4; k++) {
        scene.mesh_matrices.push_back(m);
    }
    instances.push_back(i);
}

static void test_between() {
    // t of the way, element by element
    {
        float a[16], b[16], out[16];
        for (int i = 0; i < 16; i++) {
            a[i] = static_cast<float>(i);
            b[i] = static_cast<float>(i * 3);
        }
        matrix_between(a, b, 0.0f, out);
        CHECK(near(out, a));
        matrix_between(a, b, 1.0f, out);
        CHECK(near(out, b));
        matrix_between(a, b, 0.5f, out);
        CHECK(out[5] == 10.0f);
    }
    // the turn and the move that make a cut
    {
        M4 object = place(0.3f, {1.0f, 0.5f, 20.0f});
        MeshMatrices a = seen_from(0.0f, object);
        CHECK(!is_cut(a, a));
        CHECK(!is_cut(a, seen_from(0.1f, object)));       // a fast turn of the camera
        CHECK(!is_cut(a, seen_from(-0.7f, object)));
        CHECK(is_cut(a, seen_from(1.0f, object)));        // a jump
        CHECK(!is_cut(a, seen_from(0.0f, place(0.3f, {1.5f, 0.5f, 20.0f})))); // a step aside: 24 pixels
        CHECK(is_cut(a, seen_from(0.0f, place(0.3f, {-19.5f, 0.5f, 20.0f})))); // ... and across the screen: 328
        // far off to the side and near the eye, the origin's screen place is no measure
        MeshMatrices side = seen_from(0.0f, place(0.0f, {30.0f, 0.0f, 0.5f}));
        CHECK(!is_cut(side, seen_from(0.0f, place(0.0f, {30.0f, 0.0f, 0.4f}))));
        MeshMatrices none{};
        CHECK(is_cut(none, a)); // no inverse
    }
    // each batch found in the frame before by its shape, the nearest of several; moved half way
    {
        Scene frame;
        FrameMeshes before;
        const M4 left = place(0.0f, {-4.0f, 0.0f, 30.0f}), right = place(0.0f, {4.0f, 0.0f, 30.0f});
        const M4 spinner = place(0.0f, {0.0f, 2.0f, 25.0f}), spun = place(2.0f, {0.0f, 2.0f, 25.0f});
        Scene before_scene;
        add_batch(before_scene, before.instances, 7, seen_from(0.0f, right));
        add_batch(before_scene, before.instances, 7, seen_from(0.0f, left));
        add_batch(before_scene, before.instances, 9, seen_from(0.0f, spinner));
        before.matrices = before_scene.mesh_matrices;
        // the frame: the camera turned 0.1; the pillars, the spinner spun, a lamp come into view
        add_batch(frame, frame.mesh_instances, 7, seen_from(0.1f, left));
        add_batch(frame, frame.mesh_instances, 7, seen_from(0.1f, right));
        add_batch(frame, frame.mesh_instances, 9, seen_from(0.1f, spun));
        add_batch(frame, frame.mesh_instances, 11, seen_from(0.1f, spinner));
        BetweenCount count;
        std::vector<MeshMatrices> moved = matrices_between(before, frame, 0.5f, count);
        CHECK(count.moved == 2 && count.cut == 1 && count.unpaired == 1);
        CHECK(moved.size() == frame.mesh_matrices.size());
        float half[16];
        matrix_between(seen_from(0.0f, left).clip, seen_from(0.1f, left).clip, 0.5f, half);
        CHECK(near(moved[0].clip, half));
        matrix_between(seen_from(0.0f, right).screen, seen_from(0.1f, right).screen, 0.5f, half);
        CHECK(near(moved[4].screen, half));
        CHECK(near(moved[8].clip, frame.mesh_matrices[8].clip));   // the cut: where the frame has it
        CHECK(near(moved[12].clip, frame.mesh_matrices[12].clip)); // the lamp
        // the matrices the batch does not use are left as they are
        CHECK(near(moved[1].clip, frame.mesh_matrices[1].clip));
    }
    // one shape drawn three times down a corridor (area 10's pillars, 2026-12-09), the camera walking on: a pillar near
    // the eye comes into view as the farthest goes out of it. Each found again, the new one in none of the others'
    // places; taken in drawing order, the new one took the nearest's, that one the middle's, and the middle one was
    // moved half way to the farthest, 1,100 away: gone from its place for the picture between
    {
        Scene frame;
        FrameMeshes before;
        Scene before_scene;
        const M4 near_pillar = place(0.0f, {-150.0f, 30.0f, 235.0f}), mid = place(0.0f, {-240.0f, 50.0f, 793.0f}),
                 far = place(0.0f, {-140.0f, 30.0f, 1707.0f}), gone = place(0.0f, {-310.0f, 60.0f, 2792.0f});
        const M4 step = place(0.0f, {0.0f, 0.0f, -15.0f}); // (the camera 15 on: everything 15 nearer)
        add_batch(before_scene, before.instances, 13, seen_from(0.0f, mid));
        add_batch(before_scene, before.instances, 13, seen_from(0.0f, far));
        add_batch(before_scene, before.instances, 13, seen_from(0.0f, gone));
        before.matrices = before_scene.mesh_matrices;
        add_batch(frame, frame.mesh_instances, 13, seen_from(0.0f, mul(step, near_pillar)));
        add_batch(frame, frame.mesh_instances, 13, seen_from(0.0f, mul(step, mid)));
        add_batch(frame, frame.mesh_instances, 13, seen_from(0.0f, mul(step, far)));
        BetweenCount count;
        std::vector<MeshMatrices> moved = matrices_between(before, frame, 0.5f, count);
        CHECK(count.moved == 2 && count.cut == 1 && count.unpaired == 0);
        float half[16];
        CHECK(near(moved[0].clip, frame.mesh_matrices[0].clip)); // the new one: where the frame has it
        matrix_between(seen_from(0.0f, mid).clip, frame.mesh_matrices[4].clip, 0.5f, half);
        CHECK(near(moved[4].clip, half));
        matrix_between(seen_from(0.0f, far).clip, frame.mesh_matrices[8].clip, 0.5f, half);
        CHECK(near(moved[8].clip, half));
        // the distance from the eye says the new one is not the one gone, though both are in view
        CHECK(is_cut(seen_from(0.0f, gone), seen_from(0.0f, mul(step, near_pillar))));
        CHECK(!is_cut(seen_from(0.0f, far), seen_from(0.3f, mul(step, far)))); // a turn leaves the distance
    }
    // a batch's shape: its places and matrix indices, not its colours or texture coordinates
    {
        PortGsMeshVertex v[3] = {{1.0f, 2.0f, 3.0f, 0, 0.1f, 0.2f, 1.0f, 0xFF00FF00u, 0},
                                 {4.0f, 5.0f, 6.0f, 2, 0.3f, 0.4f, 1.0f, 0xFF00FF00u, 0},
                                 {7.0f, 8.0f, 9.0f, 0, 0.5f, 0.6f, 1.0f, 0xFF00FF00u, 0}};
        MeshInstance a = mesh_instance(v, 40);
        CHECK(a.matrices == 40 && a.used == 5);
        v[0].rgba = 0x12345678u;
        v[1].s = 0.9f;
        CHECK(mesh_instance(v, 0).shape == a.shape);
        v[2].matrix = 1;
        CHECK(mesh_instance(v, 0).shape != a.shape);
        v[2].matrix = 0;
        v[2].z = 9.5f;
        CHECK(mesh_instance(v, 0).shape != a.shape);
    }
}

// Mesh triangles wholly off the picture: left out at 30 (the GS draws nothing of them); with pictures between every one
// kept, drawn in them only (a turn of instant mouse look can bring in any), placed by its matrices and clipped by the
// GPU (mesh_clipped_bit: its strip's place wraps that far off)
static void test_off_picture() {
    // three triangles, as the strip's vertices put them: in the picture, 100 pixels off its right, 500 off it
    const int32_t at[3] = {100, 640 + 100, 640 + 500};
    PortGsMeshVertex v[9] = {};
    for (int i = 0; i < 9; i++) {
        v[i].x = static_cast<float>(i); // (the shape: any)
        v[i].flags = PORT_GS_MESH_DRAWN;
    }
    PortGsMesh mesh{};
    mesh.vertices = v;
    mesh.count = 9;
    for (int k = 0; k < 4; k++) {
        for (int i = 0; i < 16; i += 5) {
            mesh.screen[k][i] = 1.0f;
            mesh.clip[k][i] = 1.0f;
        }
    }
    mesh.clip_test = 1;
    uint64_t privileged[30] = {};
    privileged[0] = 2;
    privileged[9 * 2] = 10ull << 9;
    privileged[10 * 2] = 2559ull << 32 | 447ull << 44 | 3ull << 23;
    for (int between = 0; between < 2; between++) {
        Builder builder(1, 1);
        builder.set_pictures_between(between != 0);
        builder.begin_mesh(mesh, 1000);
        for (int tri = 0; tri < 3; tri++) {
            GsPrim p;
            std::memset(&p, 0, sizeof(p));
            p.type = GS_TRIANGLE;
            p.flags = GS_PRIM_IIP;
            p.ctx.frame = 10ull << 16;
            p.ctx.scissor = 639ull << 16 | 447ull << 48;
            for (int c = 0; c < 3; c++) {
                p.v[c].x = (at[tri] + 10 * c) << 4;
                p.v[c].y = (50 + 20 * (c == 2)) << 4;
                p.v[c].serial = 1000u + static_cast<uint32_t>(tri * 3 + c);
            }
            builder.draw(p);
        }
        builder.end_mesh();
        Scene scene;
        Scanout scan;
        builder.vblank(privileged, scene, scan);
        uint32_t always = 0, between_only = 0;
        for (const Draw &d : scene.draws) {
            (d.shown == Shown::between_only ? between_only : always) += d.vertex_count;
        }
        uint32_t gpu_clipped = 0;
        for (const Draw &d : scene.draws) {
            for (uint32_t i = 0; i < d.vertex_count; i++) {
                uint32_t index;
                std::memcpy(&index, &scene.vertices[d.first_vertex + i].fog, 4);
                gpu_clipped += (index & mesh_clipped_bit) != 0 && d.shown == Shown::between_only && d.clipped;
            }
        }
        CHECK(always == 3);
        CHECK(between_only == (between != 0 ? 6u : 0u));
        CHECK(gpu_clipped == between_only);
        CHECK(builder.stats().mesh_prims_off_picture == (between != 0 ? 2u : 0u));
    }
}

// The pictures' costs (scn_budget.h): a high percentile of the last few, when a picture is ready, the GPU's queue
static void test_budget() {
    {
        RecentTimes r(5);
        CHECK(r.high_s() == 5);
        for (int i = 0; i < 9; i++) {
            r.add(1);
        }
        r.add(10);
        CHECK(r.high_s() == 1); // (one in ten is past the 90th percentile)
        r.add(10);
        CHECK(r.high_s() == 10);
        for (int i = 0; i < 40; i++) {
            r.add(2);
        }
        CHECK(r.high_s() == 2 && r.count() == RecentTimes::kept);
        r.add(-1); // (not a time)
        CHECK(r.count() == RecentTimes::kept);
    }
    {
        PictureBudget b;
        for (int i = 0; i < 40; i++) {
            b.made(PictureKind::between, 0.001, 0.003);
        }
        CHECK(std::fabs(b.cpu_s(PictureKind::between) - 0.0011) < 1e-9);
        CHECK(std::fabs(b.gpu_s(PictureKind::between) - 0.0033) < 1e-9);
        CHECK(b.measured(PictureKind::frame) == 0);
        // begun its cost before it is shown; done after the GPU's work queued before it
        CHECK(std::fabs(b.begin_at_s(PictureKind::between, 1.0) - (1.0 - 0.0044 - PictureBudget::slack_s)) < 1e-9);
        CHECK(std::fabs(b.done_s(PictureKind::between, 1.0, 0) - 1.0044) < 1e-9);
        CHECK(std::fabs(b.done_s(PictureKind::between, 1.0, 1.010) - 1.0133) < 1e-9);
    }
    {
        GpuQueueTime q;
        CHECK(q.free_s() == 0);
        q.submitted(1, 1.0, 0.004);
        q.submitted(2, 1.001, 0.004);
        CHECK(std::fabs(q.free_s() - 1.008) < 1e-9 && q.in_flight() == 2);
        q.done(1, 1.003);
        CHECK(std::fabs(q.free_s() - 1.008) < 1e-9 && q.in_flight() == 1);
        q.done(2, 1.006);
        CHECK(q.free_s() == 0 && q.in_flight() == 0);
    }
}

// Pictures between by pull (scn_pull.h, Holyland's pcr_pull_test): made unless its moment has passed or the next
// moment offered is no later than it would be ready; over moments coming faster than the GPU draws, as many made as it
// draws, none for a moment already gone
static void test_pull() {
    CHECK(pull_choice(10.0, 10.010, 10.005, 0) == PullChoice::make);
    CHECK(pull_choice(10.0, 10.010, 10.005, 10.014) == PullChoice::make);
    CHECK(pull_choice(10.0, 10.004, 10.010, 0) == PullChoice::make); // (late rather than not at all)
    CHECK(pull_choice(10.0, 10.004, 10.010, 10.008) == PullChoice::later_nearer);
    CHECK(pull_choice(10.0, 10.004, 10.010, 10.012) == PullChoice::make);
    CHECK(pull_choice(10.0, 9.999, 10.001, 0) == PullChoice::passed);
    CHECK(pull_choice(10.0, 10.0, 10.001, 10.004) == PullChoice::passed);
    CHECK(pull_choice(10.0, 10.004, 10.010, 10.004) == PullChoice::make);
    CHECK(pull_choice(10.0, 10.004, 10.010, 9.0) == PullChoice::make);

    const double step = 1.0 / 240.0, cost = 0.010;
    double gpu_free = 0;
    int made = 0, passed = 0, nearer = 0;
    for (int i = 0; i < 240; i++) {
        const double shown = 0.050 + i * step, next = shown + step;
        const double now = gpu_free;
        switch (pull_choice(now, shown, now + cost, i + 1 < 240 ? next : 0)) {
        case PullChoice::make:
            CHECK(now < shown);
            gpu_free = now + cost;
            made++;
            break;
        case PullChoice::passed: passed++; break;
        case PullChoice::later_nearer: nearer++; break;
        }
    }
    CHECK(made >= 95 && made <= 105);
    CHECK(made + passed + nearer == 240);
}

// The game first (scn_pull.h): a renderer behind gives way, and pictures between rest where half of them do
static void test_gives_way() {
    CHECK(!gives_way(0));
    CHECK(!gives_way(1)); // (the vblank sent ahead of its time)
    CHECK(gives_way(2));

    const double vblank = 1.0 / 30.0; // (every second one shows no new frame)
    BetweenRest rest;
    double now = 100.0;
    for (int i = 0; i < 300; i++, now += vblank) { // one in five left out: tried on
        rest.vblank(now, i % 5 == 0);
        CHECK(!rest.resting(now));
    }
    // all of them left out: rests once judged, then longer each time, never past the most
    double tried = 0, rested = 0, longest = 0;
    for (int i = 0; i < 120 * 30; i++, now += vblank) {
        if (rest.resting(now)) {
            rested += vblank;
            continue;
        }
        double before = now;
        rest.vblank(now, true);
        tried += vblank;
        if (rest.resting(now)) {
            double until = now;
            while (rest.resting(until)) {
                until += 0.01;
            }
            longest = std::max(longest, until - before);
        }
    }
    CHECK(tried < 10.0 && rested > 110.0);
    CHECK(longest > 15.9 && longest < 16.1);
    // well again: tried on after the last rest, and a rest much later is a short one
    for (int i = 0; i < 40 * 30; i++, now += vblank) {
        rest.vblank(now, false);
    }
    CHECK(!rest.resting(now));
    for (int i = 0; !rest.resting(now) && i < 5 * 30; i++, now += vblank) {
        rest.vblank(now, true);
    }
    CHECK(rest.resting(now) && !rest.resting(now + 1.05));
}

// Whole-screen clears (scn_clear.h): told from anything that leaves some of what was there
static void test_clears() {
    Draw clear;
    clear.colour = 1;
    clear.depth = 2;
    clear.constants.flags = DRAW_SCREEN_CLEAR;
    clear.constants.target_size[0] = 640;
    clear.constants.target_size[1] = 448;
    clear.pipeline.depth_test = clear.pipeline.depth_write = true;
    clear.pipeline.depth_compare = 1;
    clear.scissor[2] = 639;
    clear.scissor[3] = 447;
    Draw depth_only = clear, inset = clear, other = clear, blended = clear, tested = clear;
    depth_only.pipeline.colour_mask = 0;
    inset.scissor[1] = 32;
    inset.scissor[3] = 447 - 32;
    other.colour = 3;
    blended.pipeline.blend.enable = true;
    tested.pipeline.depth_compare = 2;
    CHECK(clears_all(clear) && clears_all(depth_only));
    CHECK(!clears_all(inset) && !clears_all(blended) && !clears_all(tested) && !clears_all(Draw{}));
    CHECK(clears_over(clear, clear) && clears_over(depth_only, clear) && clears_over(depth_only, depth_only));
    CHECK(!clears_over(clear, depth_only)); // (its colour stays)
    CHECK(!clears_over(clear, other) && !clears_over(clear, inset) && !clears_over(inset, clear));

    Scene s;
    auto add = [&s](const Draw &d) {
        s.steps.push_back({Step::Kind::draw, static_cast<uint32_t>(s.draws.size()), no_surface});
        s.draws.push_back(d);
    };
    CHECK(cleared_first(s).empty());
    add(depth_only);
    CHECK(cleared_first(s) == std::vector<uint32_t>{2});
    add(clear);
    CHECK((cleared_first(s) == std::vector<uint32_t>{2, 2, 1}));
    add(Draw{});
    add(other); // (after a draw that may have read it)
    CHECK((cleared_first(s) == std::vector<uint32_t>{2, 2, 1}));
}

// A vblank shown again (scn_repeat.h): only a scene that sends nothing, lets go of no buffer shown and reads out the
// same as the last picture
static void test_repeat() {
    Scanout scan;
    scan.width = 640;
    scan.height = 448;
    scan.pmode = 0x66;
    scan.c[1].enabled = true;
    scan.c[1].surface = 3;
    scan.c[1].dby = 448;
    Scene nothing;
    LastPicture last{true, scan};

    CHECK(shows_again(last, nothing, scan));
    CHECK(!shows_again(LastPicture{}, nothing, scan));

    Scanout other = scan;
    other.c[1].surface = 4; // (the buffers swapped)
    CHECK(!shows_again(last, nothing, other));
    other = scan;
    other.c[1].dby = 0;
    CHECK(!shows_again(last, nothing, other));
    other = scan;
    other.bgcolor = 1;
    CHECK(!shows_again(last, nothing, other));
    other = scan;
    other.width = 0; // (nothing shown)
    CHECK(!shows_again(LastPicture{true, other}, nothing, other));

    Scene drew;
    drew.steps.push_back(Step{});
    CHECK(!shows_again(last, drew, scan));
    Scene made;
    made.surfaces_made.push_back({5, SurfaceDesc{}});
    CHECK(!shows_again(last, made, scan));
    Scene decoded;
    decoded.textures.push_back(TextureMake{});
    CHECK(!shows_again(last, decoded, scan));

    Scene dropped_shown;
    dropped_shown.surfaces_dropped.push_back(3);
    CHECK(!shows_again(last, dropped_shown, scan));
    Scene dropped_other;
    dropped_other.surfaces_dropped.push_back(7);
    dropped_other.textures_dropped.push_back(2);
    CHECK(shows_again(last, dropped_other, scan));
}

// VU floats (scn_build.h's vu_float): exponent 255 is a number on the VU, the host's largest in its place
static void test_vu_float() {
    auto from_bits = [](uint32_t bits) {
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    };
    CHECK(vu_float(1.5f) == 1.5f);
    CHECK(vu_float(-3.0e37f) == -3.0e37f);
    CHECK(vu_float(from_bits(0x7FFFFFFFu)) == std::numeric_limits<float>::max());
    CHECK(vu_float(from_bits(0xFFFFFFFFu)) == -std::numeric_limits<float>::max());
    CHECK(vu_float(from_bits(0x7F800000u)) == std::numeric_limits<float>::max());
    // the game's "no fog" (area 92): start -7.7e37, scale 0x7FFFFFFF, least and most 3.8e37: fog the most, F 255
    float most = 3.82817e37f, start = -7.65635e37f, scale = vu_float(from_bits(0x7FFFFFFFu));
    float fog = std::min(std::max((start - 977.0f) * scale, most), most);
    CHECK(!std::isnan(fog) && fog == most);
}

// The game's shadow parts (scn_shadow.h) as STA draws them: the depth copy, a volume adding and one subtracting, the
// stretch; the volumes placed on the frame by the copy's sprite, the darkening from TEXA and the vertex's alpha
static void test_shadow_watch() {
    GsPrim copy;
    std::memset(&copy, 0, sizeof(copy));
    copy.type = GS_SPRITE;
    copy.flags = GS_PRIM_TME | GS_PRIM_FST | GS_PRIM_ABE;
    copy.v[1].x = 256 << 4;
    copy.v[1].y = 256 << 4;
    copy.v[1].uv = (640u << 4) | (448u << 4) << 16;
    copy.ctx.frame = 366ull | 4ull << 16 | static_cast<uint64_t>(GS_PSMZ16S) << 24; // 11712, as Z16S
    copy.ctx.tex0 = 8960ull | 10ull << 14 | static_cast<uint64_t>(GS_PSMZ16S) << 20;

    GsPrim vol;
    std::memset(&vol, 0, sizeof(vol));
    vol.type = GS_TRIANGLE;
    vol.flags = GS_PRIM_ABE;
    vol.ctx.frame = 350ull | 4ull << 16 | static_cast<uint64_t>(GS_PSMCT16S) << 24; // 11200
    vol.ctx.zbuf = 366ull | 0xAull << 24;
    vol.ctx.test = 0x51001;
    vol.ctx.alpha = 0x80ull << 32 | 0x68;
    const int32_t xs[3] = {10, 20, 10}, ys[3] = {100, 100, 120};
    for (int i = 0; i < 3; i++) {
        vol.v[i].x = xs[i] << 4;
        vol.v[i].y = ys[i] << 4;
        vol.v[i].z = 1800;
    }
    GsPrim back = vol;
    back.ctx.alpha = 0x80ull << 32 | 0xA1;

    GsPrim stretch;
    std::memset(&stretch, 0, sizeof(stretch));
    stretch.type = GS_SPRITE;
    stretch.flags = GS_PRIM_TME | GS_PRIM_FST | GS_PRIM_ABE;
    stretch.v[1].rgba = 0x50000000u;
    stretch.ctx.frame = 140ull | 10ull << 16; // 4480, CT32
    stretch.ctx.tex0 = 11200ull | 4ull << 14 | static_cast<uint64_t>(GS_PSMCT16S) << 20 | 1ull << 34;
    stretch.ctx.alpha = 0x44;
    stretch.texa = 0x80ull << 32;
    stretch.xyoffset[0] = 1728 << 4;
    stretch.xyoffset[1] = 1824 << 4;

    ShadowWatch w;
    CHECK(w.see(stretch) == ShadowWatch::Part::none); // (no volumes yet)
    CHECK(w.see(copy) == ShadowWatch::Part::depth_copy);
    CHECK(w.see(vol) == ShadowWatch::Part::volume);
    CHECK(w.see(back) == ShadowWatch::Part::volume);
    CHECK(w.see(stretch) == ShadowWatch::Part::stretch);
    const ShadowFound &f = w.found();
    CHECK(f.volumes.size() == 6 && f.volumes[0].s == 1.0f && f.volumes[3].s == -1.0f);
    CHECK(f.volumes[1].x == 50.0f && f.volumes[2].y == 210.0f && f.volumes[0].z == 1800.0f); // 2.5 across, 1.75 down
    CHECK(f.depth_base == 8960 && f.depth_width_64 == 10 && f.depth_psm == GS_PSMZ16S);
    CHECK(f.offset[0] == 1728.0f && f.offset[1] == 1824.0f); // (the stretch's XYOFFSET: the frame's)
    CHECK(std::fabs(f.darken - 0.625f) < 1e-6f); // 0x80 * 0x50 >> 7, of 128
    CHECK(f.tint[0] == 0.0f && f.tint[1] == 0.0f && f.tint[2] == 0.0f); // a black vertex: darkened only
    ShadowWatch explicit_watch;
    GsPrim shadow_target = copy;
    shadow_target.xyoffset[0] = 1728 << 4;
    shadow_target.xyoffset[1] = 1824 << 4;
    PortGsShadowPass boundary{PORT_GS_SHADOW_BEGIN, 256, 256, 8960, 10, GS_PSMZ16S, stretch.v[1].rgba};
    explicit_watch.begin(boundary, shadow_target);
    CHECK(explicit_watch.see(copy) == ShadowWatch::Part::none);
    CHECK(explicit_watch.see(vol) == ShadowWatch::Part::volume);
    CHECK(explicit_watch.see(back) == ShadowWatch::Part::volume);
    CHECK(explicit_watch.see(stretch) == ShadowWatch::Part::none);
    boundary.phase = PORT_GS_SHADOW_END;
    CHECK(explicit_watch.end(boundary, stretch));
    const auto &direct = explicit_watch.found();
    CHECK(direct.frame == f.frame && direct.depth_base == f.depth_base && direct.darken == f.darken);
    CHECK(direct.volumes.size() == f.volumes.size());
    if (direct.volumes.size() == f.volumes.size()) {
        CHECK(std::memcmp(direct.volumes.data(), f.volumes.data(), f.volumes.size() * sizeof(Vertex)) == 0);
    }
    CHECK(!explicit_watch.end(boundary, stretch));
    // a coloured vertex (0, 0, 16, 0x32: what the PC's stack once gave), the shadow moved toward it, still the PC's
    CHECK(w.see(copy) == ShadowWatch::Part::depth_copy);
    CHECK(w.see(vol) == ShadowWatch::Part::volume);
    GsPrim blue = stretch;
    blue.v[1].rgba = 0x32100000u;
    CHECK(w.see(blue) == ShadowWatch::Part::stretch);
    CHECK(std::fabs(w.found().darken - 50.0f / 128.0f) < 1e-6f);
    CHECK(w.found().tint[0] == 0.0f && w.found().tint[1] == 0.0f &&
          std::fabs(w.found().tint[2] - 31.0f / 255.0f) < 1e-6f); // 248 * 16 >> 7
    // a mask that darkens the unshadowed too (TA0 not 0) is left to the game
    CHECK(w.see(copy) == ShadowWatch::Part::depth_copy);
    CHECK(w.see(vol) == ShadowWatch::Part::volume);
    GsPrim grey = stretch;
    grey.texa |= 0x40;
    CHECK(w.see(grey) == ShadowWatch::Part::none);

    // A single KAGG triangle extrudes toward negative z. A fractional x must survive the projection.
    PortGsShadow shadow{};
    shadow.count = shadow.bone_count = 1;
    shadow.scale[0] = 256.0f / 640;
    shadow.scale[1] = 256.0f / 448;
    for (int i = 0; i < 4; ++i) {
        shadow.bones[0][i][i] = shadow.clip[i][i] = shadow.screen[i][i] = 1;
    }
    shadow.identity = 342;
    shadow.screen[3][0] = 1728 + 320.125f;
    shadow.screen[3][1] = 1824 + 224.0f;
    shadow.screen[3][2] = 100;
    shadow.screen[0][0] = shadow.screen[1][1] = 100;
    shadow.vertices[1].position[0] = 0.5f;
    shadow.vertices[2].position[1] = 0.5f;
    shadow.extrusion[0] = 0.1f;
    shadow.extrusion[2] = -2; // clipped at -1
    vol.xyoffset[0] = 1728 << 4;
    vol.xyoffset[1] = 1824 << 4;
    CHECK(w.see(copy) == ShadowWatch::Part::depth_copy);
    w.volume(shadow, vol);
    shadow.extrusion[2] = 2; // other facing, contributes nothing
    w.volume(shadow, vol);
    shadow.extrusion[2] = -2;
    shadow.vertices[1].position[0] = 2; // base corner outside
    w.volume(shadow, vol);
    CHECK(w.see(stretch) == ShadowWatch::Part::stretch);
    const auto &native = w.found().volumes;
    // the two turned from the light, one of them with a corner off the picture (the game's own leaves that out), and
    // the one facing it, known by its place alone
    const auto &prisms = w.found().prisms;
    CHECK(native.size() == 48 && prisms.size() == 3);
    if (native.size() == 48 && prisms.size() == 3) {
        CHECK(prisms[0].key[0] == 342 && prisms[0].first == 0 && prisms[1].first == ShadowPrism::faces_light &&
              prisms[2].first == 24);
        CHECK(native[0].s == 0 && native[0].q == 1); // (its sign by its facing)
        CHECK(std::fabs(native[0].x - 320.125f) < 0.001f && native[0].z == 100);
        CHECK(std::fabs(native[1].x - 370.125f) < 0.001f);
        CHECK(native[3].z == 98); // (the far end whole, past the clip plane at 99)
        Scene scene;
        scene.vertices = native;
        ShadowPass pass;
        pass.prisms = {prisms[0], prisms[1]};
        pass.prisms[1].key[3] = 1;
        pass.vertex_count = 24;
        scene.shadows.push_back(pass);
        ShadowHistory history;
        history.capture(scene);
        const auto *was = history.previous(pass.prisms[0]);
        CHECK(was != nullptr && *was == pass.prisms[0].points);
        CHECK(history.previous(pass.prisms[1]) != nullptr); // (one that faced the light, now turned from it)
        pass.prisms[0].key[0]++;
        CHECK(history.previous(pass.prisms[0]) == nullptr);
        scene.shadows.push_back(scene.shadows.front());
        history.capture(scene);
        CHECK(history.previous(scene.shadows.front().prisms[0]) == nullptr); // (placed twice)
    }
}

// The count as scn_shadow_depth.frag, scn_shadow_count.vert and .frag make it at one pixel: each triangle's homogeneous place, its facing in
// the picture its sign, counted where it is behind the frame's Z, taken nearer
static int shadow_count_at(std::span<const Vertex> volumes, double px, double py, float depth_z, float bias, float ref) {
    int sum = 0;
    for (size_t k = 0; k + 3 <= volumes.size(); k += 3) {
        const Vertex *v = &volumes[k];
        double e[3], det = 0, w = 0, z = 0;
        for (int i = 0; i < 3; i++) {
            const Vertex &a = v[(i + 1) % 3], &b = v[(i + 2) % 3];
            // (px, py, 1) as a sum of the corners' (x, y, w): each one's share
            e[i] = px * (double(a.y) * b.q - double(a.q) * b.y) + py * (double(a.q) * b.x - double(a.x) * b.q) +
                   (double(a.x) * b.y - double(a.y) * b.x);
            det += e[i] * v[i].q;
        }
        if (det == 0) {
            continue;
        }
        const double area = double(v[0].x) * (double(v[1].y) * v[2].q - double(v[1].q) * v[2].y) +
                            double(v[0].y) * (double(v[1].q) * v[2].x - double(v[1].x) * v[2].q) +
                            double(v[0].q) * (double(v[1].x) * v[2].y - double(v[1].y) * v[2].x);
        bool in = true;
        for (int i = 0; i < 3; i++) {
            const double share = e[i] / area; // times 1 / w at the pixel
            in = in && share >= 0;
            w += share * v[i].q;
            z += share * v[i].z;
        }
        if (!in || !(w > 0)) {
            continue; // (outside it, or behind the eye there)
        }
        if (z / w < shadow_nearer_z(depth_z, bias, ref)) {
            sum += area > 0 ? 1 : -1; // (y down: area > 0 is Vulkan's back)
        }
    }
    return sum;
}

// A box between a light and the eye, its shadow running to the eye and far past it: every point its shadow covers
// counts 1 however near the eye the shadow's faces pass (the bias once threw those out of the depth's range: bodies
// flipped between dark and light and sheets of shadow stood on the walls), and points beside it 0
static void test_shadow_count() {
    CHECK(shadow_nearer_z(0, 16, 2000) == 0 && shadow_nearer_z(300, 0, 2000) == 300);
    float last = std::numeric_limits<float>::infinity();
    for (float w = 2; w < 4000; w *= 1.25f) {
        const float z = 1048576.0f / w, nearer = shadow_nearer_z(z, 16, 2000);
        CHECK(nearer > z && nearer <= last);
        last = nearer;
        if (w < 4.19f) { // (nothing is as near as that)
            CHECK(std::isinf(nearer));
        } else if (nearer > 2000) { // the same distance everywhere: 4.19 units
            CHECK(std::fabs(w - 1048576.0f / nearer - 4.194f) < 0.02f);
        } else { // farther off 16 levels, less where there are hardly more
            CHECK(nearer - z <= 16 && nearer - z > 14);
        }
    }
    // the eye at the origin looking along +z, 500 pixels a unit at distance 1, (320, 224) the middle
    auto place = [](float x, float y, float z) {
        return std::array<float, 4>{x * 500 + 320 * z, y * 500 + 224 * z, 1048576.0f, z};
    };
    for (float sway = -6; sway <= 6; sway += 0.37f) {
        const float x0 = -30 + sway, x1 = 30 + sway, y0 = -40, y1 = 40, z1 = 160;
        const float carry[3] = {20, 5, -570};
        std::vector<Vertex> volumes(48);
        const float c[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        const int tri[2][3] = {{0, 1, 2}, {0, 2, 3}}; // the side turned to the eye, away from the light
        for (int t = 0; t < 2; t++) {
            ShadowPrism::Points p;
            for (int k = 0; k < 3; k++) {
                const float *at = c[tri[t][k]];
                p[k] = place(at[0], at[1], z1);
                p[k + 3] = place(at[0] + carry[0], at[1] + carry[1], z1 + carry[2]);
            }
            write_prism(p, std::span(volumes).subspan(static_cast<size_t>(t) * 24, 24));
        }
        int sign = 0;
        for (float w : {30.0f, 60.0f, 110.0f, 150.0f, 160.0f, 400.0f}) {
            for (float px : {11.3f, 200.7f, 318.1f, 420.9f, 630.2f}) {
                for (float py : {9.1f, 150.3f, 260.7f, 440.9f}) {
                    // the frame's point there, carried back to the box's side
                    const float x = (px - 320) / 500 * w, y = (py - 224) / 500 * w, back = (w - z1) / carry[2];
                    const float bx = x - carry[0] * back, by = y - carry[1] * back;
                    const float edge = std::min(std::min(std::fabs(bx - x0), std::fabs(bx - x1)),
                                                std::min(std::fabs(by - y0), std::fabs(by - y1)));
                    if (edge < 3) {
                        continue; // (within the bias of a side, seen askew)
                    }
                    const bool dark = w <= z1 && bx > x0 && bx < x1 && by > y0 && by < y1;
                    const int n = shadow_count_at(volumes, px, py, 1048576.0f / w, 16, 2000);
                    CHECK(dark ? n != 0 : n == 0);
                    if (dark) {
                        CHECK(sign == 0 || n == sign);
                        sign = n;
                    }
                }
            }
        }
        CHECK(sign == 1);
    }
}

// Instant mouse look's hand taken a steady time before each picture (scn_turn_lead.h)
static void test_turn_lead() {
    TurnLead lead;
    CHECK(std::fabs(lead.lead_s() - TurnLead::start_s) < 1e-12);
    // readings 3 ms before the pictures: the lead comes down to them, a step a picture
    double before = lead.lead_s();
    for (int i = 0; i < 31; i++) {
        lead.turned(0.003);
    }
    CHECK(lead.lead_s() <= before && before - lead.lead_s() <= 31 * TurnLead::step_s + 1e-12);
    for (int i = 0; i < 2000; i++) {
        lead.turned(0.003);
    }
    CHECK(std::fabs(lead.lead_s() - 0.003) < 1e-9);
    // one in fifty later (a busy game's thread): past the 99th percentile, so the lead goes to it
    for (int i = 0; i < 4000; i++) {
        lead.turned(i % 50 == 0 ? 0.006 : 0.003);
    }
    CHECK(lead.lead_s() > 0.003 && lead.lead_s() <= 0.006 + 1e-9);
    // a stale reading (the mouse not read: let go) not counted
    TurnLead still;
    for (int i = 0; i < 1000; i++) {
        still.turned(1.0);
    }
    CHECK(std::fabs(still.lead_s() - TurnLead::start_s) < 1e-12);
}

// Instant mouse look's turn of points placed on the frame (the game's shadow volumes, the world's triangles VU1
// kicked: scn_between.h's turn_screen_points): each lands where a batch through the same projection, turned by
// turn_ahead, puts it, and a textured one's S T Q are divided by the turned point's w as VU1 would divide them
static void test_turn_screen_points() {
    MouseLeadFrame frame{};
    frame.valid = 1;
    frame.view = MouseLeadView{0.2f, 0.0f, 0.0f, 0.7f};
    const float vs[4][4] = {{417.032f, 0, 0, 0}, {0, 417.032f, 0, 0}, {2048, 2048, -0.599635f, 1}, {0, 0, 1.04856e6f, 0}};
    std::memcpy(frame.view_screen[0], vs, sizeof(vs));
    const float vc[4][4] = {{0.38295f, 0, 0, 0}, {0, 0.419972f, 0, 0}, {0, 0, 1, 1}, {0, 0, -2, 0}};
    std::memcpy(frame.view_clip[0], vc, sizeof(vc));
    const MouseTurn turn{0.3, -0.1};
    const float offset[2] = {1728, 1824};
    // a batch drawn straight through the projection (its model the view's own space), not clipped by VU1
    std::vector<MeshMatrices> batch(1);
    std::memcpy(batch[0].screen, vs, sizeof(vs));
    batch[0].clip_test = 0;
    std::vector<MeshMatrices> turned = batch;
    LeadCount count = turn_ahead(turned, frame, turn);
    CHECK(count.turned == 1);
    // three points in front of the eye: on the frame (x, y less XYOFFSET, z the GS's) and turned both ways
    const float points[3][3] = {{-30, 20, 400}, {50, -10, 900}, {5, 60, 2500}};
    std::vector<Vertex> placed(3);
    float w_frame[3], w_turned[3];
    for (int i = 0; i < 3; i++) {
        float out[4], moved[4];
        for (int col = 0; col < 4; col++) {
            out[col] = points[i][0] * batch[0].screen[col] + points[i][1] * batch[0].screen[4 + col] +
                       points[i][2] * batch[0].screen[8 + col] + batch[0].screen[12 + col];
            moved[col] = points[i][0] * turned[0].screen[col] + points[i][1] * turned[0].screen[4 + col] +
                         points[i][2] * turned[0].screen[8 + col] + turned[0].screen[12 + col];
        }
        w_frame[i] = out[3];
        w_turned[i] = moved[3];
        placed[i] = Vertex{out[0] / out[3] - offset[0], out[1] / out[3] - offset[1], out[2] / out[3], 0, 1, 0, 0, 0};
        Vertex want{moved[0] / moved[3] - offset[0], moved[1] / moved[3] - offset[1], moved[2] / moved[3], 0, 1, 0, 0, 0};
        placed.push_back(want); // (kept after the three, to compare)
    }
    std::vector<Vertex> volume(placed.begin(), placed.begin() + 3);
    CHECK(turn_screen_points(volume, frame, turn, offset, PointTexture::unchanged));
    for (int i = 0; i < 3; i++) {
        const Vertex &want = placed[3 + i];
        CHECK(std::fabs(volume[i].x - want.x) < 0.05f && std::fabs(volume[i].y - want.y) < 0.05f);
        CHECK(std::fabs(volume[i].z - want.z) < 0.002f * std::fabs(want.z));
        CHECK(volume[i].s == 1.0f);
    }
    // a textured triangle (a billboard VU1 placed): the same places, S T Q as VU1 makes them through the turned view
    std::vector<Vertex> textured(placed.begin(), placed.begin() + 3);
    const float s_object[3] = {0.1f, 0.9f, 0.5f}, t_object[3] = {0.2f, 0.3f, 0.95f};
    for (int i = 0; i < 3; i++) {
        textured[i].s = s_object[i] / w_frame[i];
        textured[i].t = t_object[i] / w_frame[i];
        textured[i].q = 1.0f / w_frame[i];
    }
    CHECK(turn_screen_points(textured, frame, turn, offset, PointTexture::perspective));
    for (int i = 0; i < 3; i++) {
        const Vertex &want = placed[3 + i];
        CHECK(std::fabs(textured[i].x - want.x) < 0.05f && std::fabs(textured[i].y - want.y) < 0.05f);
        CHECK(std::fabs(textured[i].q * w_turned[i] - 1.0f) < 1e-3f);
        CHECK(std::fabs(textured[i].s * w_turned[i] - s_object[i]) < 1e-3f);
        CHECK(std::fabs(textured[i].t * w_turned[i] - t_object[i]) < 1e-3f);
    }
    // a shadow prism's points, homogeneous: the same places, and one behind the eye turned as any other
    std::vector<std::array<float, 4>> loose;
    for (int i = 0; i < 3; i++) {
        const float w = w_frame[i];
        loose.push_back({placed[i].x * w, placed[i].y * w, placed[i].z * w, w});
        loose.push_back({-placed[i].x * w, -placed[i].y * w, -placed[i].z * w, -w});
    }
    CHECK(turn_points(loose, frame, turn, offset));
    for (size_t i = 0; i < loose.size(); i++) {
        const auto &p = loose[i];
        const Vertex &want = placed[3 + i / 2];
        CHECK(std::fabs(p[0] / p[3] - want.x) < 0.05f && std::fabs(p[1] / p[3] - want.y) < 0.05f);
        CHECK(std::fabs(p[3] - (i % 2 ? -1 : 1) * w_turned[i / 2]) < 0.01f);
    }
    // turned half way round, the triangle goes behind the eye: left out, its corners one finite point
    std::vector<Vertex> behind(placed.begin(), placed.begin() + 3);
    CHECK(turn_screen_points(behind, frame, MouseTurn{3.0, 0.0}, offset, PointTexture::unchanged));
    CHECK(behind[0].x == behind[1].x && behind[1].x == behind[2].x && std::isfinite(behind[0].x));
    CHECK(behind[0].y == behind[2].y && std::isfinite(behind[0].z));
    // a batch fixed to the view (the first-person arms) is not turned
    std::vector<MeshMatrices> arms = batch;
    arms[0].flags = mesh_view_fixed;
    count = turn_ahead(arms, frame, turn);
    CHECK(count.turned == 0 && count.view_fixed == 1);
    CHECK(std::memcmp(arms[0].screen, batch[0].screen, sizeof(arms[0].screen)) == 0);
}

// Where a shadow darkens: its volumes' box, two GS pixels more each side, inside the scissor and at 0 or more
static void test_shadow_box() {
    const int32_t scissor[4] = {0, 0, 639, 447};
    std::vector<Vertex> v(3);
    v[0].q = v[1].q = v[2].q = 1;
    v[0].x = 10.5f, v[0].y = 100;
    v[1].x = 20, v[1].y = 100.2f;
    v[2].x = 10.5f, v[2].y = 120;
    ShadowBox box = shadow_box(v, scissor);
    CHECK(box.x0 == 8 && box.y0 == 98 && box.x1 == 22 && box.y1 == 122 && !box.empty());
    v[0].x = -40;
    v[1].x = 700;
    box = shadow_box(v, scissor);
    CHECK(box.x0 == 0 && box.x1 == 639);
    for (Vertex &c : v) {
        c.x = 900; // (turned off the frame)
    }
    CHECK(shadow_box(v, scissor).empty());
    CHECK(shadow_box({}, scissor).empty());
    // a corner behind the eye: the two edges to it followed to w = 1, here off the picture's right
    v[0] = Vertex{100 * 50.0f, 100 * 50.0f, 0, 0, 0, 0, 50, 0};
    v[1] = Vertex{100 * 50.0f, 120 * 50.0f, 0, 0, 0, 0, 50, 0};
    v[2] = Vertex{5000, 110, 0, 0, 0, 0, -50, 0};
    box = shadow_box(v, scissor);
    CHECK(box.x0 == 98 && box.x1 == 639 && box.y0 == 98 && box.y1 == 447);
    for (Vertex &c : v) {
        c.q = -1; // (all of it behind)
    }
    CHECK(shadow_box(v, scissor).empty());
}

static void test_model_draws() {
    CHECK(compare_fog(1, 0, 1, PORT_PLACED_FOGGED_OUT) == FogMatch::visibility);
    CHECK(compare_fog(255, PORT_PLACED_FOGGED_OUT, 0, 0) == FogMatch::visibility);
    CHECK(compare_fog(255, 0, 0, 0) == FogMatch::edge);
    CHECK(compare_fog(65, 0, 64, 0) == FogMatch::edge);
    CHECK(compare_fog(65, 0, 65, 0) == FogMatch::same);
    CHECK(compare_fog(65, 0, 60, 0) == FogMatch::intensity);

    PortDrawRecord record{};
    PortDrawMatrix camera[4]{}, view{};
    PortDrawWaves waves{};
    PortDrawFog fog{};
    PortModelState state{&record, camera, &view, &fog, &waves, nullptr};
    PortModelSetup setup{};
    PortModelVertex vertices[4]{};
    vertices[1].position[0] = 5;
    const uint64_t tex0 = 4000ull | 1ull << 14 | 1ull << 26 | 1ull << 30 | 1ull << 34;
    uint32_t pixels[] = {0x80808080, 0x80808080, 0, 0};
    PortModelTexture image{3, tex0, 2, 2, pixels};
    PortGsModel m{};
    m.state = &state;
    m.setup = &setup;
    m.vertices = {vertices, 4, nullptr, 0, 42};
    m.identity = 91;
    m.layer = 5;
    m.texture = &image;
    ModelPackets packets;
    auto a = packets.capture(m);
    m.pass = PORT_MODEL_LIGHT_MAPPED;
    auto b = packets.capture(m);
    CHECK(a.geometry == b.geometry && a.pose == b.pose && a.image == b.image);
    CHECK(a.pose->motion.key.identity == 91 && a.pose->motion.key.layer == 5);
    setup.vertex_format = 1;
    m.serial++;
    auto c = packets.capture(m);
    CHECK(c.geometry != a.geometry && c.pose != a.pose);
    vertices[1].position[0] = 12;
    pixels[0] = 0;
    for (int n = 0; n < 740; ++n) {
        packets.vblank();
    }
    CHECK(a.geometry->vertices[1].position[0] == 5 && a.image->rgba[0] == 0x80808080);
    CHECK(packets.capture(m).geometry != c.geometry);

    Builder builder(1, 1);
    GsPrim p{};
    p.type = GS_TRIANGLE;
    p.flags = GS_PRIM_TME;
    p.xyoffset[0] = 16;
    p.ctx.frame = 10ull << 16;
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    p.ctx.tex0 = tex0;
    p.ctx.test = 0xD; // alpha > 0
    builder.draw(p, &a);
    builder.draw(p, &b);
    builder.draw(p, &c);
    Scene scene;
    Scanout scan;
    uint64_t privileged[30]{};
    builder.vblank(privileged, scene, scan);
    CHECK(scene.model_draws.size() == 3 && scene.model_setups.size() == 2 && scene.model_motion.size() == 2);
    CHECK(scene.vertices.empty() && scene.draws.size() == 3);
    if (scene.draws.size() == 3 && scene.model_draws.size() == 3) {
        CHECK(scene.draws[1].pipeline.model && scene.draws[1].vertex_count == 6 && scene.draws[1].model_index == 1);
        CHECK(scene.model_draws[1].setup == 0 && scene.model_draws[2].setup == 1);
        CHECK(scene.model_draws[1].pass == PORT_MODEL_LIGHT_MAPPED && scene.model_draws[2].offset[0] == 1);
        CHECK(scene.model_draws[0].flags == (model_draw_flat | model_draw_over_map));
    }
    CHECK(scene.textures.size() == 1 && scene.textures[0].mips.size() == 1);
    CHECK(builder.stats().model_textures == 3 && builder.stats().model_images == 1);
    builder.draw(p, &a);
    builder.vblank(privileged, scene, scan);
    CHECK(scene.model_draws.size() == 1 && scene.model_setups.size() == 1 && scene.textures.empty());
    // An area's own part, and an object in its plane (a wall that breaks): the object is over the map
    record.flags = PORT_DRAW_MAP_PART;
    m.serial++;
    auto part = packets.capture(m);
    record.flags = 0;
    m.serial++;
    auto object = packets.capture(m);
    p.flags |= GS_PRIM_IIP;
    builder.draw(p, &part);
    builder.draw(p, &object);
    builder.vblank(privileged, scene, scan);
    CHECK(scene.model_draws.size() == 2);
    if (scene.model_draws.size() == 2) {
        CHECK(scene.model_draws[0].flags == 0 && scene.model_draws[1].flags == model_draw_over_map);
    }
    p.ctx.tex0 ^= 1ull << 26;
    builder.draw(p, &a);
    CHECK(builder.stats().model_fallback == 1);

    // A typed material is sufficient even after a texture bind was suppressed.
    Builder native(1, 1, true);
    a.surface.valid = a.surface.textured = a.surface.blend = a.surface.pabe = 1;
    a.surface.alpha_b = a.surface.alpha_d = 1;
    a.surface.depth_test = 2;
    a.surface.depth_write = 1;
    a.surface.fog = 1;
    a.surface.fog_rgb = 0x785634;
    native.draw(p, &a);
    native.vblank(privileged, scene, scan);
    CHECK(native.stats().materials[0] == 1 && native.stats().model_fallback == 0);
    CHECK(scene.draws.size() == 1);
    if (!scene.draws.empty()) {
        const auto &draw = scene.draws.front();
        CHECK(draw.pipeline.depth_write && draw.pipeline.depth_compare == 2);
        CHECK(draw.pipeline.blend.dest == DestFactor::c && (draw.constants.flags & DRAW_PABE));
        CHECK(draw.constants.fogcol == 0x785634 && draw.source == TextureSource::texture);
    }

    // Rebuild the last frame's bindings from a fresh copy of game memory.
    // The saved bytes contain neither a vertex allocation nor a texture.
    VectorIo snapshot;
    snapshot.io.bytes = vector_bytes;
    CHECK(native.frame_resources(&snapshot.io, scene));
    auto original_draws = scene.draws;
    scene.model_geometry.clear();
    scene.model_setups.clear();
    PortModelTexture restored_image = image;
    restored_image.rgba = a.image->rgba.data();
    const PortModelTexture *images[] = {&restored_image};
    PortModelBatchVertices block = m.vertices;
    block.vertices = a.geometry->vertices.data();
    PortSceneAssets assets{images, 1, &block, 1};
    snapshot.io.loading = 1;
    snapshot.io.scene_assets = &assets;
    Builder reload(2, 2, true);
    CHECK(reload.frame_resources(&snapshot.io, scene));
    CHECK(!snapshot.overrun && snapshot.at == snapshot.bytes.size());
    CHECK(scene.model_geometry.size() == 1 && scene.model_setups.size() == 1);
    if (!scene.model_geometry.empty()) {
        CHECK(scene.model_geometry[0] != a.geometry);
        CHECK(scene.model_geometry[0]->vertices[1].position[0] == 5.0f);
        CHECK(scene.model_geometry[0]->generation == 0);
    }
    Scene first;
    reload.vblank(privileged, first, scan);
    CHECK(first.textures.size() == 1 && !first.surfaces_made.empty());
    if (!first.textures.empty() && !original_draws.empty()) {
        CHECK(first.textures[0].texture == original_draws.front().texture);
        CHECK(first.textures[0].rgba == a.image->rgba);
    }
    // Missing geometry disallows replay but still consumes the entire record.
    Builder changed(1, 1, true);
    scene.model_geometry.clear();
    scene.model_setups.clear();
    snapshot.at = 0;
    ++block.key;
    CHECK(!changed.frame_resources(&snapshot.io, scene));
    CHECK(!snapshot.overrun && snapshot.at == snapshot.bytes.size());
    CHECK(scene.model_geometry.empty() && scene.model_setups.empty());
}

static void test_billboard_draws() {
    ModelPackets packets;
    PortGsBillboard b{};
    for (auto &camera : b.camera) {
        for (int i = 0; i < 4; ++i) camera[i][i] = 1;
    }
    b.identity = 42;
    b.position[2] = 10;
    b.rgba = 0x80402010;
    b.size[0] = 12;
    b.size[1] = 20;
    b.uv[2] = b.uv[3] = 16;
    b.depth_bias = 200;
    auto a = packets.capture(b);
    b.identity = 43;
    b.flip_uv = 1;
    auto c = packets.capture(b);
    CHECK(a.pose != c.pose && a.geometry == c.geometry);
    CHECK(a.pose->motion.key.identity == 42 && a.pose->motion.key.geometry != 0);
    CHECK(a.pose->setup.screen[0][3][2] == 10 && a.material.rows[0][3] == 128);
    CHECK(a.material.rows[2][0] == 12 && a.material.rows[2][1] == 20 && a.material.rows[2][3] == 200);
    CHECK(a.material.rows[1][0] == 16 && c.material.rows[1][0] == 0);

    Builder builder(1, 1);
    GsPrim p{};
    p.type = GS_TRIANGLE;
    p.ctx.frame = 10ull << 16;
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    builder.draw(p, &a);
    builder.draw(p, &c);
    p.ctx.scissor = 300ull << 16 | 447ull << 48;
    builder.draw(p, &c);
    Scene scene;
    Scanout scan;
    uint64_t privileged[30]{};
    builder.vblank(privileged, scene, scan);
    CHECK(scene.draws.size() == 2 && scene.model_draws.size() == 3);
    if (scene.draws.size() == 2) {
        CHECK(scene.draws[0].instances == 2 && scene.draws[0].vertex_count == 6);
        CHECK(scene.draws[1].instances == 1 && scene.draws[1].model_index == 2);
        CHECK((scene.model_draws[0].flags & model_draw_over_map) == 0);
    }
}

static void test_beam_draws() {
    ModelPackets packets;
    PortGsBeam b{};
    for (auto &camera : b.camera) {
        for (int i = 0; i < 4; ++i) camera[i][i] = 1;
    }
    for (int i = 0; i < 4; ++i) b.beam.frame[i][i] = 1;
    b.beam.frame[3][2] = 30;
    b.beam.identity = 42;
    b.beam.from[1] = 45;
    b.beam.to[2] = 1000;
    b.beam.half_width = 0.5f;
    b.beam.spot_radius = 4;
    b.beam.rgba = 0x801010FF;
    b.view_fixed = 1;
    auto a = packets.capture(b);
    b.beam.to[2] = 500;
    auto c = packets.capture(b);
    // The next frame's is the same beam, and no billboard of the same identity is.
    CHECK(a.pose != c.pose && a.geometry == c.geometry);
    CHECK(a.pose->motion.key == c.pose->motion.key && a.pose->motion.key.view_fixed);
    PortGsBillboard other{};
    other.identity = 42;
    CHECK(!(packets.capture(other).pose->motion.key == a.pose->motion.key));
    CHECK(a.pose->setup.screen[0][3][2] == 30); // the frame is its bone
    CHECK(a.material.rows[0][0] == 255 && a.material.rows[0][1] == 16 && a.material.rows[0][3] == 128);
    CHECK(a.material.rows[1][1] == 45 && a.material.rows[1][3] == 0.5f);
    CHECK(a.material.rows[2][2] == 1000 && a.material.rows[2][3] == 4 && c.material.rows[2][2] == 500);

    Builder builder(1, 1);
    GsPrim p{};
    p.type = GS_TRIANGLE;
    p.ctx.frame = 10ull << 16;
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    builder.draw(p, &a);
    Scene scene;
    Scanout scan;
    uint64_t privileged[30]{};
    builder.vblank(privileged, scene, scan);
    // 4 triangles of beam and 16 slices of spot, 3 each
    CHECK(scene.draws.size() == 1 && scene.draws[0].instances == 1 && scene.draws[0].vertex_count == (4 + 16 * 3) * 3);
}

static void test_ui_draws() {
    PortGsUiQuad q{};
    q.triangles = 3;
    for (uint32_t i = 0; i < 4; i++) {
        auto &v = q.v[i];
        v.x = 1728.01f + (i >> 1) * 32;
        v.y = 1824.14f + (i & 1) * 24;
        v.u = v.v = 0.5f;
        v.rgba = 0x80111213;
    }
    ModelPackets packets;
    PortGsUi ui{&q, 1, GS_TRIANGLE_STRIP | GS_PRIM_FST, 0, nullptr};
    UiPacket batch = packets.capture(ui);
    q.v[0].x = 0; // the game can reuse its input before the render thread sees it
    GsPrim state{};
    state.ctx.frame = 10ull << 16;
    state.ctx.scissor = 639ull << 16 | 447ull << 48;
    state.flags = GS_PRIM_FST;
    state.xyoffset[0] = 1728 * 16;
    state.xyoffset[1] = 1824 * 16;
    Builder builder(1, 1);
    builder.ui(batch, state);
    batch.quads[0].triangles = 1;
    builder.ui(batch, state);

    Scene scene;
    Scanout scan;
    uint64_t privileged[30]{};
    builder.vblank(privileged, scene, scan);
    CHECK(scene.draws.size() == 1 && scene.vertices.size() == 9);
    if (!scene.vertices.empty()) {
        CHECK(std::fabs(scene.vertices[0].x - 0.01f) < 0.001f);
        CHECK(std::fabs(scene.vertices[0].y - 0.14f) < 0.001f);
        CHECK(scene.vertices[0].rgba == 0x80111213);
    }
}

static void test_native_palette() {
    for (uint32_t psm : {GS_PSMT4, GS_PSMT8}) {
        const unsigned w = psm == GS_PSMT4 ? 8 : 16, h = psm == GS_PSMT4 ? 2 : 16;
        const uint64_t tex0 = (1000ull << 37) | (uint64_t(psm) << 20);
        std::vector<uint8_t> data(w * h * 4);
        for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<uint8_t>(i * 29);
        Memory original, direct;
        std::vector<uint32_t> whole, part;
        original.upload(bitbltbuf(1000, 1, GS_PSMCT32), 0, trxreg(w, h), data, whole, part);
        original.load_clut(tex0, 0);
        direct.load_clut(tex0, 0, data);
        CHECK(std::equal(original.clut().begin(), original.clut().end(), direct.clut().begin()));

        Builder builder(1, 1, true);
        GsUpload u{bitbltbuf(1000, 1, GS_PSMCT32), 0, trxreg(w, h), 0, data.data(), data.size()};
        builder.upload(u);
        builder.load_clut(tex0, 0);
        CHECK(builder.stats().palette_bytes == 0);
        // A later partial write makes the palette snapshot unsafe.
        u.trxreg = trxreg(1, 1);
        u.bytes = 4;
        builder.upload(u);
        builder.load_clut(tex0, 0);
        CHECK(builder.stats().palette_bytes == data.size());
    }
}

static void test_screen_layers() {
    Scene scene;
    Scanout scan;
    uint64_t regs[30]{};
    Builder builder(2, 2, true);
    UiPacket packet{};
    packet.quads.resize(1);
    packet.screen.kind = PORT_LAYER_CLEAR;
    packet.quads[0].v[0].rgba = 0x80402010;
    builder.screen_layer(packet);
    packet.screen.kind = PORT_LAYER_DEPTH;
    packet.screen.inset = 44;
    builder.screen_layer(packet);
    packet.screen = {PORT_LAYER_BLUR, 0, 0, 0x101008, 0.625f, 0.875f, 0};
    packet.quads.resize(4);
    builder.screen_layer(packet);
    packet.screen = {PORT_LAYER_WATER, 0, 0, 0, 0, 0, 44};
    packet.quads.resize(70);
    builder.screen_layer(packet);
    packet.quads.resize(1);
    packet.screen = {PORT_LAYER_HISTORY, 0x15Eu * 32, 0};
    builder.screen_layer(packet);
    packet.screen = {PORT_LAYER_FLASH, 0, 0x15Eu * 32};
    builder.screen_layer(packet);
    builder.vblank(regs, scene, scan);
    CHECK(builder.stats().screen_copies == 2 && builder.stats().gif_primitives == 0);
    CHECK(std::none_of(scene.steps.begin(), scene.steps.end(), [](const Step &step) { return step.uses_gs_memory(); }));
    for (auto kind : {Step::Kind::blocks_to_gpu, Step::Kind::gpu_upload, Step::Kind::spill, Step::Kind::fill,
                      Step::Kind::local_copy, Step::Kind::texture_decode}) {
        CHECK(Step{kind}.uses_gs_memory());
    }
    CHECK(scene.draws.size() == 6 && scene.feedback_rects.size() == 2);
    if (scene.draws.size() != 6) return;
    const auto &d = scene.draws;
    CHECK(d[0].pipeline.depth_write && d[0].pipeline.colour_mask == 15);
    CHECK(d[1].pipeline.depth_write && d[1].pipeline.colour_mask == 0 && d[1].scissor[3] == 403);
    CHECK(d[2].source == TextureSource::copy && d[2].vertex_count == 24 && d[2].pipeline.blend.enable);
    CHECK(d[2].constants.tex_size[1] == 0.875f && d[2].constants.fogcol == 0x101008);
    CHECK(d[3].source == TextureSource::copy && d[3].vertex_count == 420 && !d[3].pipeline.blend.enable);
    CHECK(d[3].scissor[1] == 44 && d[3].scissor[3] == 403);
    CHECK(d[4].constants.target_size[0] == 320 && d[4].constants.target_size[1] == 224);
    CHECK(d[5].texture == d[4].colour && d[4].texture == d[5].colour);
    CHECK(d[5].source == TextureSource::surface && d[5].scissor[3] == 447);

    // The TV's next field: the other frame a pixel and a half lower, on even rows, its first row out of reach
    PortGsUiQuad &moved = packet.quads[0];
    for (unsigned k = 0; k < 4; ++k) {
        moved.v[k].u = (k & 2) ? 640.0f : 0.0f;
        moved.v[k].v = (k & 1) ? 448.0f : 0.0f;
        moved.v[k].x = moved.v[k].u;
        moved.v[k].y = moved.v[k].v + 1.5f;
    }
    packet.screen = {PORT_LAYER_SHIFT, 0, 0x8C0};
    builder.screen_layer(packet);
    builder.vblank(regs, scene, scan);
    CHECK(scene.draws.size() == 1 && scene.draws[0].vertex_count == 223 * 6);
    CHECK(scene.draws[0].source == TextureSource::surface && !scene.draws[0].pipeline.blend.enable);
    for (uint32_t i = 0; i < scene.draws[0].vertex_count; ++i) {
        const Vertex &v = scene.vertices[scene.draws[0].first_vertex + i];
        const auto row = static_cast<int>(scene.draws[0].first_vertex + i) / 6 * 2 + 2;
        CHECK((v.y == row || v.y == row + 1) && v.t == v.y - 1.5f);
    }

    std::vector<uint8_t> video(640 * 448 * 4, 0x21);
    PortGsUi transfer{};
    transfer.screen.kind = PORT_LAYER_MOVIE;
    transfer.movie = video.data();
    transfer.quads = packet.quads.data();
    transfer.count = 1;
    ModelPackets records;
    auto captured = records.capture(transfer);
    video[0] = 0;
    builder.screen_layer(captured);
    builder.vblank(regs, scene, scan);
    CHECK(captured.movie.empty());
    CHECK(scene.textures.size() == 1 && scene.textures_dropped.size() == 1);
    if (!scene.textures.empty() && !scene.textures_dropped.empty()) {
        CHECK(scene.textures.front().video && scene.textures.front().rgba.front() == 0x21212121u);
        CHECK(scene.textures.front().texture == scene.textures_dropped.front());
    }
}

int main() {
    test_native_palette();
    test_screen_layers();
    test_ui_draws();
    test_billboard_draws();
    test_beam_draws();
    test_model_draws();
    test_turn_screen_points();
    test_shadow_box();
    test_shadow_watch();
    test_shadow_count();
    test_upload();
    test_decode();
    test_rect_blocks();
    test_blocks_rect();
    test_blocks();
    test_blend();
    test_builder();
    test_builder_world_points();
    test_builder_state();
    test_gpu_texture_reused();
    test_between();
    test_off_picture();
    test_budget();
    test_pull();
    test_gives_way();
    test_clears();
    test_turn_lead();
    test_repeat();
    test_vu_float();
    if (failures != 0) {
        std::fprintf(stderr, "scn_core_test: %d failed\n", failures);
        return 1;
    }
    std::printf("scn_core_test: all passed\n");
    return 0;
}
