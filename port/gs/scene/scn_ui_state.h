// The GS state a 2D draw inherits without the game having chosen it (the blend or the wrapping of whatever was drawn
// before: another after a load, a death or a return to the title) against what the draw's own record says. Where the two
// cannot be told apart in the picture, or only by a texel's filtering at a sprite's very edge, the record stands.
//
// Header only, no state.
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

#include "gs_front.h"

namespace scn {

// ALPHA's equation, its fixed factor apart: over what is there by the source's alpha, or in its place
inline constexpr uint32_t alpha_over = 0x44, alpha_replace = 0x88;

// An untextured draw of alpha 1 (0x80) covers what is there by either equation
inline bool covers_alike(std::span<const GsVertex> corners, uint32_t record, uint32_t inherited) {
    const auto covers = [](uint32_t equation) { return equation == alpha_over || equation == alpha_replace; };
    return covers(record) && covers(inherited) &&
           std::all_of(corners.begin(), corners.end(), [](const GsVertex &v) { return v.rgba >> 24 == 0x80; });
}

// A sprite read from within its texture: repeated or clamped, only the filter's reach past the edge differs
inline bool within_texture(std::span<const GsVertex> corners, uint32_t width, uint32_t height) {
    return std::all_of(corners.begin(), corners.end(), [=](const GsVertex &v) {
        return (v.uv & 0xFFFF) <= width * 16 && v.uv >> 16 <= height * 16;
    });
}

} // namespace scn
