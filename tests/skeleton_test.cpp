// Where a skeleton's joints are between two game frames (port/gs/scene/scn_skeleton.h, scn_pose.h)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

#include "scn_motion_check.h"
#include "scn_skeleton.h"

using namespace scn;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

bool near(double a, double b, double by = 1e-4) {
    return std::abs(a - b) <= by;
}

// A turn about z by rad, then a move to x, y
Affine place(double rad, double x, double y, double size = 1) {
    return {Vec3{std::cos(rad) * size, std::sin(rad) * size, 0}, Vec3{-std::sin(rad) * size, std::cos(rad) * size, 0},
            Vec3{0, 0, size}, Vec3{x, y, 0}};
}

Pose posed(const Affine &a) {
    const auto pose = pose_of(a);
    CHECK(pose.has_value());
    return pose.value_or(Pose{});
}

Affine back_from(const Affine &a) {
    const auto back = inverse(a);
    CHECK(back.has_value());
    return back.value_or(Affine{});
}

struct Bone {
    uint32_t parent;
    Affine on_parent;
};

// As Mdl_UpdateBoneMatrices has them
std::vector<PortDrawJoint> joints(const std::vector<Bone> &bones) {
    std::vector<PortDrawJoint> out(bones.size());
    std::vector<Affine> world;
    for (uint32_t i = 0; i < bones.size(); ++i) {
        world.push_back(bones[i].parent < i ? times(world[bones[i].parent], bones[i].on_parent) : bones[i].on_parent);
        matrix_of(world[i], out[i].world);
        out[i].parent = bones[i].parent;
    }
    return out;
}

// An arm: the body, an upper arm at its shoulder, a forearm 60 on, a hand 50 on
std::vector<PortDrawJoint> arm(double x, double shoulder, double elbow) {
    return joints({{0, place(0, x, 0)}, {0, place(shoulder, 10, 0)}, {1, place(elbow, 60, 0)}, {2, place(0, 50, 0)}});
}

uint32_t add(Skeletons &to, uint64_t identity, const std::vector<PortDrawJoint> &joints,
             const PortDrawMatrix *view = nullptr, uint32_t motion = 0, float motion_s = 0) {
    return to.add({identity, motion, motion_s, joints.data(), static_cast<uint32_t>(joints.size())}, view);
}

std::vector<JointMatrix> between(const std::vector<PortDrawJoint> &a, const std::vector<PortDrawJoint> &b, double t) {
    Skeletons before, frame;
    add(before, 7, a);
    add(frame, 7, b);
    const SkeletonMotion motion(before, frame);
    CHECK(motion.known(0));
    return motion.at(t);
}

double apart(const PortDrawMatrix &a, const PortDrawMatrix &b) {
    return std::hypot(a[3][0] - b[3][0], a[3][1] - b[3][1], a[3][2] - b[3][2]);
}

// A blow: 86 degrees at the shoulder and 69 at the elbow in one game frame. Every bone keeps its length and hangs
// where the pose half way has it.
void test_swing() {
    const auto a = arm(0, 0, 0), b = arm(20, 1.5, 1.2);
    for (double t : {0.0, 0.1, 0.25, 0.5, 0.75, 0.99}) {
        const auto out = between(a, b, t);
        const auto wanted = arm(20 * t, 1.5 * t, 1.2 * t);
        for (size_t i = 0; i < 4; ++i) {
            CHECK(apart(out[i].m, wanted[i].world) < 1e-3);
            CHECK(near(out[i].m[0][0], wanted[i].world[0][0]));
        }
        CHECK(near(apart(out[1].m, out[2].m), 60, 1e-3));
        CHECK(near(apart(out[2].m, out[3].m), 50, 1e-3));
    }
}

void test_ends() {
    const auto a = arm(5, 0.3, -0.4), b = arm(9, -0.2, 0.9);
    const auto from = between(a, b, 0), to = between(a, b, 1);
    for (size_t i = 0; i < 4; ++i) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                CHECK(near(from[i].m[c][r], a[i].world[c][r]));
                CHECK(near(to[i].m[c][r], b[i].world[c][r]));
            }
        }
    }
}

// What does not move is bit for bit where it was: no crawling of still things
void test_still() {
    const auto a = arm(12345.678, 0.7, 0.1);
    const auto out = between(a, a, 0.3);
    for (size_t i = 0; i < 4; ++i) {
        CHECK(std::equal(&out[i].m[0][0], &out[i].m[0][0] + 16, &a[i].world[0][0]));
    }
}

