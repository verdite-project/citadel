// port/gs/scene/scn_ui_state.h: which inherited GS state leaves a 2D draw's picture as its record has it
#include "scn_ui_state.h"

#include <array>
#include <cstdio>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #x); ++failures; } } while (0)

std::array<GsVertex, 3> coloured(uint32_t a, uint32_t b, uint32_t c) {
    std::array<GsVertex, 3> v{};
    v[0].rgba = a;
    v[1].rgba = b;
    v[2].rgba = c;
    return v;
}

std::array<GsVertex, 3> sampled(uint32_t u, uint32_t v) { // a triangle from the texture's corner to u v, in texels
    std::array<GsVertex, 3> out{};
    out[1].uv = u * 16;
    out[2].uv = u * 16 | (v * 16) << 16;
    return out;
}
} // namespace

int main() {
    const auto black = coloured(0x80000000, 0x80000000, 0x80000000);
    CHECK(scn::covers_alike(black, 0x44, 0x88) && scn::covers_alike(black, 0x88, 0x44));
    CHECK(!scn::covers_alike(black, 0x44, 0x48)); // added to what is there
    CHECK(!scn::covers_alike(coloured(0x80000000, 0x7F000000, 0x80000000), 0x44, 0x88)); // a corner lets it through
    CHECK(!scn::covers_alike(coloured(0, 0, 0), 0x44, 0x88));

    CHECK(scn::within_texture(sampled(256, 128), 256, 128));
    CHECK(!scn::within_texture(sampled(257, 128), 256, 128)); // tiled across
    CHECK(!scn::within_texture(sampled(256, 129), 256, 128));
    if (failures == 0) {
        std::puts("ui_state: ok");
    }
    return failures != 0;
}
