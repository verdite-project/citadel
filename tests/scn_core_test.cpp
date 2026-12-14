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

// ---- Pictures between from the draw records (scn_between.h's records_between; native-renderer.md, step 2d) ----

static bool near_d(const double a[16], const float b[16], double tolerance) {
    for (int i = 0; i < 16; i++) {
        if (std::fabs(a[i] - b[i]) > tolerance * (1.0 + std::fabs(b[i]))) {
            return false;
        }
    }
    return true;
}

static void widen_m(const M4 &m, double out[16]) {
    for (int i = 0; i < 16; i++) {
        out[i] = m.m[i];
    }
}

// a stretch along each axis
static M4 stretch(float x, float y, float z) {
    M4 out = identity();
    out.m[0] = x;
    out.m[5] = y;
    out.m[10] = z;
    return out;
}

// A camera whose view is `view` (the world to the eye), as the chain hands it
static SceneCamera camera_of(const M4 &view) {
    SceneCamera c;
    c.matrices = seen_from(0.0f, view);
    c.matrices.clip_test = 1;
    std::memcpy(c.view, view.m, sizeof(c.view));
    return c;
}

// A record of one bone in `scene`, seen through its camera number `camera` (view: that camera's)
static void add_record(Scene &scene, uint64_t identity, uint32_t camera, const M4 &view, const M4 &bone,
                       bool view_fixed) {
    RecordPlace r;
    r.identity = identity;
    r.mesh = 2;
    r.bone_count = 1;
    r.matrices = static_cast<uint32_t>(scene.mesh_matrices.size());
    r.camera = camera;
    r.view_fixed = view_fixed;
    std::memcpy(r.bones[0], bone.m, sizeof(r.bones[0]));
    MeshMatrices m = seen_from(0.0f, mul(view, bone));
    m.flags = view_fixed ? mesh_view_fixed : 0u;
    for (int k = 0; k < 4; k++) {
        scene.mesh_matrices.push_back(m);
    }
    scene.records.push_back(r);
}

