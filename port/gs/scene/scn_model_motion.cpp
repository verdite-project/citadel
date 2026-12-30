#include "scn_model_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "scn_between.h"

namespace scn {
namespace {

Vec3 column(const PortDrawMatrix &m, size_t c) {
    return {m[c][0], m[c][1], m[c][2]};
}

double dot(const Vec3 &a, const Vec3 &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

void multiply(const PortDrawMatrix &a, const PortDrawMatrix &b, PortDrawMatrix &out) {
    PortDrawMatrix result;
    for (size_t c = 0; c < 4; ++c) {
        for (size_t r = 0; r < 4; ++r) {
            double sum = 0;
            for (size_t k = 0; k < 4; ++k) {
                sum += static_cast<double>(a[k][r]) * b[c][k];
            }
            result[c][r] = static_cast<float>(sum);
        }
    }
    std::memcpy(out, result, sizeof(result));
}

void inverse_view(const PortDrawMatrix &view, PortDrawMatrix &out) {
    for (size_t c = 0; c < 3; ++c) {
        for (size_t r = 0; r < 3; ++r) {
            out[c][r] = view[r][c];
        }
        out[c][3] = 0;
        out[3][c] = static_cast<float>(-dot(column(view, c), column(view, 3)));
    }
    out[3][3] = 1;
}

// The camera's: past these it jumped (scn_between.h)
constexpr PoseLimits camera_limits = {between_max_turn, between_max_approach};

// A matrix on its own (no skeleton): false when it jumped
bool pose_between(const PortDrawMatrix &a, const PortDrawMatrix &b, float t, const PoseLimits &limits,
                  PortDrawMatrix &out) {
    if (std::memcmp(a, b, sizeof(a)) == 0) {
        std::memcpy(out, b, sizeof(out));
        return true;
    }
    const auto from = affine_of(a), to = affine_of(b);
    const auto pose_from = from ? pose_of(*from) : std::nullopt;
    const auto pose_to = to ? pose_of(*to) : std::nullopt;
    const auto pose = pose_from && pose_to ? between(*pose_from, *pose_to, t, limits) : std::nullopt;
    if (!pose) {
        return false;
    }
    if (t == 0.0f) {
        std::memcpy(out, a, sizeof(out));
    } else {
        matrix_of(affine_of(*pose), out);
    }
    return true;
}

// Frame_RenderGame's map projection reflects the world Y axis before applying the game's view. Remove that
// reflection from the relative view transform and restore it on the far side. The x, y, w rows of a perspective
// camera reveal the sign independently of the projection's depth convention or screen center.
bool reflected_camera(const PortDrawMatrix &camera) {
    Vec3 x = {camera[0][0], camera[1][0], camera[2][0]};
    Vec3 y = {camera[0][1], camera[1][1], camera[2][1]};
    Vec3 w = {camera[0][3], camera[1][3], camera[2][3]};
    return dot(cross(x, y), w) < 0;
}

void change_view(ModelMotion &motion, const PortDrawMatrix &view, const PortDrawMatrix &from_old, bool reflected) {
    PortDrawMatrix relative;
    std::memcpy(relative, from_old, sizeof(relative));
    if (reflected) {
        for (size_t i = 0; i < 4; ++i) {
            relative[1][i] = -relative[1][i];
            relative[i][1] = -relative[i][1];
        }
    }
    multiply(motion.camera[0], relative, motion.camera[0]);
    multiply(motion.camera[1], relative, motion.camera[1]);
    std::memcpy(motion.view, view, sizeof(motion.view));
}

bool view_between(const PortDrawMatrix &a, const PortDrawMatrix &b, float t, bool take_out_turn,
                  PortDrawMatrix &eye_b, PortDrawMatrix &eye) {
    const auto from = affine_of(a), to = affine_of(b);
    const auto pose_a = from ? pose_of(*from) : std::nullopt;
    const auto pose_b = to ? pose_of(*to) : std::nullopt;
    if (!pose_a || !pose_b || pose_a->stretch[2][2] * pose_b->stretch[2][2] < 0) {
        return false;
    }
    PortDrawMatrix eye_a;
    inverse_view(a, eye_a);
    inverse_view(b, eye_b);
    if (!take_out_turn) {
        return pose_between(eye_a, eye_b, t, camera_limits, eye);
    }
    double moved2 = 0;
    for (size_t r = 0; r < 3; ++r) {
        const double d = static_cast<double>(eye_b[3][r]) - eye_a[3][r];
        moved2 += d * d;
    }
    if (moved2 > between_max_approach * between_max_approach) {
        return false;
    }
    std::memcpy(eye, eye_b, sizeof(eye));
    for (size_t r = 0; r < 3; ++r) {
        eye[3][r] = std::lerp(eye_a[3][r], eye_b[3][r], t);
    }
    return true;
}

// The camera between two frames' views. Nearly every model of a frame is seen by the same one, so the last worked out
// is kept for the next model.
class CameraBetween {
public:
    CameraBetween(float t, bool take_out_turn) : t_(t), take_out_turn_(take_out_turn) {}

    void place(const PortDrawMatrix &from, const PortDrawMatrix &to) {
        if (placed_ && std::memcmp(from, from_, sizeof(from_)) == 0 && std::memcmp(to, to_, sizeof(to_)) == 0) {
            return;
        }
        std::memcpy(from_, from, sizeof(from_));
        std::memcpy(to_, to, sizeof(to_));
        placed_ = true;
        PortDrawMatrix frame_eye;
        known_ = view_between(from, to, t_, take_out_turn_, frame_eye, eye);
        moved_ = known_ && std::memcmp(eye, frame_eye, sizeof(eye)) != 0;
        if (moved_) {
            inverse_view(eye, view);
            multiply(frame_eye, view, from_frame);
        }
    }

    bool known() const { return known_; } // no cut between the two
    bool moved() const { return moved_; } // not where the frame's own is

    PortDrawMatrix eye;        // with known(): the camera's pose in the world
    PortDrawMatrix view;       // with moved(): its inverse
    PortDrawMatrix from_frame; // with moved(): from the frame's own view to it

private:
    float t_;
    bool take_out_turn_;
    bool placed_ = false, known_ = false, moved_ = false;
    PortDrawMatrix from_, to_;
};

void keep_view_pose(ModelMotion &motion, const PortDrawMatrix &eye) {
    PortDrawMatrix relative;
    multiply(eye, motion.view, relative);
    for (uint32_t i = 0; i < std::min(motion.record.bone_count, uint32_t{PORT_DRAW_BONES}); ++i) {
        multiply(relative, motion.record.bones[i], motion.record.bones[i]);
    }
}

// A model's bones where its skeleton's joints are: false, and nothing moved, when it has none or was not there
bool bones_on(std::span<const JointMatrix> joints, const ModelMotion &model, const PortDrawMatrix &eye,
              PortDrawRecord &record) {
    const uint32_t count = std::min(model.record.bone_count, uint32_t{PORT_DRAW_BONES});
    for (uint32_t i = 0; i < count; ++i) {
        if (model.record.joints[i] >= joints.size()) {
            return false;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        std::memcpy(record.bones[i], joints[model.record.joints[i]].m, sizeof(record.bones[i]));
        if (model.key.view_fixed) {
            multiply(eye, record.bones[i], record.bones[i]);
        }
    }
    return count != 0;
}

bool bones_between(const ModelMotion &a, const ModelMotion &b, float t, const PortDrawMatrix &eye,
                   std::span<const JointMatrix> joints, PortDrawRecord &record) {
    const uint32_t count = b.record.bone_count;
    if (count == 0 || count > PORT_DRAW_BONES || count != a.record.bone_count ||
        a.record.vertex_format != b.record.vertex_format || a.record.morph_count != b.record.morph_count ||
        a.record.morph_mode != b.record.morph_mode) {
        return false;
    }
    const bool hung = bones_on(joints, b, eye, record);
    for (uint32_t i = 0; !hung && i < count; ++i) {
        PortDrawMatrix from, to;
        if (b.key.view_fixed) {
            multiply(a.view, a.record.bones[i], from);
            multiply(b.view, b.record.bones[i], to);
        } else {
            std::memcpy(from, a.record.bones[i], sizeof(from));
            std::memcpy(to, b.record.bones[i], sizeof(to));
        }
        if (!pose_between(from, to, t, joint_limits, record.bones[i])) {
            return false;
        }
        if (b.key.view_fixed) {
            multiply(eye, record.bones[i], record.bones[i]);
        }
    }
    if (b.record.morph_count > 0 && b.record.morph_count < PORT_DRAW_MORPH_WEIGHTS) {
        for (uint32_t i = 0; i <= b.record.morph_count; ++i) {
            record.morph_weights[i] = std::lerp(a.record.morph_weights[i], b.record.morph_weights[i], t);
        }
    }
    return true;
}

// Glow lists may change order when emitters enter or leave a mesh. Blend only
// continuous lights in a stable list, never a new emitter with a distant old one.
void lights_between(const ModelMotion &a, ModelMotion &b, float t) {
    const uint32_t count = b.record.point_light_count;
    if (count != a.record.point_light_count || count > PORT_DRAW_POINT_LIGHTS) {
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const auto &from = a.point_lights[i];
        auto &to = b.point_lights[i];
        float distance2 = 0;
        for (int j = 0; j < 3; ++j) {
            float delta = to.position[j] - from.position[j];
            distance2 += delta * delta;
        }
        if (distance2 > between_max_approach * between_max_approach ||
            from.position[3] != to.position[3] || from.colour[3] != to.colour[3]) {
            continue;
        }
        for (int j = 0; j < 3; ++j) {
            to.position[j] = std::lerp(from.position[j], to.position[j], t);
            to.colour[j] = std::lerp(from.colour[j], to.colour[j], t);
        }
    }
}

template <size_t N>
void mix(const float (&from)[N], const float (&to)[N], float t, float (&out)[N]) {
    for (size_t i = 0; i < N; ++i) {
        const float mixed = std::lerp(from[i], to[i], t);
        out[i] = std::isfinite(mixed) ? mixed : to[i];
    }
}

// (GsPkt_BeginFrame: the phase runs round from 1 to 0, where the wave is the same)
float phase_between(float from, float to, float t) {
    const float step = to - from < -0.5f ? to - from + 1.0f : to - from;
    const float phase = from + step * t;
    return phase > 1.0f ? phase - 1.0f : phase;
}

// The light, the fog and the water's waves a model is drawn with, which the game steps once a frame
void surroundings_between(const ModelMotion &from, ModelMotion &motion, float t) {
    const PortDrawLights &before = from.record.lights;
    PortDrawLights &lights = motion.record.lights;
    mix(before.ambient, lights.ambient, t, lights.ambient);
    mix(before.extra_colour, lights.extra_colour, t, lights.extra_colour);
    for (size_t i = 0; i < 4; ++i) {
        mix(before.direction[i], lights.direction[i], t, lights.direction[i]);
        mix(before.colour[i], lights.colour[i], t, lights.colour[i]);
    }
    mix(from.record.default_light, motion.record.default_light, t, motion.record.default_light);
    mix(from.fog.params, motion.fog.params, t, motion.fog.params);
    motion.waves.ripple[0] = phase_between(from.waves.ripple[0], motion.waves.ripple[0], t);
    motion.waves.position[0] = phase_between(from.waves.position[0], motion.waves.position[0], t);
}

struct CameraTurn {
    PortDrawMatrix screen[2], clip[2], view;
    bool usable[2]{};
};

CameraTurn camera_turn(const MouseLeadFrame &frame, MouseTurn turn) {
    CameraTurn out{};
    static constexpr PortDrawMatrix identity = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    if (frame.valid && mouse_lead_clip_turn(identity, frame.view, turn, out.view)) {
        for (size_t i = 0; i < 2; ++i) {
            out.usable[i] = mouse_lead_clip_turn(frame.view_screen[i], frame.view, turn, out.screen[i]) &&
                            mouse_lead_clip_turn(frame.view_clip[i], frame.view, turn, out.clip[i]);
        }
    }
    return out;
}

bool turn_camera(ModelMotion &motion, const CameraTurn &turn, const MouseLeadFrame &frame, LeadCount &count) {
    if (motion.key.view_fixed) {
        ++count.view_fixed;
        return false;
    }
    std::array<float, 16> screen, clip;
    std::memcpy(screen.data(), motion.camera[0], sizeof(motion.camera[0]));
    std::memcpy(clip.data(), motion.camera[1], sizeof(motion.camera[1]));
    int i = mouse_lead_projection_of(&frame, screen.data(), clip.data());
    if (i < 0 || !turn.usable[i]) {
        ++count.other;
        return false;
    }
    multiply(turn.screen[i], motion.camera[0], motion.camera[0]);
    multiply(turn.clip[i], motion.camera[1], motion.camera[1]);
    multiply(turn.view, motion.view, motion.view);
    ++count.turned;
    return true;
}

struct KeyHash {
    size_t operator()(const ModelMotionKey &key) const {
        uint64_t hash = key.identity;
        for (uint64_t value : {key.geometry, uint64_t{key.mesh}, uint64_t{key.layer}, uint64_t{key.view_fixed}}) {
            hash = (hash ^ value) * 0x100000001b3ull;
        }
        return static_cast<size_t>(hash);
    }
};

using ByKey = std::unordered_map<ModelMotionKey, size_t, KeyHash>;

enum class Layers { apart, alike };

ModelMotionKey any_layer(ModelMotionKey key) {
    key.layer = 0;
    return key;
}

ByKey index_motion(std::span<const ModelMotion> entries, Layers layers) {
    ByKey by_key;
    by_key.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].key.identity != 0) {
            auto [found, inserted] = by_key.emplace(layers == Layers::alike ? any_layer(entries[i].key) : entries[i].key, i);
            if (!inserted) {
                found->second = unpaired_model; // (two of a key: neither can be told from the other)
            }
        }
    }
    return by_key;
}

} // namespace

