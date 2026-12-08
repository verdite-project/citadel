// The scene renderer's pictures' costs (docs/SCENE_RENDERER.md, "Pictures at their times"): Holyland's
// port/gs/pc/pcr_budget.h, what pull pacing still uses of it (its docs/plans/pull-pacing.md: "the prediction is now
// used only to choose which moment to draw and when to begin it, never whether to draw"). The renderer's thread
// times each picture it makes for the window: from begun to submitted (cpu) and its GPU work (gpu, its timestamps);
// from the last few of each kind it says when a picture begun now is ready, the GPU's work queued before it counted.
//
// Header only, no Vulkan, no globals, no locks (the renderer's thread's).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace scn {

// What a picture made for the window is, as it is timed
enum class PictureKind : uint8_t {
    frame,   // a vblank's own picture: its scene, or the picture between it shows
    between, // a picture between at a phase after a vblank's own (above 60 a second)
};
inline constexpr size_t picture_kinds = 2;

// The last few times of one kind, and a high percentile of them: a picture costs more at times (the view, a load),
// and one begun on the mean would be late every other time
class RecentTimes {
public:
    static constexpr size_t kept = 32;
    static constexpr double percentile = 0.9;

    explicit RecentTimes(double start_s) : high_s_(start_s) {}

    void add(double seconds) {
        if (!(seconds >= 0)) {
            return; // (not a time: NaN or negative)
        }
        times_[next_] = seconds;
        next_ = (next_ + 1) % kept;
        count_ += count_ < kept ? 1 : 0;
        std::array<double, kept> sorted = times_;
        auto end = sorted.begin() + static_cast<std::ptrdiff_t>(count_);
        auto at = sorted.begin() + static_cast<std::ptrdiff_t>(percentile * static_cast<double>(count_ - 1) + 0.5);
        std::nth_element(sorted.begin(), at, end);
        high_s_ = *at;
    }

    double high_s() const { return high_s_; }
    size_t count() const { return count_; }

private:
    std::array<double, kept> times_{};
    size_t next_ = 0, count_ = 0;
    double high_s_;
};

class PictureBudget {
public:
    static constexpr double start_cpu_s = 0.002; // before any is measured
    static constexpr double start_gpu_s = 0.004;
    static constexpr double margin = 1.1;      // the high percentile, this many times over
    static constexpr double slack_s = 0.0008;  // the wait's waking late, and the hand-out after the submit

    // A picture of kind made: cpu_s from begun to submitted, gpu_s its own GPU time
    void made(PictureKind kind, double cpu_s, double gpu_s) {
        cpu_[static_cast<size_t>(kind)].add(cpu_s);
        gpu_[static_cast<size_t>(kind)].add(gpu_s);
    }

    double cpu_s(PictureKind kind) const { return cpu_[static_cast<size_t>(kind)].high_s() * margin; }
    double gpu_s(PictureKind kind) const { return gpu_[static_cast<size_t>(kind)].high_s() * margin; }
    size_t measured(PictureKind kind) const { return gpu_[static_cast<size_t>(kind)].count(); }

    // From begun to ready, the GPU idle
    double ready_s(PictureKind kind) const { return cpu_s(kind) + gpu_s(kind) + slack_s; }

    // The soonest a picture of kind shown at shown_s is begun
    double begin_at_s(PictureKind kind, double shown_s) const { return shown_s - ready_s(kind); }

    // When a picture of kind begun at now_s is done, the GPU busy with the work before it until gpu_free_s (0, or a
    // time before now_s: idle)
    double done_s(PictureKind kind, double now_s, double gpu_free_s) const {
        return std::max(now_s + cpu_s(kind), gpu_free_s) + gpu_s(kind);
    }

private:
    std::array<RecentTimes, picture_kinds> cpu_{RecentTimes(start_cpu_s), RecentTimes(start_cpu_s)};
    std::array<RecentTimes, picture_kinds> gpu_{RecentTimes(start_gpu_s), RecentTimes(start_gpu_s)};
};

// The GPU's work submitted and not seen done, as predicted: when it will be done with all of it. The renderer adds
// each submission as it makes it, and says when each is seen done (in order).
class GpuQueueTime {
public:
    // A submission at submit_s, gpu_s of the GPU's own work predicted
    void submitted(uint64_t serial, double submit_s, double gpu_s) {
        until_s_ = std::max(until_s_, submit_s) + gpu_s;
        last_submitted_ = serial;
    }

    // Submission serial seen done at done_s: with nothing after it in flight, the GPU idle from then
    void done(uint64_t serial, double done_s) {
        last_done_ = serial;
        if (serial == last_submitted_) {
            until_s_ = done_s;
        }
    }

    // When the GPU is done with the work submitted (0: all seen done)
    double free_s() const { return last_done_ == last_submitted_ ? 0 : until_s_; }

    uint64_t in_flight() const { return last_submitted_ - last_done_; }

private:
    double until_s_ = 0;
    uint64_t last_submitted_ = 0, last_done_ = 0;
};

} // namespace scn
