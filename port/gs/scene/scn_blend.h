// The GS's alpha blending (ALPHA: (A - B) * C >> 7 + D, GS User's Manual 3.4.11) as the GPU's: the source's part
// worked out in the shader, the destination's by the blend unit. Written as Cs * ks + Cd * kd, each k a sum of C,
// -C, 1 or 0; the shader outputs Cs * |ks| (C is As or FIX, known there), the blend unit adds or subtracts Cd * kd,
// with the factor C given as the shader's second output's alpha (dual-source blending).
//
// Not the GPU's: kd of 1 + C or 1 - 2C and so on (none is meant by a game), C = Ad (the destination's alpha),
// and the GS's own rounding (it truncates after each step). Those draw approximately: exact is false.
#pragma once

#include <cstdint>

namespace scn {

enum class SourceScale : uint8_t {
    zero,       // Cs * 0
    one,        // Cs
    c,          // Cs * C
    one_minus_c // Cs * (1 - C)
};
enum class DestFactor : uint8_t { zero, one, c, one_minus_c };
enum class BlendOp : uint8_t {
    add,             // S + Cd * kd
    subtract,        // S - Cd * kd
    reverse_subtract // Cd * kd - S
};
// What C is
enum class BlendC : uint8_t { source_alpha, dest_alpha, fix };

struct BlendChoice {
    bool enable = false;
    SourceScale source = SourceScale::one;
    DestFactor dest = DestFactor::zero;
    BlendOp op = BlendOp::add;
    BlendC c = BlendC::source_alpha;
    bool exact = true;

    bool operator==(const BlendChoice &) const = default;
};

// The blend for ALPHA's value (A, B, C, D and FIX: the GS's bits), when the primitive blends
BlendChoice choose_blend(uint64_t alpha);
BlendChoice choose_blend(uint32_t a, uint32_t b, uint32_t c, uint32_t d);

} // namespace scn