// A teleport is not a move, and the body stays in one piece through it; the fastest real moves are moves
void test_jump() {
    const auto a = arm(0, 0, 0);
    auto out = between(a, arm(15550, 0.4, 0), 0.5);
    CHECK(near(out[0].m[3][0], 15550));
    CHECK(near(apart(out[1].m, out[2].m), 60, 2e-2));
    out = between(a, arm(500, 0, 0), 0.5);
    CHECK(near(out[0].m[3][0], 250));
    // (a joint turned right round: no telling which way. It alone jumps, still on its arm)
    out = between(a, arm(0, 0.5, std::numbers::pi), 0.5);
    CHECK(near(out[1].m[0][0], std::cos(0.25)));
    CHECK(near(apart(out[1].m, out[2].m), 60, 1e-3));
    CHECK(near(out[2].m[0][0], std::cos(0.25 + std::numbers::pi)));
}

// The arms as an attack starts: another animation, not blended into. The pose is there at once, and is not swept
// through the picture on the way; the body's own move goes on. Blended into, or not far off, it moves as any other.
void test_new_motion() {
    const auto a = arm(0, 0, 0), far = arm(20, 1.5, 1.2), close = arm(20, 0.3, 0.2);
    const auto shoulder = [&](const std::vector<PortDrawJoint> &to, uint32_t motion, float from_s, float to_s) {
        Skeletons before, frame;
        add(before, 1, a, nullptr, 4, from_s);
        add(frame, 1, to, nullptr, motion, to_s);
        const auto out = SkeletonMotion(before, frame).at(0.5);
        CHECK(near(out[0].m[3][0], 10));
        CHECK(near(apart(out[1].m, out[2].m), 60, 1e-3));
        return std::atan2(out[1].m[0][1], out[1].m[0][0]);
    };
    CHECK(near(shoulder(far, 4, 0.5f, 0.53f), 0.75));   // (a blow)
    CHECK(near(shoulder(far, 5, 0.5f, 0), 1.5));        // (another animation)
    CHECK(near(shoulder(far, 4, 0.5f, 0), 1.5));        // (the same again, from its start)
    CHECK(near(shoulder(far, 5, 0.5f, -0.1f), 0.75));   // (blended into)
    CHECK(near(shoulder(close, 4, 0.5f, 0.01f), 0.15)); // (a walk going round)
}

// The player's arms: their root turns with the view and what is on it turns back. Still arms stay still.
void test_turning_root() {
    const auto held = [](double turn) {
        const Affine root = place(turn, 0, 0);
        return joints({{0, root}, {0, times(back_from(root), place(0.2, 200, 0))}, {1, place(0.5, 60, 0)}});
    };
    const auto a = held(0), b = held(1.0), out_a = held(0);
    const auto out = between(a, b, 0.5);
    for (size_t i : {1, 2}) {
        CHECK(apart(out[i].m, out_a[i].world) < 1e-3);
    }
}

// Scaled away (a hidden limb), sheared by a parent's uneven scale, mirrored
void test_scales() {
    auto a = joints({{0, place(0, 0, 0)}, {0, place(0, 10, 0, 0)}, {1, place(0, 60, 0)}});
    auto b = joints({{0, place(0, 10, 0)}, {0, place(0, 10, 0, 0)}, {1, place(0, 60, 0)}});
    auto out = between(a, b, 0.5);
    CHECK(near(out[0].m[3][0], 5));
    for (const JointMatrix &joint : out) {
        for (const auto &column : joint.m) {
            CHECK(std::isfinite(column[0]) && std::isfinite(column[1]) && std::isfinite(column[2]));
        }
    }
    Affine uneven = place(0, 0, 0);
    uneven[0] = {3, 0, 0};
    uneven[2] = {0, 0, -1};
    a = joints({{0, place(0, 0, 0)}, {0, uneven}, {1, place(0.2, 10, 0)}});
    b = joints({{0, place(0, 0, 0)}, {0, uneven}, {1, place(0.8, 10, 0)}});
    const auto half = joints({{0, place(0, 0, 0)}, {0, uneven}, {1, place(0.5, 10, 0)}});
    out = between(a, b, 0.5);
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 3; ++r) {
            CHECK(near(out[2].m[c][r], half[2].world[c][r]));
        }
    }
}

