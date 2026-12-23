#pragma once

#include <cstdint>

namespace scn {

// The fixed-size raster maps the game's 640 x 448 presentation to the requested dimensions. A GS
// pixel begins at ceil(position * ratio), so division by the same ratio recovers its logical index.
struct RasterScale {
    uint32_t x, y, dx, dy;

    uint32_t width(uint32_t logical) const {
        return static_cast<uint32_t>((uint64_t{logical} * x + dx - 1) / dx);
    }

    uint32_t height(uint32_t logical) const {
        return static_cast<uint32_t>((uint64_t{logical} * y + dy - 1) / dy);
    }
};

} // namespace scn
