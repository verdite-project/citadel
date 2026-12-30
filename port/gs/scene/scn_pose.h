// Where a bone is, taken apart so that it can be moved part of the way to where it is a game frame later: a turn, a
// stretch (its scale and shear, the bone's own axes) and a place. The turn goes round at an even rate (slerp), so a
// limb swings in an arc and keeps its length.
//
// No state: any thread.
#pragma once

#include <array>
#include <optional>

#include "port/draw_record.h"

namespace scn {

using Vec3 = std::array<double, 3>;

// Three columns and a place: v' = m[0] v.x + m[1] v.y + m[2] v.z + m[3] (a VU matrix whose w row is 0 0 0 1)
using Affine = std::array<Vec3, 4>;

struct Pose {
    std::array<double, 4> turn; // a unit quaternion: x, y, z, w
    std::array<Vec3, 3> stretch; // columns, upper triangular; the last is negative for a mirrored bone
    Vec3 place;
};

// More than this between two game frames is a jump, not a move
struct PoseLimits {
    double turn_rad;
    double move;
};

// nullopt: not affine, or not finite
std::optional<Affine> affine_of(const PortDrawMatrix &m);
void matrix_of(const Affine &a, PortDrawMatrix &out);
Affine times(const Affine &a, const Affine &b);
std::optional<Affine> inverse(const Affine &a); // nullopt: flat (a bone scaled away)

std::optional<Pose> pose_of(const Affine &a); // nullopt: flat
Affine affine_of(const Pose &pose);

// t of the way from a to b, the short way round. nullopt: a jump, or mirrored in one of them only
std::optional<Pose> between(const Pose &a, const Pose &b, double t, const PoseLimits &limits);

} // namespace scn
