// The skeletons of a frame's models, and where their joints are between two frames. Each joint is moved in its
// parent's space, as the game animates it, and put back on the parent where that is by then: a hand stays on its arm
// through a swing. Moved on its own in the world it would cut the corner of the arc and come off the wrist.
//
// The joints on the root (joint 0, which nothing is drawn by) are moved on their own: no seam shows there, and the
// root of the player's arms turns with the view while the joints on it turn back, which would not cancel out between.
//
// No Vulkan, no state: any thread.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "port/draw_record.h"
#include "scn_pose.h"

namespace scn {

// Between two game frames 1/30 s apart. The fastest things of the game move 500 units (its projectiles) and the
// fastest limbs turn half round; a teleport is thousands. Nearer to half a turn there is no telling which way round.
inline constexpr PoseLimits joint_limits = {2.8, 600.0};
// ... when the game has changed to another animation, or gone back in it, without blending into it: a change of pose
// it means to be seen at once (the player's arms as an attack starts). Within these it is as good as none (a walk
// going round).
inline constexpr PoseLimits new_motion_limits = {0.8, 128.0};

// A copy of a skeleton with its joints
class KeptSkeleton {
public:
    explicit KeptSkeleton(const PortDrawSkeleton &from) : is_(from), joints_(from.joints, from.joints + from.count) {}
    PortDrawSkeleton get() const {
        PortDrawSkeleton out = is_;
        out.joints = joints_.data();
        return out;
    }

private:
    PortDrawSkeleton is_;
    std::vector<PortDrawJoint> joints_;
};

struct Skeleton {
    uint64_t identity; // its model's (PortDrawRecord.identity)
    uint32_t first, count; // in Skeletons::joints
    uint32_t in_view; // 1: the joints are in the view's space (a model fixed to the view), 0: in the world
    uint32_t motion;  // PortDrawSkeleton's
    float motion_s;
    uint32_t unused;
};

// A frame's, by value: they outlive the game's
struct Skeletons {
    std::vector<Skeleton> list;
    std::vector<PortDrawJoint> joints;

    // Its place in the list. view: for a model fixed to the view, the view its joints are kept in; else nullptr
    uint32_t add(const PortDrawSkeleton &skeleton, const PortDrawMatrix *view);
    void clear();
};

struct JointMatrix {
    PortDrawMatrix m;
};

// How the joints of `frame` got there from `before`: worked out once, for all the pictures between the two
class SkeletonMotion {
public:
    SkeletonMotion() = default;
    SkeletonMotion(const Skeletons &before, const Skeletons &frame);

    // Whether the skeleton was in the frame before (of the same model, the nth drawn, the same joints)
    bool known(uint32_t skeleton) const { return skeleton < known_.size() && known_[skeleton]; }
    // Of at()'s, the ones of ModelMotion::skeleton (1 + the skeleton): empty when it was not in the frame before
    std::span<const JointMatrix> joints_of(std::span<const JointMatrix> at, uint32_t number) const;
    // Every joint of the frame's Skeletons::joints t of the way (0 to 1); a joint that jumped is where the frame has it
    // on its parent. Those of a skeleton not known are where the frame has them.
    std::vector<JointMatrix> at(double t) const;

private:
    enum class Kind : uint8_t { still, moved, jumped };
    struct Joint {
        Kind kind;
        bool free;       // moved in the world
        bool far;        // on its parent, further from where it was than new_motion_limits
        uint32_t parent; // in joints_, before this one; its own: on none
        Pose from, to;   // moved: on the parent, or in the world when free
        Affine placed;   // jumped: where the frame has it, likewise; still: in the world
        Affine hung;     // where the frame has it on its parent, when it is on one
    };

    void connect(std::span<const PortDrawJoint> before, std::span<const PortDrawJoint> frame, uint32_t first);
    void cut_poses(const Skeleton &skeleton);

    std::vector<Joint> joints_;
    std::vector<JointMatrix> last_; // where the frame has them
    std::vector<uint8_t> known_;
    std::vector<Skeleton> list_; // the frame's
};

} // namespace scn
