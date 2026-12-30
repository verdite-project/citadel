// STA_MOTION_CHECK=1 (developers): whether the poses made between two game frames are the ones the game would have
// made there. Of every three frames the outer two are taken as if the middle one had not been drawn; the skeletons
// half way between them are measured against the middle one's, the game's own. Only while one animation runs on at an
// even rate over the three: between two poses the game cuts from one to the other there is none of its own.
//
// No Vulkan. One thread: the caller's.
#pragma once

#include <cstdint>

#include "scn_skeleton.h"

namespace scn {

class MotionCheck {
public:
    // Every model joint that moved more than 1 unit over the three frames
    struct Found {
        uint64_t joints = 0;
        double off = 0;     // units from the game's own place, summed: as made
        double unmade = 0;  // ... and had it stayed where the later frame has it
        uint64_t bones = 0; // of those whose bone has one length in all three frames
        uint64_t stretched = 0; // the bone made more than 1 unit longer or shorter
    };

    void frame(const Skeletons &skeletons, uint64_t vblank);
    const Found &found() const { return found_; }

private:
    void compare(const Skeletons &middle, const Skeletons &last);

    Skeletons first_, middle_;
    uint64_t first_vblank_ = 0, middle_vblank_ = 0;
    Found found_;
};

} // namespace scn
