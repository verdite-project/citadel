// The game's whole-screen clears (PORT_LAYER_CLEAR and _DEPTH, Builder::screen_layer), known as such: what is drawn
// or copied only to be cleared is left out. A frame begins with three (the game's, one after another), and a picture
// between draws the frame into images of its own, which need not start as copies of what the clear covers.
//
// Header only, no state.
#pragma once

#include <vector>

#include "scn_scene.h"

namespace scn {

// Whether the draw writes every pixel of its depth, and of its colour unless it writes none, whatever was there
inline bool clears_all(const Draw &d) {
    return d.constants.flags == DRAW_SCREEN_CLEAR && d.shown == Shown::always && !d.pipeline.blend.enable &&
           d.pipeline.depth_test && d.pipeline.depth_compare == 1 && d.pipeline.depth_write &&
           (d.pipeline.colour_mask == 0xF || d.pipeline.colour_mask == 0) && d.scissor[0] <= 0 && d.scissor[1] <= 0 &&
           static_cast<float>(d.scissor[2] + 1) >= d.constants.target_size[0] &&
           static_cast<float>(d.scissor[3] + 1) >= d.constants.target_size[1];
}

// Whether nothing is left of the clear `before` once `after`, the next draw, is drawn
inline bool clears_over(const Draw &before, const Draw &after) {
    return clears_all(before) && clears_all(after) && before.colour == after.colour && before.depth == after.depth &&
           (after.pipeline.colour_mask | before.pipeline.colour_mask) == after.pipeline.colour_mask;
}

// The surfaces the scene clears whole before any other use of them: what they held is never read. Told from the
// clears it begins with, up to the first step of another kind.
inline std::vector<uint32_t> cleared_first(const Scene &scene) {
    std::vector<uint32_t> cleared;
    for (const Step &step : scene.steps) {
        if (step.kind != Step::Kind::draw || !clears_all(scene.draws[step.index])) {
            break;
        }
        const Draw &d = scene.draws[step.index];
        cleared.push_back(d.depth);
        if (d.pipeline.colour_mask != 0) {
            cleared.push_back(d.colour);
        }
    }
    return cleared;
}

} // namespace scn
