#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace scn {

struct Vertex;

struct UiInstance {
    uint64_t identity, texture;
    uint32_t first, count, variant;
};

struct FrameUi {
    std::vector<UiInstance> instances;
    std::vector<Vertex> vertices;
};

FrameUi keep_ui_motion(std::span<const UiInstance> instances, std::span<const Vertex> vertices);
uint32_t apply_ui_motion(const FrameUi &before, std::span<const UiInstance> instances, std::span<Vertex> vertices,
                         float t);

} // namespace scn
