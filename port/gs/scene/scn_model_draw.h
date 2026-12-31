// Native model draws. The game thread publishes immutable geometry and copies each
// record once. A queued picture can outlive the game pool and the CPU converter cache.
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#include "port/gs_backend.h"
#include "scn_model_motion.h"

namespace scn {

struct ModelGeometry {
    uint64_t key = 0;
    std::vector<PortModelVertex> vertices;
    std::vector<std::array<float, 4>> targets;
    // Written and read on the drawing thread only. A new GPU buffer invalidates old offsets.
    mutable uint64_t generation = 0;
    mutable uint32_t first_vertex = 0, first_target = 0;
};

struct ModelPose {
    uint64_t serial;
    PortModelSetup setup;
    ModelMotion motion;
    std::shared_ptr<const KeptSkeleton> skeleton; // shared by the meshes of one; empty: none
};

struct ModelImage {
    uint64_t key;
    uint32_t width, height;
    PortModelTextureKind kind = PORT_TEXTURE_FILE;
    std::vector<uint32_t> rgba;
};

// scn_model.vert's, after the three PortModelPass values: shapes the shader makes, with no vertices of their own
inline constexpr uint32_t model_billboard = 3, model_beam = 4;
inline constexpr bool model_made_by_shader(uint32_t pass) { return pass == model_billboard || pass == model_beam; }
// ... and the vertices their draws count: a billboard's corners; a beam's 4 triangles and its spot's 48, plus two
inline constexpr size_t model_shader_vertices(uint32_t pass) { return pass == model_beam ? 54 : 4; }

struct UiPacket {
    std::vector<PortGsUiQuad> quads;
    uint32_t prim;
    std::shared_ptr<const ModelImage> image;
    uint64_t tex0;
    PortDrawMaterial surface{};
    PortScreenLayer screen{};
    std::vector<uint32_t> movie;
};

struct ModelPacket {
    std::shared_ptr<const ModelPose> pose;
    std::shared_ptr<const ModelGeometry> geometry;
    PortModelMaterial material;
    uint32_t pass;
    uint32_t prim;
    std::shared_ptr<const ModelImage> image;
    uint64_t tex0;
    PortDrawMaterial surface{};
};

// ModelDraw.flags (scn_model.vert): flat-shaded; a mesh drawn over the map (not one of its own parts), which wins the
// ties of the GS's whole-number depth against it
inline constexpr uint32_t model_draw_flat = 1, model_draw_over_map = 2;

// std430 layout of scn_model.vert's ModelDraw. Vertex and target offsets are
// resolved at recording time, when the backing buffer is known.
struct ModelDraw {
    uint32_t setup, pass, first_vertex, flags;
    uint32_t targets_first, targets_count;
    float offset[2];
    PortModelMaterial material;
};
static_assert(sizeof(ModelDraw) == 80);

// Fog intensity may round on either side of one unit. Triangle visibility must agree
// independently, including when both implementations produced the very same intensity.
enum class FogMatch { same, edge, intensity, visibility };

inline FogMatch compare_fog(float a, uint32_t flags_a, float b, uint32_t flags_b) {
    if ((flags_a ^ flags_b) & PORT_PLACED_FOGGED_OUT) {
        return FogMatch::visibility;
    }
    if (a == b) {
        return FogMatch::same;
    }
    float difference = a > b ? a - b : b - a;
    return difference <= 1 || difference == 255 ? FogMatch::edge : FogMatch::intensity;
}

class ModelPackets {
    struct Entry {
        uint32_t format, morph_count, morph_qwords;
        uint64_t last;
        std::shared_ptr<ModelGeometry> geometry;
    };
    std::unordered_map<uint64_t, Entry> store_;
    struct ImageEntry {
        uint64_t last;
        std::shared_ptr<const ModelImage> image;
    };
    std::unordered_map<uint64_t, ImageEntry> images_;
    std::shared_ptr<ModelPose> pose_;
    std::shared_ptr<const KeptSkeleton> skeleton_;
    uint64_t skeleton_number_ = 0; // PortDrawRecord.skeleton of skeleton_
    uint64_t frame_ = 0;
    uint64_t billboard_serial_ = uint64_t{1} << 32;
    std::shared_ptr<ModelGeometry> quad_, beam_;

