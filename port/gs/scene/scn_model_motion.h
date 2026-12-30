#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "port/model_maths.h"
#include "port/mouse_lead.h"
#include "scn_skeleton.h"

namespace scn {

struct BetweenCount;
struct LeadCount;

struct ModelMotionKey {
    uint64_t identity = 0; // an instance's lifetime, stable when its data moves; 0 cannot be paired
    uint64_t geometry = 0; // optional layout discriminator for a draw whose instance can change geometry
    uint32_t mesh = 0;
    uint32_t layer = 0;
    bool view_fixed = false;
    bool operator==(const ModelMotionKey &) const = default;
};

// A draw's inputs by value so the scene and its history can outlive the DMA chain.
struct ModelMotion {
    ModelMotionKey key;
    PortDrawRecord record;
    PortDrawMatrix camera[4];
    PortDrawMatrix view;
    PortDrawFog fog;
    PortDrawWaves waves;
    PortDrawPointLight point_lights[PORT_DRAW_POINT_LIGHTS];
    uint32_t skeleton; // 1 + its place in the scene's Skeletons; 0: none
};

// How a model's draw looks, kept with the frame to be moved from: a batch's colours, or a particle's colour, size and
// spin (ModelPackets::capture)
struct ModelLook {
    uint64_t geometry; // its ModelGeometry::key
    uint32_t setup;    // the model it is of, in the scene's model_motion
    uint32_t pass;
    PortModelMaterial material;
};

// Resolve tiny differences in the placement of layered map geometry before projection.
bool align_map_origin(PortDrawRecord &record);

ModelMotion capture_model_motion(const PortModelState &state, ModelMotionKey key);

// The game moved its whole world by `by` after this frame (port_world_moved): the frame's models, view, lights and
// skeletons put where they would have been had it been moved already, for the next frame to be moved from. A model
// drawn by the map's camera has its Y the other way up. The cameras are left: only their axes are read of a frame
// before.
void move_world(std::span<ModelMotion> models, Skeletons &skeletons, const std::array<double, 3> &by);

// For each of the frame's models its place in `before`, or unpaired_model: one of its key in each frame, and no more.
// The same for every moment between the two frames, so it is made once for all their pictures.
inline constexpr size_t unpaired_model = std::numeric_limits<size_t>::max();
std::vector<size_t> pair_models(std::span<const ModelMotion> before, std::span<const ModelMotion> frame);

// One motion entry per setup, in the same order, and one of `pairs` (pair_models of the two), its bones where
// `skeletons` (of the two frames) has their joints. Use the drawn camera's mouse turn (including the turn back
// toward before_lead at t), as computed for the rest of the scene. An empty history draws the current pose.
std::vector<PortModelSetup> model_setups_between(std::span<const ModelMotion> before,
                                               std::span<const ModelMotion> frame, std::span<const size_t> pairs,
                                               const SkeletonMotion &skeletons,
                                               std::span<const PortModelSetup> frame_setups, float t,
                                               const MouseLeadFrame &before_lead, const MouseLeadFrame &drawn,
                                               std::optional<MouseTurn> turn, BetweenCount &between, LeadCount &lead);

// The materials of the frame's draws t of the way from the frame before's: one of `frame` each, the frame's own where
// the draw was not in the frame before. particle_pass: ModelLook.pass of a particle, whose picture on its sheet
// (row 1) changes from one to the next and is never between two.
std::vector<PortModelMaterial> materials_between(std::span<const ModelLook> before, std::span<const ModelLook> frame,
                                                 std::span<const size_t> pairs, uint32_t particle_pass, float t);

} // namespace scn
