#include <algorithm>
#include <array>
#include <cstdio>

#include "scn_model_mips.h"

using scn::model_cutout_mips;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    return r | (g << 8) | (b << 16) | (a << 24);
}

void test_cutout() {
    std::array<uint32_t, 16> base;
    base.fill(rgba(0, 0, 255, 0));
    for (size_t i : {0u, 2u, 8u, 10u}) {
        base[i] = rgba(255, 0, 0, 128);
    }
    for (uint8_t ref : std::array<uint8_t, 6>{0, 1, 17, 33, 65, 128}) {
        auto mips = model_cutout_mips(base, 4, 4, ref);
        CHECK(mips.size() == 5);
        for (uint32_t pixel : mips) {
            CHECK((pixel & 0x00ffffffu) == 255); // invisible blue does not bleed into red
            CHECK((pixel >> 24) <= 128);
        }
        if (ref == 0) {
            CHECK(std::all_of(mips.begin(), mips.end(), [](uint32_t p) { return (p >> 24) == 32; }));
        } else {
            CHECK(std::count_if(mips.begin(), mips.begin() + 4,
                                [ref](uint32_t p) { return (p >> 24) >= ref; }) == 1);
            CHECK((mips[4] >> 24) < ref);
            CHECK(mips == model_cutout_mips(base, 4, 4, ref));
        }
    }
}

void test_alpha_scale() {
    const std::array base{rgba(255, 0, 0, 255), rgba(0, 255, 0, 64), rgba(0, 0, 255, 0), rgba(0, 0, 255, 0)};
    auto mips = model_cutout_mips(base, 2, 2, 0);
    CHECK(mips.size() == 1);
    CHECK(mips[0] == rgba(170, 85, 0, 80));
    const std::array opaque{rgba(3, 5, 7, 128), rgba(3, 5, 7, 128)};
    mips = model_cutout_mips(opaque, 2, 1, 65);
    CHECK(mips[0] == opaque[0]);
}

void test_odd_dimensions() {
    std::array<uint32_t, 15> base;
    for (uint32_t y = 0; y < 5; ++y) {
        for (uint32_t x = 0; x < 3; ++x) {
            base[y * 3 + x] = rgba(y * 40, x * 50, 0, 128);
        }
    }
    const auto mips = model_cutout_mips(base, 3, 5, 65);
    const std::vector expected{rgba(32, 50, 0, 128), rgba(128, 50, 0, 128), rgba(80, 50, 0, 128)};
    CHECK(mips == expected);
    CHECK(model_cutout_mips(base, 5, 5, 65).empty());
    CHECK(model_cutout_mips({}, 0, 0, 65).empty());
    CHECK(model_cutout_mips(std::span(base).first(1), 1, 1, 65).empty());
}

} // namespace

int main() {
    test_cutout();
    test_alpha_scale();
    test_odd_dimensions();
    return failures != 0;
}