// The same map face can be authored twice, once for the rock and again for a
// blended detail. The exported part origins can differ by a few float steps
// (area 11: -2700 and -2700.000244). A D32F test can then pick the wrong layer.
// Only correct deviations within 1/1024 game unit of an integral map coordinate.
// Do this in the renderer's copy, leaving physics and the VU1 reference unchanged.
bool align_map_origin(PortDrawRecord &record) {
    if (!(record.flags & PORT_DRAW_MAP_PART) || record.bone_count != 1) {
        return false;
    }
    bool changed = false;
    for (int i = 0; i < 3; ++i) {
        float &value = record.bones[0][3][i];
        float nearest = std::round(value);
        if (value != nearest && std::abs(value - nearest) <= 1.0f / 1024.0f) {
            value = nearest;
            changed = true;
        }
    }
    return changed;
}

ModelMotion capture_model_motion(const PortModelState &state, ModelMotionKey key) {
    ModelMotion motion{};
    motion.key = key;
    motion.record = *state.record;
    std::memcpy(motion.camera, state.camera, sizeof(motion.camera));
    std::memcpy(motion.view, *state.view, sizeof(motion.view));
    motion.fog = *state.fog;
    motion.waves = *state.waves;
    if (state.record->point_light_count <= PORT_DRAW_POINT_LIGHTS && state.point_lights != nullptr) {
        std::copy_n(state.point_lights, state.record->point_light_count, motion.point_lights);
    }
    return motion;
}

