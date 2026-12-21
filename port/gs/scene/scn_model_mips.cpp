#include "scn_model_mips.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace scn {
namespace {

struct Texel {
    std::array<float, 3> rgb;
    float weight;
    float alpha;
};

Texel unpack(uint32_t rgba) {
    uint32_t alpha = rgba >> 24;
    float weight = static_cast<float>(std::min(alpha, 128u));
    return {{static_cast<float>(rgba & 255u) * weight, static_cast<float>((rgba >> 8) & 255u) * weight,
             static_cast<float>((rgba >> 16) & 255u) * weight}, weight, static_cast<float>(alpha)};
}

uint32_t rounded_byte(float value) {
    return static_cast<uint32_t>(std::clamp(value + 0.5f, 0.0f, 255.0f));
}

uint32_t pack(const Texel &texel) {
    uint32_t rgba = rounded_byte(texel.alpha) << 24;
    if (texel.weight != 0) {
        for (size_t c = 0; c < texel.rgb.size(); ++c) {
            rgba |= rounded_byte(texel.rgb[c] / texel.weight) << (8 * c);
        }
    }
    return rgba;
}

// Express the destination pixel boundaries in source space, with dst_size as the denominator. For odd dimensions
// pixels at the source edges contribute to equally sized destination footprints, including the last column or row.
struct Footprint {
    uint64_t begin, end;
    uint32_t dst_size;

    uint32_t first() const { return static_cast<uint32_t>(begin / dst_size); }
    uint32_t last() const { return static_cast<uint32_t>((end - 1) / dst_size); }
    uint64_t weight(uint32_t i) const {
        uint64_t left = uint64_t{i} * dst_size;
        return std::min(end, left + dst_size) - std::max(begin, left);
    }
};

Footprint footprint(uint32_t i, uint32_t src_size, uint32_t dst_size) {
    uint64_t begin = uint64_t{i} * src_size;
    return {begin, begin + src_size, dst_size};
}

Texel filtered(std::span<const uint32_t> rgba, std::span<const Texel> source, uint32_t width, uint32_t height,
               const Footprint &x, const Footprint &y) {
    Texel sum{};
    for (uint32_t row = y.first(); row <= y.last(); ++row) {
        float wy = static_cast<float>(y.weight(row));
        for (uint32_t col = x.first(); col <= x.last(); ++col) {
            float weight = static_cast<float>(x.weight(col)) * wy;
            size_t i = static_cast<size_t>(row) * width + col;
            Texel texel = source.empty() ? unpack(rgba[i]) : source[i];
            for (size_t c = 0; c < sum.rgb.size(); ++c) {
                sum.rgb[c] += texel.rgb[c] * weight;
            }
            sum.weight += texel.weight * weight;
            sum.alpha += texel.alpha * weight;
        }
    }
    float inverse_area = 1.0f / (static_cast<float>(width) * static_cast<float>(height));
    for (float &channel : sum.rgb) {
        channel *= inverse_area;
    }
    sum.weight *= inverse_area;
    sum.alpha *= inverse_area;
    return sum;
}

// Spread the correction across equally opaque texels without favoring one side of the texture.
uint32_t tie_rank(size_t index) {
    uint32_t i = static_cast<uint32_t>(index);
    i = (i ^ (i >> 16)) * 0x7feb352du;
    i = (i ^ (i >> 15)) * 0x846ca68bu;
    return i ^ (i >> 16);
}

void preserve_coverage(std::span<const Texel> level, std::span<uint32_t> pixels, uint8_t alpha_ref,
                       double coverage) {
    const auto passing = std::count_if(pixels.begin(), pixels.end(),
                                       [alpha_ref](uint32_t pixel) { return (pixel >> 24) >= alpha_ref; });
    size_t target = static_cast<size_t>(std::round(coverage * static_cast<double>(level.size())));
    if (target == static_cast<size_t>(passing)) {
        return;
    }
    const auto eligible = std::count_if(level.begin(), level.end(), [](const Texel &texel) { return texel.alpha > 0; });
    target = std::min(target, static_cast<size_t>(eligible));
    std::vector<size_t> ranked(level.size());
    std::iota(ranked.begin(), ranked.end(), size_t{0});
    if (target > 0 && target < ranked.size()) {
        auto middle = ranked.begin() + static_cast<std::ptrdiff_t>(target);
        std::nth_element(ranked.begin(), middle, ranked.end(), [&](size_t a, size_t b) {
            if (level[a].alpha != level[b].alpha) {
                return level[a].alpha > level[b].alpha;
            }
            return tie_rank(a) < tie_rank(b);
        });
    }
    for (size_t i = 0; i < ranked.size(); ++i) {
        uint32_t &pixel = pixels[ranked[i]];
        uint32_t alpha = pixel >> 24;
        alpha = i < target ? std::max(alpha, uint32_t{alpha_ref}) : std::min(alpha, uint32_t{alpha_ref} - 1);
        pixel = (pixel & 0x00ffffffu) | (alpha << 24);
    }
}

} // namespace

std::vector<uint32_t> model_cutout_mips(std::span<const uint32_t> rgba, uint32_t width, uint32_t height,
                                        uint8_t alpha_ref) {
    if (width == 0 || height == 0 || uint64_t{width} * height != rgba.size()) {
        return {};
    }
    double coverage = 0.0;
    if (alpha_ref != 0) {
        const auto covered = std::count_if(rgba.begin(), rgba.end(),
                                           [alpha_ref](uint32_t pixel) { return (pixel >> 24) >= alpha_ref; });
        coverage = static_cast<double>(covered) / static_cast<double>(rgba.size());
    }
    std::vector<uint32_t> pixels;
    std::vector<Texel> source, level;
    while (width > 1 || height > 1) {
        uint32_t next_w = std::max(1u, width / 2);
        uint32_t next_h = std::max(1u, height / 2);
        size_t count = static_cast<size_t>(next_w) * next_h;
        size_t offset = pixels.size();
        pixels.resize(offset + count);
        level.resize(count);
        for (uint32_t y = 0; y < next_h; ++y) {
            Footprint fy = footprint(y, height, next_h);
            for (uint32_t x = 0; x < next_w; ++x) {
                size_t i = static_cast<size_t>(y) * next_w + x;
                level[i] = filtered(rgba, source, width, height, footprint(x, width, next_w), fy);
                pixels[offset + i] = pack(level[i]);
            }
        }
        if (alpha_ref != 0) {
            preserve_coverage(level, std::span(pixels).subspan(offset), alpha_ref, coverage);
        }
        // Keep the unadjusted filter data for the next level so coverage correction only affects the GPU texels.
        source.swap(level);
        width = next_w;
        height = next_h;
    }
    return pixels;
}

} // namespace scn
