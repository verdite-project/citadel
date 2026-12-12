// Instant mouse look's hand, taken a steady time before each picture is shown (port/include/port/mouse_lead.h):
// Holyland's TurnLead (its port/gs/pc/pcr_late.h). The renderer's thread turns each picture of the player's view to
// the mouse's hand as it begins it, a little before the picture is shown; the hand it can have then is the newest
// reading, which the game's thread takes every half millisecond as it waits and works (port_window_read_motion),
// but not in a long stretch of the game's own code with no kernel call. Taken at a time that changed from picture to picture, the turn's lag would change with it, and the
// view would shake while the mouse turns evenly; taken a fixed 33 ms before (until 2026-12-12), every turn showed that
// late. So it is taken lead_s() before the picture is shown: toward the time before the picture that nearly every
// newest reading was taken by (a high percentile of the last few), moving only a little a picture.
//
// Header only, no locks (the renderer's thread's), no globals.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

namespace scn {

class TurnLead {
public:
    static constexpr size_t taken_kept = 256;
    static constexpr size_t look_every = 32;
    static constexpr double taken_percentile = 0.99;
    static constexpr double start_s = 0.01;
    static constexpr double most_s = 0.05;    // (a hitch does not hold the hand back for long)
    static constexpr double step_s = 0.00002; // a picture (2.3 ms a second at 116 a second; a fifth of a pixel's turn)

    // A picture turned when the newest reading of the hand was before_s before it is shown. One more than most_s
    // before is not counted (Citadel's, not Holyland's, which holds it to most_s): the mouse was not being read (let go,
    // a menu, a pause), and how old its last reading is says nothing of how late the readings come.
    void turned(double before_s) {
        if (!(before_s <= most_s)) {
            return;
        }
        taken_[next_] = std::max(before_s, 0.0);
        next_ = (next_ + 1) % taken_kept;
        count_ += count_ < taken_kept ? 1 : 0;
        if (count_ >= look_every && next_ % look_every == 0) {
            std::array<double, taken_kept> sorted = taken_;
            auto end = sorted.begin() + static_cast<std::ptrdiff_t>(count_);
            auto at = sorted.begin() + static_cast<std::ptrdiff_t>(taken_percentile * static_cast<double>(count_ - 1));
            std::nth_element(sorted.begin(), at, end);
            target_s_ = *at;
        }
        lead_s_ += std::clamp(target_s_ - lead_s_, -step_s, step_s);
    }

    // The hand is taken this long before the picture is shown
    double lead_s() const { return lead_s_; }

private:
    std::array<double, taken_kept> taken_{};
    size_t next_ = 0, count_ = 0;
    double lead_s_ = start_s, target_s_ = start_s;
};

} // namespace scn