void move_world(std::span<ModelMotion> models, Skeletons &skeletons, const std::array<double, 3> &by) {
    std::vector<uint8_t> reflected(skeletons.list.size());
    for (ModelMotion &model : models) {
        const bool other_way_up = reflected_camera(model.camera[0]);
        const std::array<double, 3> its = {by[0], other_way_up ? -by[1] : by[1], by[2]};
        for (uint32_t i = 0; i < std::min(model.record.bone_count, uint32_t{PORT_DRAW_BONES}); ++i) {
            for (size_t r = 0; r < 3; ++r) {
                model.record.bones[i][3][r] = static_cast<float>(model.record.bones[i][3][r] + its[r]);
            }
        }
        for (uint32_t i = 0; i < std::min(model.record.point_light_count, uint32_t{PORT_DRAW_POINT_LIGHTS}); ++i) {
            for (size_t r = 0; r < 3; ++r) {
                model.point_lights[i].position[r] = static_cast<float>(model.point_lights[i].position[r] + its[r]);
            }
        }
        for (size_t r = 0; r < 3; ++r) {
            const double turned = model.view[0][r] * by[0] + model.view[1][r] * by[1] + model.view[2][r] * by[2];
            model.view[3][r] = static_cast<float>(model.view[3][r] - turned);
        }
        if (other_way_up && model.skeleton != 0 && model.skeleton <= reflected.size()) {
            reflected[model.skeleton - 1] = 1;
        }
    }
    for (size_t s = 0; s < skeletons.list.size(); ++s) {
        const Skeleton &skeleton = skeletons.list[s];
        if (skeleton.in_view) {
            continue;
        }
        for (PortDrawJoint &joint : std::span(skeletons.joints).subspan(skeleton.first, skeleton.count)) {
            joint.world[3][0] = static_cast<float>(joint.world[3][0] + by[0]);
            joint.world[3][1] = static_cast<float>(joint.world[3][1] + (reflected[s] ? -by[1] : by[1]));
            joint.world[3][2] = static_cast<float>(joint.world[3][2] + by[2]);
        }
    }
}