// Each model with its own; one not there before, or of other joints, is left where the frame has it
void test_known() {
    Skeletons before, frame;
    add(before, 1, arm(0, 0, 0));
    add(before, 2, arm(100, 0, 0));
    add(before, 2, arm(200, 0, 0));
    add(before, 4, joints({{0, place(0, 0, 0)}}));
    add(frame, 2, arm(110, 0, 0));
    add(frame, 3, arm(50, 0, 0));
    add(frame, 2, arm(210, 0, 0));
    add(frame, 4, arm(8, 0, 0));
    add(frame, 1, arm(10, 0, 0));
    const SkeletonMotion motion(before, frame);
    const auto out = motion.at(0.5);
    CHECK(out.size() == 20);
    CHECK(motion.known(0) && !motion.known(1) && motion.known(2) && !motion.known(3) && motion.known(4));
    CHECK(near(motion.joints_of(out, 1)[0].m[3][0], 105));
    CHECK(near(motion.joints_of(out, 3)[0].m[3][0], 205));
    CHECK(near(motion.joints_of(out, 5)[0].m[3][0], 5));
    CHECK(out[4].m[3][0] == 50 && out[12].m[3][0] == 8);
    CHECK(motion.joints_of(out, 0).empty() && motion.joints_of(out, 2).empty() && motion.joints_of(out, 9).empty());
    CHECK(SkeletonMotion().at(0.5).empty());
}

// A model fixed to the view: moved in the view's space, whatever the view does
void test_in_view() {
    PortDrawMatrix view_a, view_b;
    const Affine seen_a = place(0.1, 3, 4), seen_b = place(2.0, -50, 9);
    matrix_of(seen_a, view_a);
    matrix_of(seen_b, view_b);
    Skeletons before, frame;
    add(before, 1, joints({{0, times(back_from(seen_a), place(0, 6, 0))}}), &view_a);
    add(frame, 1, joints({{0, times(back_from(seen_b), place(0, 8, 0))}}), &view_b);
    const auto out = SkeletonMotion(before, frame).at(0.5);
    CHECK(near(out[0].m[3][0], 7) && near(out[0].m[3][1], 0) && near(out[0].m[0][0], 1));
}

void test_even_rate() {
    const Pose from = posed(place(0, 0, 0)), to = posed(place(2.4, 0, 0));
    for (int i = 0; i <= 10; ++i) {
        const auto pose = between(from, to, i / 10.0, joint_limits);
        const Affine at = affine_of(pose.value_or(Pose{}));
        CHECK(near(at[0][0], std::cos(0.24 * i)) && near(at[0][1], std::sin(0.24 * i)));
    }
    // (every branch of the quaternion: a half turn about each axis, nearly)
    for (int axis = 0; axis < 3; ++axis) {
        Affine a{};
        const size_t x = static_cast<size_t>(axis), y = (x + 1) % 3, z = (x + 2) % 3;
        a[x][x] = 1;
        a[y][y] = a[z][z] = std::cos(3.1);
        a[y][z] = std::sin(3.1);
        a[z][y] = -std::sin(3.1);
        const Affine back = affine_of(posed(a));
        for (size_t c = 0; c < 3; ++c) {
            for (size_t r = 0; r < 3; ++r) {
                CHECK(near(back[c][r], a[c][r], 1e-9));
            }
        }
    }
}

// The check itself: a steady swing found near the game's own middle pose, a cut to another animation not judged
void test_motion_check() {
    MotionCheck check;
    for (int i = 0; i < 6; ++i) {
        Skeletons frame;
        add(frame, 1, arm(10 * i, 0.5 * i, 0.3 * i), nullptr, 2, 0.1f * static_cast<float>(i));
        check.frame(frame, 100 + 2 * static_cast<uint64_t>(i));
    }
    const MotionCheck::Found steady = check.found();
    CHECK(steady.joints == 12 && steady.bones == 8 && steady.stretched == 0);
    CHECK(steady.off < 1e-2 && steady.unmade > 100);
    Skeletons other;
    add(other, 1, arm(0, -2, 1), nullptr, 3, 0);
    check.frame(other, 112);
    CHECK(check.found().joints == steady.joints);
}

} // namespace

int main() {
    test_motion_check();
    test_swing();
    test_ends();
    test_still();
    test_jump();
    test_new_motion();
    test_turning_root();
    test_scales();
    test_known();
    test_in_view();
    test_even_rate();
    return failures != 0;
}
