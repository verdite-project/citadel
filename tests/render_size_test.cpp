#include <array>
#include <cstdio>

#include "scn_render_size.h"

namespace {

bool check_axis(uint32_t size, uint32_t numerator, uint32_t denominator) {
    const scn::RasterScale scale{numerator, numerator, denominator, denominator};
    for (uint32_t logical = 0; logical < size; ++logical) {
        uint32_t start = scale.width(logical), end = scale.width(logical + 1);
        if (start >= end || scale.height(logical) != start || scale.height(logical + 1) != end) {
            return false;
        }
        for (uint32_t pixel = start; pixel < end; ++pixel) {
            // scn_fill.frag inverts the same mapping scn_spill.comp uses to select the first pixel.
            if (uint64_t{pixel} * denominator / numerator != logical) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

int main() {
    const std::array sizes{scn::RasterScale{640, 448, 640, 448}, scn::RasterScale{1365, 769, 640, 448},
                           scn::RasterScale{3840, 2160, 640, 448}, scn::RasterScale{6, 4, 1, 1}};
    for (const auto &scale : sizes) {
        if (!check_axis(640, scale.x, scale.dx) || !check_axis(512, scale.y, scale.dy) ||
            scale.width(scale.dx) != scale.x || scale.height(scale.dy) != scale.y) {
            std::fprintf(stderr, "Invalid raster scale %u/%u x %u/%u\n", scale.x, scale.dx, scale.y, scale.dy);
            return 1;
        }
    }
    return 0;
}
