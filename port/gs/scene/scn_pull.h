// The scene renderer's pictures between by pull (docs/SCENE_RENDERER.md, "Pictures at their times"): Holyland's
// port/gs/pc/pcr_pull.h (its docs/plans/pull-pacing.md). The renderer's thread makes a picture between whenever the
// GPU has room for it, as a game's renderer draws whenever it can, and of the moments offered it draws the one its
// picture will be shown nearest to. Nothing is left out for what it is predicted to cost, nothing held back to leave
// room for another picture, nothing retried: a GPU too slow for every moment offered shows as many as it draws. A
// vblank's own picture that shows a new game frame is always made, and comes first: while the renderer is behind the
// game's vblanks the others are not (gives_way), so that a GPU with no time to spare runs the game at the speed it has
// at 30 pictures a second, and not slowed down to wait for more pictures than it can draw.
//
// What is still estimated is only when a picture begun now is ready (scn_budget.h): it says which moment to draw,
// and how late to begin it. It never says whether one is drawn.
//
// Header only.
#pragma once

#include <algorithm>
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

// The most vblanks sent to the renderer behind the one it is at while it makes pictures of no new game frame: the one
// the game, which runs up to a vblank ahead, has sent early. With one more the renderer is behind.
inline constexpr uint64_t vblanks_waiting_most = 1;

inline constexpr bool gives_way(uint64_t vblanks_waiting) {
    return vblanks_waiting > vblanks_waiting_most;
}

// Whether pictures moved between the game's frames are worth making at all (Holyland's BetweenRest). Where about half
// of them give way, what is shown is uneven and the game still slowed, as at 60 and more a game frame costs two
// drawings: so they rest, and each game frame is drawn once and shown as it is, as at 30. After a rest they are tried
// again; a rest needed again soon is twice as long. Told of each vblank that shows no new frame. All in
// port_wall_seconds. One thread's.
class BetweenRest {
public:
    static constexpr double window_s = 0.5; // (judged over)
    static constexpr double first_rest_s = 1.0, most_rest_s = 16.0;
    static constexpr double held_s = 4.0; // (tried this long without a rest: the next is a first one)

    bool resting(double now_s) const {
        return now_s < until_s_;
    }

    // A vblank with no new frame came: its picture made, or left out as the renderer was behind
    void vblank(double now_s, bool left_out) {
        if (resting(now_s)) {
            return;
        }
        if (from_s_ < until_s_ || now_s - from_s_ > 2 * window_s) {
            start(now_s); // (the first since a rest, or in a while)
        }
        seen_++;
        left_out_ += left_out ? 1 : 0;
        if (now_s - from_s_ < window_s) {
            return;
        }
        if (left_out_ * 2 >= seen_) {
            rest_s_ = now_s - until_s_ > held_s ? first_rest_s : std::min(rest_s_ * 2, most_rest_s);
            until_s_ = now_s + rest_s_;
        } else {
            start(now_s);
        }
    }

private:
    void start(double now_s) {
        from_s_ = now_s;
        seen_ = left_out_ = 0;
    }

    double from_s_ = -1.0, until_s_ = 0.0, rest_s_ = first_rest_s;
    unsigned seen_ = 0, left_out_ = 0;
};

} // namespace scn