static void test_records_between() {
    // a bone t of the way: its turn by the angle, its stretch and place along the line
    {
        double a[16], b[16], out[16], want[16];
        widen_m(mul(place(0.2f, {0.0f, 1.0f, 2.0f}), stretch(2.0f, 1.0f, 1.0f)), a);
        widen_m(mul(place(1.4f, {10.0f, 3.0f, 2.0f}), stretch(2.0f, 1.0f, 1.0f)), b);
        CHECK(bone_between(a, b, 0.5, out));
        float half[16];
        std::memcpy(half, mul(place(0.8f, {5.0f, 2.0f, 2.0f}), stretch(2.0f, 1.0f, 1.0f)).m, sizeof(half));
        CHECK(near_d(out, half, 1e-6)); // (element by element it would be shrunk to cos(0.6): 0.83)
        CHECK(bone_between(a, b, 0.0, out));
        widen_m(mul(place(0.2f, {0.0f, 1.0f, 2.0f}), stretch(2.0f, 1.0f, 1.0f)), want);
        for (int i = 0; i < 16; i++) {
            CHECK(std::fabs(out[i] - want[i]) < 1e-6);
        }
        widen_m(place(3.3f, {0.0f, 1.0f, 2.0f}), b); // (3.1 apart: which way round is not sure)
        CHECK(!bone_between(a, b, 0.5, out));
        widen_m(place(0.2f, {500.0f, 1.0f, 2.0f}), b); // (a jump)
        CHECK(!bone_between(a, b, 0.5, out));
        double none[16] = {};
        CHECK(!bone_between(none, a, 0.5, out));
    }
    // the eye walks 15 on; a spinner turns 0.6; one model drawn twice (the n-th pairs with the n-th, though the second
    // is nearer the first's place than its own); a lamp comes into view; the arm, fixed to the view, stays on the
    // screen as it was
    {
        const M4 view_a = identity(), view_b = place(0.0f, {0.0f, 0.0f, -15.0f}), view_t = place(0.0f, {0, 0, -7.5f});
        const M4 arm = place(0.1f, {1.0f, -1.0f, 3.0f}); // (in the eye's space)
        const M4 view_a_inverse = identity(), view_b_inverse = place(0.0f, {0.0f, 0.0f, 15.0f});
        FrameMeshes before;
        Scene before_scene, frame;
        before_scene.cameras = {camera_of(view_a)};
        frame.cameras = {camera_of(view_b)};
        add_record(before_scene, 100, 0, view_a, place(0.0f, {0.0f, 2.0f, 40.0f}), false);
        add_record(before_scene, 200, 0, view_a, place(0.0f, {-4.0f, 0.0f, 50.0f}), false);
        add_record(before_scene, 200, 0, view_a, place(0.0f, {-1.0f, 0.0f, 50.0f}), false);
        add_record(before_scene, 400, 0, view_a, mul(view_a_inverse, arm), true);
        before.matrices = before_scene.mesh_matrices;
        before.records = before_scene.records;
        before.cameras = before_scene.cameras;
        add_record(frame, 100, 0, view_b, place(0.6f, {0.0f, 2.0f, 40.0f}), false);
        add_record(frame, 200, 0, view_b, place(0.0f, {-3.0f, 0.0f, 50.0f}), false);
        add_record(frame, 200, 0, view_b, place(0.0f, {1.0f, 0.0f, 50.0f}), false);
        add_record(frame, 300, 0, view_b, place(0.0f, {2.0f, 2.0f, 45.0f}), false);
        add_record(frame, 400, 0, view_b, mul(view_b_inverse, arm), true);
        BetweenCount count;
        std::vector<MeshMatrices> moved = matrices_between(before, frame, 0.5f, count);
        CHECK(count.moved == 4 && count.cut == 0 && count.unpaired == 1);
        auto want = [&](const M4 &bone) { return seen_from(0.0f, mul(view_t, bone)); };
        CHECK(near(moved[0].screen, want(place(0.3f, {0.0f, 2.0f, 40.0f})).screen));
        CHECK(near(moved[0].clip, want(place(0.3f, {0.0f, 2.0f, 40.0f})).clip));
        CHECK(near(moved[4].clip, want(place(0.0f, {-3.5f, 0.0f, 50.0f})).clip));
        CHECK(near(moved[8].clip, want(place(0.0f, {0.0f, 0.0f, 50.0f})).clip));
        CHECK(near(moved[12].clip, want(place(0.0f, {2.0f, 2.0f, 45.0f})).clip)); // the lamp: with the eye only
        CHECK(near(moved[16].screen, frame.mesh_matrices[16].screen));            // the arm
        CHECK(near(moved[16].clip, frame.mesh_matrices[16].clip));
        // at t 1, each where the frame has it, to the bit
        BetweenCount at_frame;
        std::vector<MeshMatrices> one = matrices_between(before, frame, 1.0f, at_frame);
        for (size_t i = 0; i < one.size(); i++) {
            CHECK(std::memcmp(one[i].screen, frame.mesh_matrices[i].screen, sizeof(one[i].screen)) == 0);
            CHECK(std::memcmp(one[i].clip, frame.mesh_matrices[i].clip, sizeof(one[i].clip)) == 0);
        }
        // a camera that jumped moves nothing with it; a record that jumped is moved with its camera only
        Scene jumped = frame;
        jumped.cameras = {camera_of(place(1.2f, {0.0f, 0.0f, -15.0f}))};
        BetweenCount cut;
        std::vector<MeshMatrices> still = matrices_between(before, jumped, 0.5f, cut);
        CHECK(near(still[12].clip, jumped.mesh_matrices[12].clip));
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

// A model batch (--draw native): its texture the one decoded from its file (native renderer step 3a), read by the
// GPU's filter (3b); its tests, blend and texture function as the game chose them, not as the registers say, its
// colour's maths in float (3c); without the game's pixels (the light map's pass), as the registers say
static void test_model_batch() {
    Builder builder(1, 1);
    std::vector<uint32_t> texels(4 * 4 + 2 * 2 + 1, 0x80402010u);
    builder.model_texture(7, texels, 4, 4, 3);
    PortModelSetup setup{};
    PortGsModelPlace place{};
    place.bone_count = 1;
    builder.model(setup, place);

    GsPrim r;
    std::memset(&r, 0, sizeof(r));
    r.flags = GS_PRIM_IIP | GS_PRIM_TME | GS_PRIM_ABE;
    r.ctx.frame = 10ull << 16;
    r.ctx.zbuf = 0x100ull | 0x1ull << 24; // (ZBP 0x100, Z24)
    r.ctx.scissor = 639ull << 16 | 447ull << 48;
    r.ctx.tex0 = 1ull << 35 | 2ull << 26 | 2ull << 30; // decal, 4 x 4
    r.ctx.tex1 = 1ull << 5;                            // bilinear
    r.ctx.alpha = 0x2ull | 2ull << 2 | 2ull << 4 | 1ull << 6 | 0x80ull << 32; // (additive)
    r.ctx.test = 0x30000; // depth always, no alpha test
    ModelDraw batch;
    batch.vertex_count = 4;
    PortDrawPixels pixels{};
    pixels.depth_test = 1;
    pixels.depth_write = 1;
    pixels.alpha_test = 1;
    pixels.alpha_ref = 0x40;
    pixels.blend[0] = PORT_BLEND_SOURCE; // (alpha blending)
    pixels.blend[1] = PORT_BLEND_DESTINATION;
    pixels.blend[2] = PORT_BLEND_SOURCE;
    pixels.blend[3] = PORT_BLEND_DESTINATION;
    pixels.texture_function = 0;
    pixels.texture_alpha = 1;
    builder.model_batch(r, batch, 7, &pixels);
    builder.model_batch(r, batch, 0, nullptr);

    uint64_t privileged[30] = {};
    privileged[0] = 2;
    privileged[9 * 2] = 10ull << 9;
    privileged[10 * 2] = 2559ull << 32 | 447ull << 44 | 3ull << 23;
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);
    // (the model's texture, and the one the second batch decodes from GS memory)
    CHECK(scene.textures.size() == 2 && scene.textures[0].mipmapped && scene.textures[0].rgba.size() == 16);
    CHECK(!scene.textures[1].mipmapped);
    CHECK(scene.model_draws.size() == 2 && scene.model_draws[0].vertex_count == 4);
    std::vector<const Draw *> models;
    for (const Draw &d : scene.draws) {
        if (d.pipeline.model) {
            models.push_back(&d);
        }
    }
    CHECK(models.size() == 2);
    if (models.size() != 2) {
        return;
    }
    const Draw &game = *models[0];
    CHECK(game.source == TextureSource::texture && game.texture == scene.textures[0].texture && game.gpu_filter);
    CHECK(game.vertex_count == 6); // (three a triangle of its strip's two)
    CHECK(game.pipeline.depth_test && game.pipeline.depth_compare == 2 && game.pipeline.depth_write);
    CHECK((game.constants.flags & (DRAW_FLOAT | DRAW_ALPHA_PASS | DRAW_TCC)) == (DRAW_FLOAT | DRAW_ALPHA_PASS | DRAW_TCC));
    CHECK((game.constants.flags & (DRAW_BLEND_DOWN | DRAW_BLEND_UP | DRAW_ALPHA_FAIL)) == 0);
    CHECK((game.constants.tex & 3u) == 0 && ((game.constants.tex >> 2) & 7u) == 6 && ((game.constants.tex >> 8) & 0xFFu) == 0x40);
    CHECK(game.pipeline.blend.enable && game.pipeline.blend.source == SourceScale::c);
    const Draw &gs = *models[1];
    CHECK(gs.source == TextureSource::texture && gs.texture != scene.textures[0].texture && !gs.gpu_filter);
    CHECK(gs.pipeline.depth_compare == 1 && (gs.constants.flags & (DRAW_FLOAT | DRAW_ALPHA_PASS)) == 0);
    CHECK((gs.constants.tex & 3u) == 1 && (gs.constants.flags & DRAW_BLEND_DOWN) != 0);
    CHECK(builder.stats().model_textured == 1);

    // dropped: let go of at the vblank's end
    builder.model_texture_dropped(7);
    builder.vblank(privileged, scene, scan);
    CHECK(scene.textures_dropped.size() == 1);
}

// An effect's billboards (--draw native, native renderer step 4b): a run of particles one draw of six vertices a
// particle, placed by scn_billboard.vert; its pixels as the game chose them (depth greater, not written; in float),
// its texture the one decoded from its file; its camera kept as a record's place of no bone, which pictures between
// move with the camera
static void billboard_frame(Builder &builder, float eye_x, Scene &scene) {
    GsPrim r;
    std::memset(&r, 0, sizeof(r));
    r.flags = GS_PRIM_TME | GS_PRIM_ABE | GS_PRIM_FST;
    r.ctx.frame = 10ull << 16;
    r.ctx.zbuf = 0x100ull | 0x1ull << 24 | 1ull << 32; // (Z24, masked)
    r.ctx.scissor = 639ull << 16 | 447ull << 48;
    r.xyoffset[0] = 1728 * 16;
    r.xyoffset[1] = 1824 * 16;
    r.ctx.tex0 = 2ull << 26 | 2ull << 30;
    r.ctx.test = 0x30000;
    PortDrawParticle particles[2] = {};
    for (int i = 0; i < 2; i++) {
        particles[i].place[2] = 100.0f + static_cast<float>(i);
        particles[i].size[0] = particles[i].size[1] = 4.0f;
        particles[i].colour = 0x40FFFFFFu;
        particles[i].flags = 0x154u | PORT_DRAW_PARTICLE_SHOWN;
    }
    PortGsBillboards b{};
    b.prim = 0x154u;
    b.texture = 7;
    b.pixels.depth_test = PORT_DEPTH_TEST_GREATER;
    b.pixels.blend[0] = PORT_BLEND_SOURCE;
    b.pixels.blend[1] = PORT_BLEND_DESTINATION;
    b.pixels.blend[2] = PORT_BLEND_SOURCE;
    b.pixels.blend[3] = PORT_BLEND_DESTINATION;
    b.pixels.texture_alpha = 1;
    b.raise = 200.0f;
    for (int m = 0; m < 4; m++) { // (a camera that looks down z from x = eye_x: screen = projection, moved)
        for (int i = 0; i < 4; i++) {
            b.camera[m][i][i] = 1.0f;
        }
        b.camera[m][3][0] = -eye_x;
    }
    b.camera[0][0][0] = b.camera[0][1][1] = 400.0f;
    b.camera[0][2][0] = 2048.0f;
    b.camera[0][2][1] = 2048.0f;
    b.camera[0][2][3] = 1.0f;
    b.camera[0][3][3] = 0.0f;
    b.camera[3][0][0] = 400.0f; // (the size across and up as the screen sees it)
    b.camera[3][1][1] = 400.0f;
    b.particles = particles;
    b.particle_count = 2;
    builder.billboards(r, b);

    uint64_t privileged[30] = {};
    privileged[0] = 2;
    privileged[18] = 10ull << 9; // (DISPFB2: a register every 16 bytes)
    privileged[20] = 2559ull << 32 | 447ull << 44 | 3ull << 23; // (DISPLAY2)
    Scanout scan;
    builder.vblank(privileged, scene, scan);
}

static void test_billboards() {
    Builder builder(1, 1);
    std::vector<uint32_t> texels(16, 0x80402010u); // (4 x 4)
    builder.model_texture(7, texels, 4, 4, 1);
    Scene before, frame;
    billboard_frame(builder, 0.0f, before);
    billboard_frame(builder, 10.0f, frame);

    CHECK(frame.billboard_particles.size() == 2 && frame.billboard_particles[1].place[2] == 101.0f);
    CHECK(frame.billboard_particles[0].size_x[0] == 400.0f && frame.billboard_particles[0].size_y[1] == 400.0f);
    CHECK(frame.billboard_particles[0].raise == 200.0f);
    std::vector<const Draw *> drawn;
    for (const Draw &d : frame.draws) {
        if (d.pipeline.billboard) {
            drawn.push_back(&d);
        }
    }
    CHECK(drawn.size() == 1 && builder.stats().billboards == 2 && builder.stats().particles == 4);
    if (drawn.size() != 1) {
        return;
    }
    const Draw &d = *drawn[0];
    CHECK(!d.pipeline.model && !d.pipeline.mesh);
    CHECK(d.first_vertex == 0 && d.vertex_count == 2 * billboard_vertices);
    CHECK(d.pipeline.depth_test && d.pipeline.depth_compare == 3 && !d.pipeline.depth_write);
    CHECK(d.source == TextureSource::texture && d.gpu_filter == false); // (point sampled: TEX1 0)
    CHECK((d.constants.flags & (DRAW_FLOAT | DRAW_UV | DRAW_TCC | DRAW_TEXTURE)) ==
          (DRAW_FLOAT | DRAW_UV | DRAW_TCC | DRAW_TEXTURE));
    CHECK(d.pipeline.blend.enable && d.pipeline.blend.source == SourceScale::c);

    // its camera: a record of no bone, its four matrices the camera's; t half way, the camera half way
    CHECK(frame.records.size() == 1 && frame.records[0].identity == 0 && frame.records[0].bone_count == 1);
    uint32_t m = frame.billboard_particles[0].matrices;
    CHECK(m == frame.records[0].matrices && m + 4 <= frame.mesh_matrices.size());
    CHECK(frame.mesh_matrices[m].screen[12] == -10.0f && frame.mesh_matrices[m].clip[12] == -10.0f);
    CHECK(frame.mesh_matrices[m].offset[0] == 1728.0f && frame.mesh_matrices[m].clip_test == 1);
    FrameMeshes kept{before.mesh_instances, before.mesh_matrices, before.records, before.cameras};
    std::vector<MeshMatrices> moved = frame.mesh_matrices;
    BetweenCount count;
    records_between(kept, frame, 0.5f, moved, count);
    CHECK(count.moved == 1);
    CHECK(std::fabs(moved[m].screen[12] + 5.0f) < 0.001f && std::fabs(moved[m].clip[12] + 5.0f) < 0.001f);
}

// The 2D drawn from its records (--draw native, native renderer step 5b): between begin_flat and end_flat a textured
// primitive samples the record's texture where the GS's TEX0 is the one it was bound with, else the GS's; its colour's
// maths in float into a 32-bit frame, the GS's integer steps into a 16-bit one; the alpha test's two passes both drawn
// by it (where the test passes, and where it fails); after end_flat a primitive is the GS's again
static void test_flat() {
    Builder builder(1, 1);
    std::vector<uint32_t> texels(16, 0x80402010u); // (4 x 4)
    builder.model_texture(7, texels, 4, 4, 1);
    std::vector<uint8_t> gs_texels(size_t{16} * 16 * 4, 0x7F);
    GsUpload u{bitbltbuf(4000, 1, GS_PSMCT32), trxpos(0, 0), trxreg(16, 16), 0, gs_texels.data(), gs_texels.size()};
    builder.upload(u);

    GsPrim p;
    std::memset(&p, 0, sizeof(p));
    p.type = GS_TRIANGLE;
    p.flags = GS_PRIM_TME | GS_PRIM_FST | GS_PRIM_ABE;
    p.v[1].x = 64 << 4;
    p.v[2].y = 32 << 4;
    for (int i = 0; i < 3; i++) {
        p.v[i].rgba = 0x80808080u;
    }
    p.ctx.frame = 10ull << 16;
    p.ctx.scissor = 639ull << 16 | 447ull << 48;
    p.ctx.alpha = 0x44; // (Cs - Cd) * As + Cd
    const uint64_t bound = 4000ull | 1ull << 14 | 2ull << 26 | 2ull << 30;
    p.ctx.tex0 = bound | 1ull << 35; // (another texture function: the same texture)

    builder.begin_flat(7, bound);
    builder.draw(p); // the record's texture
    GsPrim other = p;
    other.ctx.tex0 = 4100ull | 1ull << 14 | 2ull << 26 | 2ull << 30; // (another place: the GS's)
    builder.draw(other);
    GsPrim plain = p;
    plain.flags = GS_PRIM_ABE;
    plain.ctx.alpha = 0x48; // (Cs - Cd) * FIX + Cd: another blend, another draw
    plain.ctx.test = 1 | 6 << 1 | 0x40 << 4 | 1 << 12; // (ATE, GREATER than 0x40, failing: the frame only: two passes)
    builder.draw(plain);
    GsPrim narrow = plain;
    narrow.ctx.test = 0;
    narrow.ctx.frame = 10ull << 16 | static_cast<uint64_t>(GS_PSMCT16) << 24;
    builder.draw(narrow);
    builder.end_flat();
    builder.draw(other); // the GS's alone

    uint64_t privileged[30] = {};
    privileged[0] = 2;
    privileged[18] = 10ull << 9;
    privileged[20] = 2559ull << 32 | 447ull << 44 | 3ull << 23;
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);

    const auto &st = builder.stats();
    CHECK(st.flats == 1 && st.flat_prims == 4 && st.flat_prims_textured == 1 && st.flat_prims_by_gs == 1);
    unsigned floats = 0, fails = 0, narrow_16 = 0, plain_gs = 0;
    for (const Draw &d : scene.draws) {
        uint32_t f = d.constants.flags;
        floats += (f & DRAW_FLOAT) != 0;
        fails += (f & (DRAW_FLOAT | DRAW_ALPHA_FAIL)) == (DRAW_FLOAT | DRAW_ALPHA_FAIL);
        narrow_16 += (f & (DRAW_FLOAT | DRAW_16BIT)) == DRAW_16BIT;
        plain_gs += (f & (DRAW_FLOAT | DRAW_TEXTURE)) == DRAW_TEXTURE;
    }
    CHECK(floats == 4);   // (the two textured, and the alpha test's two passes)
    CHECK(fails == 1);    // (where the test fails, drawn in float too)
    CHECK(narrow_16 == 1); // (into the 16-bit frame: the GS's steps)
    CHECK(plain_gs == 1); // (after end_flat: the GS's)
}

