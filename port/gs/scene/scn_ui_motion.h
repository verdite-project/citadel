#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace scn {

struct Vertex;

// A 2D piece as drawn. identity: the game's own name for it, or 0 where it has none (text, cursors, list rows):
// then it is found again by what it shows and its place in the drawing order.
struct UiInstance {
    uint64_t identity, texture;
    uint32_t first, count, variant;
};

struct FrameUi {
    std::vector<UiInstance> instances;
    std::vector<Vertex> vertices;
};

// A piece of the frame (an index into its instances) and the same piece in the frame before
struct UiPair {
    uint32_t before, current;
};

// A piece the frame before did not have (it came in at the screen's edge), and how the piece nearest it moved, pixels:
// a number is not seen away from its panel
struct UiCarried {
    uint32_t current;
    float x, y;
};

struct UiMotion {
    std::vector<UiPair> pairs;
    std::vector<UiCarried> carried;
};

FrameUi keep_ui_motion(std::span<const UiInstance> instances, std::span<const Vertex> vertices);

// The pieces found in both frames, close enough together to have moved, and the others beside one that moved. One that
// cannot be told from another is not paired.
UiMotion find_ui_motion(const FrameUi &before, std::span<const UiInstance> instances, std::span<const Vertex> vertices);

// The pieces' corners, and the paired ones' colours, taken to t, from the frame before (0) to the frame (1). Returns how
// many changed.
uint32_t apply_ui_motion(const FrameUi &before, const UiMotion &motion, std::span<const UiInstance> instances,
                         std::span<Vertex> vertices, float t);

} // namespace scn
