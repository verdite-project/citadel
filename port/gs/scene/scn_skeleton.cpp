#include "scn_skeleton.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <utility>

namespace scn {
namespace {

// A joint on its parent; nullopt when it is on none, or on one that is flat
std::optional<Affine> on_parent(std::span<const PortDrawJoint> joints, uint32_t i, const Affine &world) {
    const uint32_t parent = joints[i].parent;
    if (parent >= i) {
        return std::nullopt;
    }
    const auto above = affine_of(joints[parent].world);
    const auto back = above ? inverse(*above) : std::nullopt;
    return back ? std::optional(times(*back, world)) : std::nullopt;
}

bool same_joints(std::span<const PortDrawJoint> a, std::span<const PortDrawJoint> b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].parent != b[i].parent) {
            return false;
        }
    }
    return true;
}

// Each skeleton by its model and which of that model's it is in the frame
using ByModel = std::map<std::pair<uint64_t, uint32_t>, uint32_t>;

std::pair<uint64_t, uint32_t> next_of(std::map<uint64_t, uint32_t> &seen, uint64_t identity) {
    return {identity, seen[identity]++};
}

ByModel by_model(const Skeletons &skeletons) {
    ByModel out;
    std::map<uint64_t, uint32_t> seen;
    for (uint32_t i = 0; i < skeletons.list.size(); ++i) {
        out.emplace(next_of(seen, skeletons.list[i].identity), i);
    }
    return out;
}

std::span<const PortDrawJoint> kept_joints(const Skeletons &skeletons, const Skeleton &s) {
    return std::span(skeletons.joints).subspan(s.first, s.count);
}

} // namespace

uint32_t Skeletons::add(const PortDrawSkeleton &skeleton, const PortDrawMatrix *view) {
    const std::span from(skeleton.joints, skeleton.count);
    const auto first = static_cast<uint32_t>(joints.size());
    joints.insert(joints.end(), from.begin(), from.end());
    const auto seen_from = view != nullptr ? affine_of(*view) : std::nullopt;
    if (seen_from) {
        for (size_t i = first; i < joints.size(); ++i) {
            if (const auto world = affine_of(joints[i].world)) {
                matrix_of(times(*seen_from, *world), joints[i].world);
            }
        }
    }
    list.push_back({skeleton.identity, first, skeleton.count, seen_from ? 1u : 0u, skeleton.motion, skeleton.motion_s, 0});
    return static_cast<uint32_t>(list.size() - 1);
}

void Skeletons::clear() {
    list.clear();
    joints.clear();
}

SkeletonMotion::SkeletonMotion(const Skeletons &before, const Skeletons &frame)
    : joints_(frame.joints.size()), last_(frame.joints.size()), known_(frame.list.size()),
      list_(frame.list) {
    for (size_t i = 0; i < last_.size(); ++i) {
        std::memcpy(last_[i].m, frame.joints[i].world, sizeof(last_[i].m));
        joints_[i].kind = Kind::still;
    }
    const ByModel earlier = by_model(before);
    std::map<uint64_t, uint32_t> seen;
    for (size_t i = 0; i < frame.list.size(); ++i) {
        const Skeleton &to = frame.list[i];
        const auto found = earlier.find(next_of(seen, to.identity));
        if (to.identity == 0 || found == earlier.end()) {
            continue;
        }
        const Skeleton &from = before.list[found->second];
        const auto was = kept_joints(before, from);
        const auto is = kept_joints(frame, to);
        if (from.in_view == to.in_view && same_joints(was, is)) {
            connect(was, is, to.first);
            const bool blended_into = to.motion_s < 0.0f;
            if (!blended_into && (from.motion != to.motion || to.motion_s < from.motion_s)) {
                cut_poses(to);
            }
            known_[i] = 1;
        }
    }
}

void SkeletonMotion::connect(std::span<const PortDrawJoint> before, std::span<const PortDrawJoint> frame,
                             uint32_t first) {
    for (uint32_t i = 0; i < frame.size(); ++i) {
        Joint &joint = joints_[first + i];
        const auto world = affine_of(frame[i].world);
        const auto world_before = affine_of(before[i].world);
        joint.kind = Kind::still;
        joint.free = true;
        joint.far = false;
        joint.parent = first + i;
        if (!world) {
            continue; // (not a place: left as the frame has it)
        }
        joint.placed = *world;
        const bool parent_still = frame[i].parent >= i || joints_[first + frame[i].parent].kind == Kind::still;
        const float *is = &frame[i].world[0][0];
        if (parent_still && std::equal(is, is + 16, &before[i].world[0][0])) {
            continue;
        }
        const auto to = on_parent(frame, i, *world);
        const auto from = world_before ? on_parent(before, i, *world_before) : std::nullopt;
        // (a parent flat in either frame places nothing: the joint is moved in the world)
        if (to && from) {
            const auto hung_from = pose_of(*from), hung_to = pose_of(*to);
            joint.free = frame[i].parent == 0;
            joint.far = hung_from && hung_to && !between(*hung_from, *hung_to, 0.0, new_motion_limits);
            joint.parent = first + frame[i].parent;
            joint.hung = *to;
        }
        joint.placed = joint.free ? *world : *to;
        const auto pose_to = pose_of(joint.placed);
        const auto pose_from = world_before ? pose_of(joint.free ? *world_before : *from) : std::nullopt;
        if (pose_to && pose_from && between(*pose_from, *pose_to, 0.0, joint_limits)) {
            joint.kind = Kind::moved;
            joint.from = *pose_from;
            joint.to = *pose_to;
        } else {
            joint.kind = Kind::jumped;
        }
    }
}

// A new animation from the frame on: when any joint is far from where it was on its parent, all take their new places
// on their parents at once. Where the whole stands in the world still moves.
void SkeletonMotion::cut_poses(const Skeleton &skeleton) {
    const auto its = std::span(joints_).subspan(skeleton.first, skeleton.count);
    if (std::none_of(its.begin(), its.end(), [](const Joint &joint) { return joint.far; })) {
        return;
    }
    for (size_t i = 0; i < its.size(); ++i) {
        Joint &joint = its[i];
        if (joint.kind != Kind::still && joint.parent != skeleton.first + i) {
            joint.kind = Kind::jumped;
            joint.free = false;
            joint.placed = joint.hung;
        }
    }
}

std::span<const JointMatrix> SkeletonMotion::joints_of(std::span<const JointMatrix> at, uint32_t number) const {
    if (number == 0 || !known(number - 1) || at.size() != last_.size()) {
        return {};
    }
    return at.subspan(list_[number - 1].first, list_[number - 1].count);
}

std::vector<JointMatrix> SkeletonMotion::at(double t) const {
    std::vector<JointMatrix> out = last_;
    std::vector<Affine> world(joints_.size());
    for (size_t i = 0; i < joints_.size(); ++i) {
        const Joint &joint = joints_[i];
        if (joint.kind == Kind::still) {
            world[i] = joint.placed;
            continue;
        }
        Affine placed = joint.placed;
        if (joint.kind == Kind::moved) {
            if (const auto pose = between(joint.from, joint.to, t, joint_limits)) {
                placed = affine_of(*pose);
            }
        }
        world[i] = joint.free ? placed : times(world[joint.parent], placed);
        matrix_of(world[i], out[i].m);
    }
    return out;
}

} // namespace scn
