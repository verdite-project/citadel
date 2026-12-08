// The scene renderer's pictures between by pull (docs/SCENE_RENDERER.md, "Pictures at their times"): Holyland's
// port/gs/pc/pcr_pull.h (its docs/plans/pull-pacing.md). The renderer's thread makes a picture between whenever the
// GPU has room for it, as a game's renderer draws whenever it can, and of the moments offered it draws the one its
// picture will be shown nearest to. Nothing is left out for what it is predicted to cost, nothing held back to leave
// room for another picture, nothing retried: a GPU too slow for every moment offered shows as many as it draws. A
// vblank's own picture is always made.
//
// What is still estimated is only when a picture begun now is ready (scn_budget.h): it says which moment to draw,
// and how late to begin it. It never says whether one is drawn.
//
// Header only, no state.
#pragma once

#include <cstdint>

namespace scn {

// The most pictures in flight on the GPU when the renderer begins a picture between: one, the picture before it.
// More queued would each wait for the one before, shown later than the moment they were drawn for.
inline constexpr uint64_t pull_in_flight_most = 1;

// What the renderer does with a picture between it has taken
enum class PullChoice : uint8_t {
    make,         // drawn now
    passed,       // its moment has gone: it would show the past
    later_nearer, // the moment offered after it is no later than this one would be ready: that one is drawn instead
};

// The picture between shown at shown_s, taken at now_s, ready at ready_at_s if begun now (after the GPU's work queued
// before it: PictureBudget::done_s); next_shown_s the next picture between offered behind it (0: none). All in
// port_wall_seconds.
inline PullChoice pull_choice(double now_s, double shown_s, double ready_at_s, double next_shown_s) {
    if (shown_s <= now_s) {
        return PullChoice::passed;
    }
    if (next_shown_s > shown_s && next_shown_s <= ready_at_s) {
        return PullChoice::later_nearer;
    }
    return PullChoice::make;
}

} // namespace scn