std::vector<size_t> pair_models(std::span<const ModelMotion> before, std::span<const ModelMotion> frame) {
    const ByKey previous = index_motion(before, Layers::apart);
    const ByKey current = index_motion(frame, Layers::apart);
    // A mesh the game moved to another layer is the same mesh, unless it is drawn in several
    const ByKey previous_any = index_motion(before, Layers::alike);
    const ByKey current_any = index_motion(frame, Layers::alike);
    std::vector<size_t> pairs(frame.size(), unpaired_model);
    for (size_t i = 0; i < frame.size(); ++i) {
        const auto mine = current.find(frame[i].key);
        const auto theirs = previous.find(frame[i].key);
        if (mine != current.end() && mine->second != unpaired_model && theirs != previous.end()) {
            pairs[i] = theirs->second;
        } else if (theirs == previous.end()) {
            const auto mine_any = current_any.find(any_layer(frame[i].key));
            const auto theirs_any = previous_any.find(any_layer(frame[i].key));
            if (mine_any != current_any.end() && mine_any->second != unpaired_model &&
                theirs_any != previous_any.end()) {
                pairs[i] = theirs_any->second;
            }
        }
    }
    return pairs;
}

std::vector<PortModelSetup> model_setups_between(std::span<const ModelMotion> before,
                                               std::span<const ModelMotion> frame, std::span<const size_t> pairs,
                                               const SkeletonMotion &skeletons,
                                               std::span<const PortModelSetup> frame_setups, float t,
                                               const MouseLeadFrame &before_lead, const MouseLeadFrame &drawn,
                                               std::optional<MouseTurn> turn, BetweenCount &between, LeadCount &lead) {
    std::vector<PortModelSetup> out(frame_setups.begin(), frame_setups.end());
    const bool moving = std::isfinite(t) && t >= 0 && t < 1 && !before.empty();
    const bool leading = drawn.valid && turn && std::isfinite(turn->yaw_rad) && std::isfinite(turn->pitch_rad) &&
                         (turn->yaw_rad != 0 || turn->pitch_rad != 0);
    if (frame.size() != frame_setups.size() || (moving && pairs.size() != frame.size()) || (!moving && !leading)) {
        return out;
    }
    CameraBetween camera(t, before_lead.valid && drawn.valid);
    const std::vector<JointMatrix> joints = moving ? skeletons.at(t) : std::vector<JointMatrix>{};
    CameraTurn mouse = leading ? camera_turn(drawn, *turn) : CameraTurn{};
    for (size_t j = 0; j < frame.size(); ++j) {
        const ModelMotion &to = frame[j];
        ModelMotion motion = to;
        bool changed = false;
        if (moving) {
            const bool paired = pairs[j] < before.size();
            // The packet chain sets the frame's view before any models. It also supplies the camera motion
            // for newly visible draws whose bones have no history.
            const ModelMotion &from = paired ? before[pairs[j]] : before.front();
            camera.place(from.view, to.view);
            const bool camera_moves = before_lead.valid == drawn.valid && camera.known();
            const auto hung_on = skeletons.joints_of(joints, to.skeleton);
            bool moved_bones = false;
            if (!paired && camera_moves && bones_on(hung_on, to, camera.eye, motion.record)) {
                // (a limb come into view: not drawn in the frame before, but its skeleton is known)
                moved_bones = true;
                changed = true;
                ++between.moved;
            } else if (!paired) {
                ++between.unpaired;
            } else if (camera_moves && reflected_camera(from.camera[0]) == reflected_camera(to.camera[0]) &&
                       bones_between(from, to, t, camera.eye, hung_on, motion.record)) {
                lights_between(from, motion, t);
                surroundings_between(from, motion, t);
                moved_bones = true;
                changed = true;
                ++between.moved;
            } else {
                motion.record = to.record;
                ++between.cut;
            }
            if (camera_moves && camera.moved()) {
                if (to.key.view_fixed && !moved_bones) {
                    keep_view_pose(motion, camera.eye);
                }
                change_view(motion, camera.view, camera.from_frame, reflected_camera(to.camera[0]));
                changed = true;
            }
        }
        if (leading && turn_camera(motion, mouse, drawn, lead)) {
            changed = true;
        }
        if (changed) {
            const PortModelState state{&motion.record, motion.camera, &motion.view, &motion.fog, &motion.waves,
                                       motion.point_lights};
            out[j] = port_model_setup(&state);
        }
    }
    return out;
}

