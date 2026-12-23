// Compare the static file decoder to a real GS-layout upload, CLUT load and texture read.
#include "port/model_texture.h"
#include "scn_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)

using Bytes = std::vector<uint8_t>;

void put(Bytes &b, size_t i, uint32_t v) {
    std::memcpy(&b[i], &v, 4);
}

uint32_t word(const uint8_t *b, size_t i) {
    uint32_t v;
    std::memcpy(&v, b + i, 4);
    return v;
}

uint32_t transfer(Bytes &b, uint32_t w, uint32_t h, uint32_t bits) {
    uint32_t at = static_cast<uint32_t>(b.size()), n = w * h * bits / 128;
    b.resize(at + 128 + n * 16);
    put(b, at, 0x60000007 + n);
    put(b, at + 28, 0x51000006 + n);
    put(b, at + 32, 4);
    put(b, at + 36, 0x10000000);
    put(b, at + 40, 14);
    put(b, at + 56, 0x3F);
    put(b, at + 72, 0x51);
    put(b, at + 80, w);
    put(b, at + 84, h);
    put(b, at + 88, 0x52);
    put(b, at + 104, 0x53);
    put(b, at + 112, 0x8000 + n);
    put(b, at + 116, 0x08000000);
    for (uint32_t i = 0; i < n * 16; ++i) {
        b[at + 128 + i] = static_cast<uint8_t>(i * 53 + (i >> 8));
    }
    return at;
}

bool matches(const uint8_t *table, uint32_t index, const PortModelTexture &t) {
    static scn::Memory mem;
    const uint8_t *entry = table + 16 + index * 80;
    auto f = scn::texture_format(t.tex0, 0);
    f.tbp = 32;
    f.tbw = std::max(2u, f.width / 64);
    std::vector<uint32_t> whole, part, out;
    auto send = [&](uint32_t off, uint64_t psm, uint64_t base, uint64_t stride) {
        const uint8_t *p = table + off;
        uint64_t size = word(p, 80) | uint64_t{word(p, 84)} << 32;
        uint64_t copy = psm << 56 | base << 32 | stride << 48;
        mem.upload(copy, 0, size, {p + 128, scn::Memory::upload_bytes(copy, size)}, whole, part);
    };
    send(word(entry, 8), f.psm, f.tbp, f.tbw);
    if (scn::is_palette(f.psm)) {
        send(word(entry, 36), f.cpsm, 0, 1);
        mem.load_clut(t.tex0 & ~(0x3FFFull << 37), 0);
    }
    mem.decode(f, out);
    return t.width == f.width && t.height == f.height && std::equal(out.begin(), out.end(), t.rgba);
}