// An animated texture (--draw native, native renderer step 3f): drawn into a texture of the builder's own, made once
// for its slot (again at another size), its layers' draws from their textures (a layer whose texture is not held left
// out), layer 0 replacing and the rest blending, in float, its sprites two triangles each in the texture's pixels; a
// model batch naming the animation samples that texture
static void test_model_animation() {
    Builder builder(1, 1);
    std::vector<uint32_t> texels(8 * 8, 0x80402010u);
    builder.model_texture(5, texels, 8, 8, 1);

    PortGsAnimation a{};
    a.slot = 1;
    a.width = 16;
    a.height = 8;
    a.layer_count = 3;
    a.layers[0].texture = 5;
    a.layers[0].tex1 = 1ull << 5; // (bilinear)
    a.layers[0].colour = 0x80808080u;
    a.layers[0].prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED;
    a.layers[0].pixels.texture_alpha = 1;
    a.layers[0].sprite_count = 1;
    a.layers[0].sprites[0] = PortDrawSprite{0, 0, 16, 8, 0.5f, 0, 8.5f, 8};
    a.layers[1] = a.layers[0];
    a.layers[1].texture = 99; // (not held: left out)
    a.layers[2] = a.layers[0];
    a.layers[2].prim |= PORT_PRIM_BLEND;
    a.layers[2].pixels.blend[0] = PORT_BLEND_SOURCE; // (Cs * As + Cd)
    a.layers[2].pixels.blend[1] = PORT_BLEND_NONE;
    a.layers[2].pixels.blend[2] = PORT_BLEND_SOURCE;
    a.layers[2].pixels.blend[3] = PORT_BLEND_DESTINATION;
    a.layers[2].sprite_count = 2;
    builder.model_animation(a);
    builder.model_animation(a); // (the next game frame's: the same texture)

    PortModelSetup setup{};
    PortGsModelPlace place{};
    place.bone_count = 1;
    builder.model(setup, place);
    GsPrim r;
    std::memset(&r, 0, sizeof(r));
    r.flags = GS_PRIM_IIP | GS_PRIM_TME;
    r.ctx.frame = 10ull << 16;
    r.ctx.scissor = 639ull << 16 | 447ull << 48;
    r.ctx.tex0 = 4ull << 26 | 3ull << 30; // (16 x 8)
    r.ctx.tex1 = 1ull << 5;
    r.ctx.test = 0x30000;
    ModelDraw batch;
    batch.vertex_count = 4;
    PortDrawPixels pixels{};
    builder.model_batch(r, batch, PORT_GS_ANIMATION_TEXTURE(1), &pixels);

    uint64_t privileged[30] = {};
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);
    CHECK(scene.textures.size() == 2); // (the layer's, and the animation's once)
    if (scene.textures.size() != 2) {
        return;
    }
    const TextureMake &made = scene.textures[1];
    CHECK(made.drawn && made.mipmapped && made.rgba.empty() && made.width == 16 && made.height == 8);
    CHECK(scene.animations.size() == 2);
    size_t steps = 0;
    for (const Step &st : scene.steps) {
        steps += st.kind == Step::Kind::animation;
    }
    CHECK(steps == 2);
    const AnimationPass &pass = scene.animations[0];
    CHECK(pass.texture == made.texture && pass.width == 16 && pass.height == 8 && pass.draw_count == 2);
    CHECK(pass.check_surface == no_surface);
    const Draw &bottom = scene.draws[pass.first_draw];
    const Draw &top = scene.draws[pass.first_draw + 1];
    CHECK(bottom.source == TextureSource::texture && bottom.texture == scene.textures[0].texture && bottom.gpu_filter);
    CHECK(!bottom.pipeline.blend.enable && bottom.colour == no_surface && bottom.vertex_count == 6);
    CHECK((bottom.constants.flags & (DRAW_FLOAT | DRAW_UV | DRAW_TCC | DRAW_TEXTURE)) ==
          (DRAW_FLOAT | DRAW_UV | DRAW_TCC | DRAW_TEXTURE));
    CHECK(bottom.constants.target_size[0] == 16.0f && bottom.scissor[2] == 15 && bottom.scissor[3] == 7);
    const Vertex &v = scene.vertices[bottom.first_vertex + 1]; // (top right)
    CHECK(v.x == 16.0f && v.y == 0.0f && v.s == 8.5f && v.t == 0.0f && v.rgba == 0x80808080u);
    CHECK(top.pipeline.blend.enable && top.pipeline.blend.source == SourceScale::c && top.vertex_count == 12);
    CHECK(builder.stats().model_animations == 2 && builder.stats().animation_layers == 4);
    // the model batch samples it
    const Draw *model = nullptr;
    for (const Draw &d : scene.draws) {
        model = d.pipeline.model ? &d : model;
    }
    CHECK(model != nullptr && model->source == TextureSource::texture && model->texture == made.texture);

    // at another size: made again, the old one let go of
    a.width = 32;
    builder.model_animation(a);
    builder.vblank(privileged, scene, scan);
    CHECK(scene.textures.size() == 1 && scene.textures[0].width == 32 && scene.textures_dropped.size() == 1);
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
}