    static std::shared_ptr<ModelGeometry> made_by_shader(uint32_t pass) {
        auto geometry = std::make_shared<ModelGeometry>();
        geometry->vertices.resize(model_shader_vertices(pass));
        return geometry;
    }

    template<class Packet>
    void bind_image(Packet &packet, const PortModelTexture *texture) {
        if (texture) {
            const auto &source = *texture;
            ImageEntry &entry = images_[source.key];
            if (!entry.image) {
                auto image = std::make_shared<ModelImage>();
                image->key = source.key;
                image->kind = source.kind;
                image->width = source.width;
                image->height = source.height;
                image->rgba.assign(source.rgba, source.rgba + source.width * source.height);
                entry.image = std::move(image);
            }
            entry.last = frame_;
            packet.image = entry.image;
            packet.tex0 = source.tex0;
        }
    }

public:
    UiPacket capture(const PortGsUi &ui) {
        UiPacket packet{};
        packet.prim = ui.prim;
        packet.surface = ui.surface;
        packet.screen = ui.screen;
        if (ui.screen.kind == PORT_LAYER_MOVIE && ui.movie) {
            packet.movie.resize(640 * 448);
            std::memcpy(packet.movie.data(), ui.movie, packet.movie.size() * 4);
        }
        packet.quads.assign(ui.quads, ui.quads + ui.count);
        bind_image(packet, ui.texture);
        return packet;
    }

    // A camera-facing quad shares the model interpolation machinery. Its single bone
    // is the emitter position. The shader rotates and sizes its corners after projection.
    ModelPacket capture(const PortGsBillboard &b) {
        if (!quad_) {
            quad_ = made_by_shader(model_billboard);
        }
        auto pose = std::make_shared<ModelPose>();
        pose->serial = billboard_serial_++;
        ModelMotion &motion = pose->motion;
        motion.key = {b.identity, 1, 0, b.layer, b.view_fixed != 0};
        std::memcpy(motion.camera, b.camera, sizeof(motion.camera));
        std::memcpy(motion.view, b.view, sizeof(motion.view));
        motion.fog.params[1] = 1.0f;
        motion.record.bone_count = 1;
        for (int i = 0; i < 4; ++i) {
            motion.record.bones[0][i][i] = 1;
        }
        std::memcpy(motion.record.bones[0][3], b.position, sizeof(b.position));
        PortModelState state{&motion.record, motion.camera, &motion.view, &motion.fog, &motion.waves, nullptr};
        pose->setup = port_model_setup(&state);
        ModelPacket packet{pose, quad_, {}, model_billboard, b.prim, {}, 0, b.surface};
        auto &rows = packet.material.rows;
        for (int i = 0; i < 4; ++i) {
            rows[0][i] = static_cast<float>((b.rgba >> (8 * i)) & 255);
            rows[1][i] = b.uv[b.flip_uv ? i : (i + 2) % 4];
        }
        for (int i = 0; i < 2; ++i) {
            rows[2][i] = b.camera[3][0][i] * b.size[0] + b.camera[3][1][i] * b.size[1];
        }
        rows[2][2] = b.cosine;
        rows[2][3] = b.depth_bias;
        bind_image(packet, b.texture);
        return packet;
    }

