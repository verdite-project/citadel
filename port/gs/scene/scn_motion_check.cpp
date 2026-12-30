#include "scn_motion_check.h"

#include <cmath>
#include <unordered_map>

namespace scn {
namespace {

double apart(const float (&a)[4][4], const float (&b)[4][4]) {
    return std::hypot(a[3][0] - b[3][0], a[3][1] - b[3][1], a[3][2] - b[3][2]);
}

using ByModel = std::unordered_map<uint64_t, const Skeleton *>;

// (one drawn twice in a frame: the last of them, of the same pose)
ByModel by_model(const Skeletons &skeletons) {
    ByModel out;
    for (const Skeleton &s : skeletons.list) {
        out[s.identity] = &s;
    }
    return out;
}

const Skeleton *same_model(const ByModel &models, const Skeleton &like) {
    const auto found = models.find(like.identity);
    return found != models.end() && found->second->count == like.count ? found->second : nullptr;
}

bool runs_on(const Skeleton &first, const Skeleton &middle, const Skeleton &last) {
    const float before = middle.motion_s - first.motion_s, after = last.motion_s - middle.motion_s;
    return first.motion == middle.motion && middle.motion == last.motion && before != 0 &&
           std::abs(before - after) < 0.001f;
}

} // namespace

void MotionCheck::frame(const Skeletons &skeletons, uint64_t vblank) {
    if (middle_vblank_ == first_vblank_ + 2 && vblank == middle_vblank_ + 2) {
        compare(middle_, skeletons);
    }
    std::swap(first_, middle_);
    first_vblank_ = middle_vblank_;
    middle_ = skeletons;
    middle_vblank_ = vblank;
}

void MotionCheck::compare(const Skeletons &middle, const Skeletons &last) {
    const SkeletonMotion motion(first_, last);
    const auto made = motion.at(0.5);
    const ByModel firsts = by_model(first_), middles = by_model(middle);
    for (uint32_t i = 0; i < last.list.size(); ++i) {
        const Skeleton &s = last.list[i];
        const Skeleton *first = same_model(firsts, s), *between = same_model(middles, s);
        if (!motion.known(i) || first == nullptr || between == nullptr || !runs_on(*first, *between, s)) {
            continue;
        }
        const PortDrawJoint *from = &first_.joints[first->first], *own = &middle.joints[between->first];
        const PortDrawJoint *to = &last.joints[s.first];
        const JointMatrix *half = &made[s.first];
        for (uint32_t j = 1; j < s.count; ++j) {
            if (apart(from[j].world, to[j].world) <= 1.0) {
                continue;
            }
            ++found_.joints;
            found_.off += apart(half[j].m, own[j].world);
            found_.unmade += apart(to[j].world, own[j].world);
            const uint32_t on = to[j].parent;
            if (on == 0 || on >= j) { // (nothing is drawn by the root)
                continue;
            }
            const double bone = apart(to[on].world, to[j].world);
            if (std::abs(apart(from[on].world, from[j].world) - bone) < 0.05 &&
                std::abs(apart(own[on].world, own[j].world) - bone) < 0.05) {
                ++found_.bones;
                found_.stretched += std::abs(apart(half[on].m, half[j].m) - bone) > 1.0;
            }
        }
    }
}

} // namespace scn