// (4d) A shadow from its records (Builder::shadows): drawn as the game's own are (a shadow step), its volumes taken
// off the frame's XYOFFSET, the frame, depth and scissor context 1's, the darkening from the colour and TEXA; one whose
// TEXA would darken the unshadowed too left out
static void test_shadows_from_records() {
    GsPrim world;
    std::memset(&world, 0, sizeof(world));
    world.type = GS_TRIANGLE;
    world.ctx.frame = 140ull | 10ull << 16;                                      // 4480, CT32
    world.ctx.zbuf = 280ull | static_cast<uint64_t>(GS_PSMZ16S & 0xF) << 24;     // 8960, Z16S
    world.ctx.test = 0x50000;                                                    // (ZTE, ZTST always)
    world.ctx.scissor = 639ull << 16 | 447ull << 48;
    world.xyoffset[0] = 1728 << 4;
    world.xyoffset[1] = 1824 << 4;
    const int32_t wx[3] = {0, 639, 0}, wy[3] = {0, 0, 447};
    for (int i = 0; i < 3; i++) {
        world.v[i].x = wx[i] << 4;
        world.v[i].y = wy[i] << 4;
        world.v[i].z = 1000;
    }
    GsPrim registers = world; // (the stretch's PRIM: a sprite, context 1)
    registers.type = GS_SPRITE;
    registers.texa = 0x80ull << 32;
    const PortGsShadowVertex volume[6] = {{1738, 1924, 1800, 1}, {1748, 1924, 1800, 1}, {1738, 1944, 1800, 1},
                                          {1738, 1924, 1800, -1}, {1758, 1924, 1800, -1}, {1738, 1954, 1800, -1}};
    PortGsShadows shadows{};
    shadows.prim = 0x156;
    shadows.colour = 0x50000000u;
    shadows.vertices = volume;
    shadows.vertex_count = 6;

    Builder builder(1, 1);
    builder.draw(world);
    builder.shadows(registers, shadows);
    GsPrim grey = registers;
    grey.texa |= 0x40;
    builder.shadows(grey, shadows);
    uint64_t privileged[30] = {};
    privileged[0] = 2;
    privileged[18] = 140ull | 10ull << 9;
    privileged[20] = 2559ull << 32 | 447ull << 44 | 3ull << 23;
    Scene scene;
    Scanout scan;
    builder.vblank(privileged, scene, scan);

    CHECK(builder.stats().shadows_from_records == 2 && builder.stats().shadows_untoned == 1);
    CHECK(scene.shadows.size() == 1 && builder.stats().shadows_native == 1);
    if (scene.shadows.size() != 1) {
        return;
    }
    const ShadowPass &pass = scene.shadows[0];
    CHECK(pass.vertex_count == 6 && pass.first_vertex + 6 <= scene.vertices.size());
    const Vertex &first = scene.vertices[pass.first_vertex];
    CHECK(first.x == 10.0f && first.y == 100.0f && first.z == 1800.0f && first.s == 1.0f);
    CHECK(scene.vertices[pass.first_vertex + 3].s == -1.0f);
    CHECK(std::fabs(pass.darken - 0.625f) < 1e-6f && pass.tint[0] == 0.0f);
    CHECK(pass.offset[0] == 1728.0f && pass.offset[1] == 1824.0f);
    CHECK(pass.scissor[2] == 639 && pass.scissor[3] == 447);
    CHECK(pass.depth_scale == 1.0f / 65535.0f);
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
}

int main() {
    test_model_batch();
    test_billboards();
    test_flat();
    test_model_animation();
    test_turn_screen_points();
    test_shadow_box();
    test_shadow_watch();
    test_shadows_from_records();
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
    test_records_between();
    test_off_picture();
    test_budget();
    test_pull();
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