    // As a billboard, with the aim's frame for its bone: the pictures between turn that and move the ends in it, which
    // are the material's (scn_model.vert's beam_vertex).
    ModelPacket capture(const PortGsBeam &b) {
        if (!beam_) {
            beam_ = made_by_shader(model_beam);
        }
        auto pose = std::make_shared<ModelPose>();
        pose->serial = billboard_serial_++;
        ModelMotion &motion = pose->motion;
        motion.key = {b.beam.identity, 2, 0, b.layer, b.view_fixed != 0};
        std::memcpy(motion.camera, b.camera, sizeof(motion.camera));
        std::memcpy(motion.view, b.view, sizeof(motion.view));
        motion.fog.params[1] = 1.0f;
        motion.record.bone_count = 1;
        std::memcpy(motion.record.bones[0], b.beam.frame, sizeof(b.beam.frame));
        PortModelState state{&motion.record, motion.camera, &motion.view, &motion.fog, &motion.waves, nullptr};
        pose->setup = port_model_setup(&state);
        ModelPacket packet{pose, beam_, {}, model_beam, b.prim, {}, 0, b.surface};
        auto &rows = packet.material.rows;
        for (int i = 0; i < 4; ++i) {
            rows[0][i] = static_cast<float>((b.beam.rgba >> (8 * i)) & 255);
        }
        for (int i = 0; i < 3; ++i) {
            rows[1][i] = b.beam.from[i];
            rows[2][i] = b.beam.to[i];
        }
        rows[1][3] = b.beam.half_width;
        rows[2][3] = b.beam.spot_radius;
        return packet;
    }

    ModelPacket capture(const PortGsModel &m) {
        if (!pose_ || pose_->serial != m.serial) {
            pose_ = std::make_shared<ModelPose>();
            pose_->serial = m.serial;
            pose_->setup = *m.setup;
            pose_->motion = capture_model_motion(*m.state, {m.identity, 0, m.mesh, m.layer, m.view_fixed != 0});
            if (m.skeleton.joints != nullptr) {
                if (!skeleton_ || skeleton_number_ != m.state->record->skeleton) {
                    skeleton_ = std::make_shared<const KeptSkeleton>(m.skeleton);
                    skeleton_number_ = m.state->record->skeleton;
                }
                pose_->skeleton = skeleton_;
            }
            if (align_map_origin(pose_->motion.record)) {
                PortModelState state = *m.state;
                state.record = &pose_->motion.record;
                pose_->setup = port_model_setup(&state);
            }
        }
        const auto &v = m.vertices;
        const auto &s = *m.setup;
        Entry &e = store_[v.key];
        if (!e.geometry || e.format != s.vertex_format || e.morph_count != s.morph_count ||
            e.morph_qwords != s.morph_qwords || e.geometry->vertices.size() != v.count ||
            e.geometry->targets.size() != v.target_count) {
            e = {s.vertex_format, s.morph_count, s.morph_qwords, frame_, std::make_shared<ModelGeometry>()};
            e.geometry->key = v.key;
            e.geometry->vertices.assign(v.vertices, v.vertices + v.count);
            if (v.target_count != 0) {
                e.geometry->targets.resize(v.target_count);
                std::memcpy(e.geometry->targets.data(), v.morph_targets, v.target_count * sizeof(*v.morph_targets));
            }
        }
        e.last = frame_;
        ModelPacket packet{pose_, e.geometry, m.material, m.pass, m.prim, {}, 0, m.surface};
        bind_image(packet, m.texture);
        return packet;
    }

    void vblank() {
        pose_.reset();
        skeleton_.reset();
        if (++frame_ % 8 == 0) {
            std::erase_if(images_, [this](const auto &p) {
                const auto kind = p.second.image->kind;
                const bool generated = kind == PORT_TEXTURE_ANIMATED || kind == PORT_TEXTURE_LIGHT_MAP;
                return frame_ - p.second.last > (generated ? 8u : 600u);
            });
        }
        if (frame_ % 120 == 0) {
            std::erase_if(store_, [this](const auto &p) { return frame_ - p.second.last > PORT_MODEL_VERTICES_KEPT_FRAMES; });
        }
    }
};

} // namespace scn
