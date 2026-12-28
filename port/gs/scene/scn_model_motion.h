#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "port/model_maths.h"
#include "port/mouse_lead.h"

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
};

// Resolve tiny differences in the placement of layered map geometry before projection.
bool align_map_origin(PortDrawRecord &record);

ModelMotion capture_model_motion(const PortModelState &state, ModelMotionKey key);

// For each of the frame's models its place in `before`, or unpaired_model: one of its key in each frame, and no more.
// The same for every moment between the two frames, so it is made once for all their pictures.
inline constexpr size_t unpaired_model = std::numeric_limits<size_t>::max();
std::vector<size_t> pair_models(std::span<const ModelMotion> before, std::span<const ModelMotion> frame);

// One motion entry per setup, in the same order, and one of `pairs` (pair_models of the two). Use the drawn camera's mouse turn (including the turn back
// toward before_lead at t), as computed for the rest of the scene. An empty history draws the current pose.
std::vector<PortModelSetup> model_setups_between(std::span<const ModelMotion> before,
                                               std::span<const ModelMotion> frame, std::span<const size_t> pairs,
                                               std::span<const PortModelSetup> frame_setups, float t,
                                               const MouseLeadFrame &before_lead, const MouseLeadFrame &drawn,
                                               std::optional<MouseTurn> turn, BetweenCount &between, LeadCount &lead);

} // namespace scn
