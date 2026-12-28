#include "scn_model_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "scn_between.h"

namespace scn {
namespace {

using Vec3 = std::array<double, 3>;

Vec3 column(const PortDrawMatrix &m, size_t c) {
    return {m[c][0], m[c][1], m[c][2]};
}

double dot(const Vec3 &a, const Vec3 &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 scale(const Vec3 &v, double factor) {
    return {v[0] * factor, v[1] * factor, v[2] * factor};
}

Vec3 subtract(const Vec3 &a, const Vec3 &b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vec3 mix(const Vec3 &a, const Vec3 &b, double t) {
    return {std::lerp(a[0], b[0], t), std::lerp(a[1], b[1], t), std::lerp(a[2], b[2], t)};
}

double length(const Vec3 &v) {
    return std::sqrt(dot(v, v));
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

struct Basis {
    Vec3 axis[3];
    double scale[3];
    double handedness;
};

bool basis_of(const PortDrawMatrix &m, Basis &out) {
    for (size_t c = 0; c < 3; ++c) {
        Vec3 v = column(m, c);
        out.scale[c] = length(v);
        if (!std::isfinite(out.scale[c]) || out.scale[c] < 1e-8 || m[c][3] != 0.0f ||
            !std::isfinite(m[3][c])) {
            return false;
        }
        out.axis[c] = scale(v, 1.0 / out.scale[c]);
    }
    out.handedness = dot(cross(out.axis[0], out.axis[1]), out.axis[2]);
    return m[3][3] == 1.0f && std::abs(out.handedness) > 0.999;
}

double angle_between(const Basis &a, const Basis &b) {
    double trace = dot(a.axis[0], b.axis[0]) + dot(a.axis[1], b.axis[1]) + dot(a.axis[2], b.axis[2]);
    return std::acos(std::clamp((trace - 1.0) * 0.5, -1.0, 1.0));
}

// World and camera-relative poses are affine, with independent scale along each axis. Blending the normalized
// axes and orthogonalizing keeps a bone rigid for port_model_setup's inverse and lighting.
bool pose_between(const PortDrawMatrix &a, const PortDrawMatrix &b, float t, PortDrawMatrix &out) {
    if (std::memcmp(a, b, sizeof(a)) == 0) {
        std::memcpy(out, b, sizeof(out));
        return true;
    }
    Basis basis_a, basis_b;
    if (!basis_of(a, basis_a) || !basis_of(b, basis_b) || basis_a.handedness * basis_b.handedness < 0 ||
        angle_between(basis_a, basis_b) > between_max_turn ||
        length(subtract(column(b, 3), column(a, 3))) > between_max_approach) {
        return false;
    }
    if (t == 0.0f) {
        std::memcpy(out, a, sizeof(out));
        return true;
    }
    Vec3 x = mix(basis_a.axis[0], basis_b.axis[0], t);
    x = scale(x, 1.0 / length(x));
    Vec3 y = mix(basis_a.axis[1], basis_b.axis[1], t);
    y = subtract(y, scale(x, dot(x, y)));
    y = scale(y, 1.0 / length(y));
    Vec3 z = scale(cross(x, y), std::copysign(1.0, basis_b.handedness));
    Vec3 axes[] = {x, y, z};
    for (size_t c = 0; c < 3; ++c) {
        double s = std::lerp(basis_a.scale[c], basis_b.scale[c], t);
        for (size_t r = 0; r < 3; ++r) {
            out[c][r] = static_cast<float>(axes[c][r] * s);
        }
        out[c][3] = 0;
        out[3][c] = std::lerp(a[3][c], b[3][c], t);
    }
    out[3][3] = 1;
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
    Basis basis_a, basis_b;
    if (!basis_of(a, basis_a) || !basis_of(b, basis_b) || basis_a.handedness * basis_b.handedness < 0) {
        return false;
    }
    PortDrawMatrix eye_a;
    inverse_view(a, eye_a);
    inverse_view(b, eye_b);
    if (!take_out_turn) {
        return pose_between(eye_a, eye_b, t, eye);
    }
    if (length(subtract(column(eye_a, 3), column(eye_b, 3))) > between_max_approach) {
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

bool bones_between(const ModelMotion &a, const ModelMotion &b, float t, const PortDrawMatrix &eye,
                   PortDrawRecord &record) {
    const uint32_t count = b.record.bone_count;
    if (count == 0 || count > PORT_DRAW_BONES || count != a.record.bone_count ||
        a.record.vertex_format != b.record.vertex_format || a.record.morph_count != b.record.morph_count ||
        a.record.morph_mode != b.record.morph_mode) {
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        PortDrawMatrix from, to;
        if (b.key.view_fixed) {
            multiply(a.view, a.record.bones[i], from);
            multiply(b.view, b.record.bones[i], to);
        } else {
            std::memcpy(from, a.record.bones[i], sizeof(from));
            std::memcpy(to, b.record.bones[i], sizeof(to));
        }
        if (!pose_between(from, to, t, record.bones[i])) {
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

ByKey index_motion(std::span<const ModelMotion> entries) {
    ByKey by_key;
    by_key.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].key.identity != 0) {
            auto [found, inserted] = by_key.emplace(entries[i].key, i);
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

std::vector<size_t> pair_models(std::span<const ModelMotion> before, std::span<const ModelMotion> frame) {
    const ByKey previous = index_motion(before);
    const ByKey current = index_motion(frame);
    std::vector<size_t> pairs(frame.size(), unpaired_model);
    for (size_t i = 0; i < frame.size(); ++i) {
        const auto mine = current.find(frame[i].key);
        const auto theirs = previous.find(frame[i].key);
        if (mine != current.end() && mine->second != unpaired_model && theirs != previous.end()) {
            pairs[i] = theirs->second;
        }
    }
    return pairs;
}

std::vector<PortModelSetup> model_setups_between(std::span<const ModelMotion> before,
                                               std::span<const ModelMotion> frame, std::span<const size_t> pairs,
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
            bool moved_bones = false;
            if (!paired) {
                ++between.unpaired;
            } else if (camera_moves && reflected_camera(from.camera[0]) == reflected_camera(to.camera[0]) &&
                       bones_between(from, to, t, camera.eye, motion.record)) {
                lights_between(from, motion, t);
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

} // namespace scn
