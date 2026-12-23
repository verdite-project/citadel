#include "scn_ui_motion.h"

#include <cmath>
#include <limits>
#include <unordered_map>

#include "scn_scene.h"

namespace scn {
namespace {

constexpr size_t duplicate = std::numeric_limits<size_t>::max();
constexpr float ui_max_move = 128.0f;

bool valid(const UiInstance &ui, std::span<const Vertex> vertices) {
    return ui.identity != 0 && (ui.count == 3 || ui.count == 6) && ui.first <= vertices.size() &&
           ui.count <= vertices.size() - ui.first;
}

auto index_by_identity(std::span<const UiInstance> instances, std::span<const Vertex> vertices) {
    std::unordered_map<uint64_t, size_t> index;
    index.reserve(instances.size());
    for (size_t i = 0; i < instances.size(); ++i) {
        if (valid(instances[i], vertices)) {
            auto [it, added] = index.emplace(instances[i].identity, i);
            if (!added) {
                it->second = duplicate;
            }
        }
    }
    return index;
}

bool same_sprite(std::span<const Vertex> before, std::span<const Vertex> current) {
    for (size_t i = 0; i < current.size(); ++i) {
        const Vertex &a = before[i], &b = current[i];
        const float x = a.x - b.x, y = a.y - b.y;
        if (!(x * x + y * y <= ui_max_move * ui_max_move) || a.s != b.s || a.t != b.t || a.q != b.q) {
            return false;
        }
    }
    return true;
}

} // namespace

FrameUi keep_ui_motion(std::span<const UiInstance> instances, std::span<const Vertex> vertices) {
    FrameUi frame;
    frame.instances.reserve(instances.size());
    for (UiInstance ui : instances) {
        if (valid(ui, vertices)) {
            const auto corners = vertices.subspan(ui.first, ui.count);
            ui.first = static_cast<uint32_t>(frame.vertices.size());
            frame.instances.push_back(ui);
            frame.vertices.insert(frame.vertices.end(), corners.begin(), corners.end());
        }
    }
    return frame;
}

uint32_t apply_ui_motion(const FrameUi &before, std::span<const UiInstance> instances, std::span<Vertex> vertices,
                         float t) {
    if (before.instances.empty() || instances.empty() || !(t >= 0.0f && t < 1.0f)) {
        return 0;
    }
    const auto last = index_by_identity(before.instances, before.vertices);
    const auto current = index_by_identity(instances, vertices);
    uint32_t moved = 0;
    for (size_t i = 0; i < instances.size(); ++i) {
        const UiInstance &ui = instances[i];
        const auto match = last.find(ui.identity);
        if (!valid(ui, vertices) || match == last.end() || match->second == duplicate || current.at(ui.identity) != i) {
            continue;
        }
        const UiInstance &prev = before.instances[match->second];
        if (prev.count != ui.count || prev.texture != ui.texture || prev.variant != ui.variant) {
            continue;
        }
        const auto a = std::span(before.vertices).subspan(prev.first, prev.count);
        const auto b = vertices.subspan(ui.first, ui.count);
        if (!same_sprite(a, b)) {
            continue;
        }
        bool changed = false;
        for (size_t j = 0; j < b.size(); ++j) {
            changed |= a[j].x != b[j].x || a[j].y != b[j].y;
            b[j].x = std::lerp(a[j].x, b[j].x, t);
            b[j].y = std::lerp(a[j].y, b[j].y, t);
        }
        moved += changed;
    }
    return moved;
}

} // namespace scn
