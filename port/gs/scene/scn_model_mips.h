#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace scn {

// Box-filter a native cutout texture, weighting RGB by alpha (128 is opaque). Return the packed RGBA8 texels
// of levels 1 through 1 x 1 in order, with red in the low byte. Each level preserves the fraction of level 0
// texels passing the test to the nearest representable texel count. alpha_ref is the first passing alpha byte
// (1 for alpha > 0). Pass 0 to keep the box-filtered alpha. Level 0 is supplied separately to the GPU.
std::vector<uint32_t> model_cutout_mips(std::span<const uint32_t> rgba, uint32_t width, uint32_t height,
                                        uint8_t alpha_ref);

} // namespace scn