void check_format(uint32_t psm) {
    Bytes table(96);
    uint64_t tex0 = uint64_t{psm} << 20 | 7ull << 26 | 6ull << 30;
    put(table, 0, 0x58495454);
    put(table, 8, 1);
    put(table, 16 + 44, psm << 24);
    put(table, 16 + 8, transfer(table, 128, 64, psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32));
    if (psm) {
        put(table, 16 + 36, transfer(table, psm == 0x13 ? 16 : 8, psm == 0x13 ? 16 : 2, 32));
    }
    put(table, 4, static_cast<uint32_t>(table.size()));
    const auto *t = port_model_texture(4, table.data(), table.size(), 0, tex0);
    CHECK(t && matches(table.data(), 0, *t));
    if (!t) {
        return;
    }
    Bytes moved = table;
    CHECK(port_model_texture(4, moved.data(), moved.size(), 0, tex0) == t);
    const auto *other = port_model_texture(6, table.data(), table.size(), 0, tex0);
    CHECK(other && t->key == other->key);
    uint32_t old_pixel = t->rgba[0];
    port_model_texture_replace(4);
    for (size_t i = table.size() - (psm == 0x13 ? 1024 : psm == 0x14 ? 64 : 128 * 64 * 4); i < table.size(); i++) {
        table[i] ^= 0xFF;
    }
    auto *next = port_model_texture(4, table.data(), table.size(), 0, tex0);
    port_model_texture_frame();
    CHECK(next && next->key != t->key && next->rgba[0] != old_pixel);
    CHECK(t->rgba[0] == old_pixel); // a draw already queued retains the previous texture
    port_model_texture_replace(4);
    CHECK(!port_model_texture(4, table.data(), table.size() - 1, 0, tex0));
    CHECK(!port_model_texture(4, table.data(), table.size(), 1, tex0));
    CHECK(!port_model_texture(256, table.data(), table.size(), 0, tex0));
    if (psm) {
        CHECK(!port_model_texture(4, table.data(), table.size(), 0, tex0 | 2ull << 51)); // TEXA dependent
        CHECK(!port_model_texture(4, table.data(), table.size(), 0, tex0 | 1ull << 55)); // CSM2
    }
    put(table, 96 + 80, 64); // transfer width differs
    CHECK(!port_model_texture(4, table.data(), table.size(), 0, tex0));
    put(table, 16 + 8, UINT32_MAX);
    CHECK(!port_model_texture(4, table.data(), table.size(), 0, tex0));
    port_model_texture_clear();
}
void generated_images() {
    uint32_t pixels[256]{};
    pixels[0] = 0x80123456u;
    const auto *light = port_model_light_map(pixels);
    CHECK(light && light->kind == PORT_TEXTURE_LIGHT_MAP && light->width == 16);
    CHECK(port_model_light_map(pixels) == light);
    pixels[0] = 0x80776655u;
    const auto *next = port_model_light_map(pixels);
    CHECK(next && light && light->key != next->key && light->rgba[0] == 0x80123456u);

    // Scroll by one texel, then blend the left two pixels of another layer at 50%.
    uint32_t source[] = {0x80102030u, 0x80405060u, 0x80708090u, 0x80A0B0C0u};
    PortModelTexture tex{0, 1ull << 34, 4, 1, source, PORT_TEXTURE_FILE};
    PortTextureLayer layer{&tex, 0x80808080u, 0, 0, 1, 2, 1, 64, 0, 0};
    port_texture_animation_begin(3, tex.tex0, 4, 1);
    port_texture_animation_rect(&layer, 0, 0, 4, 1, 16, 0, 80, 16);
    layer.blend = 1;
    port_texture_animation_rect(&layer, 0, 0, 2, 1, 0, 0, 32, 16);
    CHECK(port_texture_animation_end());
    const auto *animated = port_model_texture_resident(3);
    CHECK(animated && animated->kind == PORT_TEXTURE_ANIMATED);
    CHECK(animated && animated->rgba[0] == 0x80283848u && animated->rgba[3] == source[0]);
    port_model_texture_frame();
    CHECK(!port_model_texture_resident(3));
    layer.blend = 0;
    layer.linear = 1;
    port_texture_animation_begin(3, tex.tex0, 4, 1);
    port_texture_animation_rect(&layer, 0, 0, 4, 1, 8, 8, 72, 24);
    CHECK(port_texture_animation_end());
    const auto *fresh = port_model_texture_resident(3);
    CHECK(fresh && std::equal(source, source + 4, fresh->rgba));
    CHECK(fresh && animated && fresh->key != animated->key && animated->rgba[3] == source[0]);
    // A state load invalidates both scratch caches, even if the slot and source addresses recur.
    port_model_texture_clear();
    CHECK(!port_model_texture_resident(3));
    pixels[0] = 0x80010203u;
    CHECK(port_model_light_map(pixels)->rgba[0] == pixels[0]);
    port_texture_animation_begin(3, tex.tex0, 4, 1);
    layer.source = nullptr;
    port_texture_animation_rect(&layer, 0, 0, 4, 1, 8, 8, 72, 24);
    CHECK(!port_texture_animation_end() && !port_model_texture_resident(3));
    port_model_texture_clear();
}

void special_palettes() {
    Bytes table(96);
    put(table, 0, 0x58495454);
    put(table, 8, 1);
    put(table, 16 + 44, 0x14u << 24);
    put(table, 16 + 52, 2u << 24);
    put(table, 16 + 8, transfer(table, 8, 8, 4));
    auto palette = transfer(table, 8, 2, 16);
    put(table, 16 + 36, palette);
    put(table, palette + 128, 0x00007C1F);
    put(table, 4, static_cast<uint32_t>(table.size()));
    uint64_t tex0 = 0x14ull << 20 | 3ull << 26 | 3ull << 30 | 2ull << 51;
    CHECK(!port_model_texture(0, table.data(), table.size(), 0, tex0 | (1ull << 34)));
    const auto *tex = port_model_texture(0, table.data(), table.size(), 0, tex0);
    CHECK(tex && tex->kind == PORT_TEXTURE_PALETTE16 && tex->rgba[0] == 0x80F800F8u);
    port_model_texture_clear();
    put(table, 16 + 36, 0);
    put(table, 16 + 52, 0);
    CHECK(!port_model_texture(0, table.data(), table.size(), 0, 0x14ull << 20));
    std::memcpy(table.data() + 16, "A_NULL", 7);
    const auto *empty = port_model_texture(0, table.data(), table.size(), 0, 0x14ull << 20);
    CHECK(empty && empty->kind == PORT_TEXTURE_EMPTY && empty->rgba[0] == 0);
    port_model_texture_clear();
}
} // namespace

int main() {
    generated_images();
    special_palettes();
    check_format(0);
    check_format(0x13);
    check_format(0x14);
    if (!failures) {
        std::puts("model_texture: ok");
    }
    return failures != 0;
}