std::vector<PortModelMaterial> materials_between(std::span<const ModelLook> before, std::span<const ModelLook> frame,
                                                 std::span<const size_t> pairs, uint32_t particle_pass, float t) {
    // (a model's draws lie together, in the order it was drawn)
    std::unordered_map<size_t, std::vector<const ModelLook *>> by_model;
    for (const ModelLook &look : before) {
        by_model[look.setup].push_back(&look);
    }
    std::vector<PortModelMaterial> out;
    out.reserve(frame.size());
    for (const ModelLook &look : frame) {
        out.push_back(look.material);
        const auto found = look.setup < pairs.size() ? by_model.find(pairs[look.setup]) : by_model.end();
        if (found == by_model.end()) {
            continue;
        }
        const auto was = std::find_if(found->second.begin(), found->second.end(), [&](const ModelLook *l) {
            return l->geometry == look.geometry && l->pass == look.pass;
        });
        if (was == found->second.end()) {
            continue;
        }
        const auto &from = (*was)->material.rows;
        auto &to = out.back().rows;
        const bool particle = look.pass == particle_pass;
        const bool same_picture = std::equal(std::begin(to[1]), std::end(to[1]), std::begin(from[1]));
        const float spin = to[2][2];
        mix(from[0], to[0], t, to[0]);
        if (!particle) {
            mix(from[1], to[1], t, to[1]);
        }
        mix(from[2], to[2], t, to[2]);
        if (particle && !same_picture) {
            to[2][2] = spin; // (a half turn further is the picture turned over: PortGsBillboard.flip_uv)
        }
    }
    return out;
}

} // namespace scn
