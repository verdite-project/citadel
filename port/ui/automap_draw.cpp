// The automap as shapes (automap_draw.hpp). Each seen cell shows its floor nearest the player's height: that floor
// bright when it is about the player's own (within PORT_AUTOMAP_SIGHT_UP), dim above or below; a bright floor's side
// with no floor like it beyond is its edge, drawn as a thin line. The look is the overlays' palette (stats.rcss).
#include "automap_draw.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ui {
namespace {

constexpr uint32_t FLOOR = 0x8c93a0d0;                 // the player's floor
constexpr uint32_t WALLED = 0xb4bccbe0;                // a wall rises from it
constexpr uint32_t ABOVE = 0x5a606b90;                 // a floor higher than the player's
constexpr uint32_t BELOW = 0x3a404a90;                 // a floor lower
constexpr uint32_t EDGE = 0xa8c4e8f0;                  // a floor's edge (ice)
constexpr float MARGIN_CELLS = 3;                      // the full map's margin about the explored part
constexpr int SAME_EDGE = 2 * PORT_AUTOMAP_SAME_FLOOR; // a neighbour's floor this near in height continues this one

const PortAutomapLayer *cell_layers(const PortAutomapPlan &plan, int i, int j) {
    return &plan.layers[(static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i)) *
                        PORT_AUTOMAP_LAYERS];
}

uint8_t cell_seen(const PortAutomapPlan &plan, int i, int j) {
    return plan.seen[static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i)];
}

// The seen layer of cell (i, j) nearest y, -1: none (or outside the plan)
int nearest_seen(const PortAutomapPlan &plan, int i, int j, float y) {
    if (i < 0 || j < 0 || i >= plan.width || j >= plan.height) {
        return -1;
    }
    const PortAutomapLayer *layers = cell_layers(plan, i, j);
    const uint8_t seen = cell_seen(plan, i, j);
    int best = -1;
    float best_d = 0;
    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        const float d = std::fabs(static_cast<float>(layers[k].y) - y);
        if ((seen & (1u << k)) != 0 && (best < 0 || d < best_d)) {
            best = k;
            best_d = d;
        }
    }
    return best;
}

// A floor near y in the neighbour (i, j), seen
bool continues(const PortAutomapPlan &plan, int i, int j, int y) {
    const int k = nearest_seen(plan, i, j, static_cast<float>(y));
    return k >= 0 && std::abs(cell_layers(plan, i, j)[k].y - y) <= SAME_EDGE;
}

// Rectangles clipped to the box; a row's runs of one colour joined
class Shapes {
  public:
    explicit Shapes(const MapView &view) : view_(view) {}
    void add(float x, float y, float w, float h, uint32_t rgba) {
        const float x0 = std::max(x, 0.0f), y0 = std::max(y, 0.0f);
        const float x1 = std::min(x + w, view_.width), y1 = std::min(y + h, view_.height);
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        if (!rects_.empty()) {
            MapRect &last = rects_.back();
            if (last.rgba == rgba && last.y == y0 && last.h == y1 - y0 && std::fabs(last.x + last.w - x0) < 0.01f) {
                last.w = x1 - last.x;
                return;
            }
        }
        rects_.push_back({x0, y0, x1 - x0, y1 - y0, rgba});
    }
    std::vector<MapRect> take() { return std::move(rects_); }

  private:
    const MapView &view_;
    std::vector<MapRect> rects_;
};

float to_px(const MapView &view, float x) { return view.width * 0.5f + (x - view.centre_x) * view.pixels_per_unit; }

float to_py(const MapView &view, float z) { return view.height * 0.5f + (z - view.centre_z) * view.pixels_per_unit; }

} // namespace

MapView automap_full_view(const PortAutomapPlan &plan, const PortAutomapPlayer &player, float width, float height) {
    int i0 = plan.width, i1 = -1, j0 = plan.height, j1 = -1;
    for (int j = 0; j < plan.height; j++) {
        for (int i = 0; i < plan.width; i++) {
            if (cell_seen(plan, i, j) != 0) {
                i0 = std::min(i0, i), i1 = std::max(i1, i);
                j0 = std::min(j0, j), j1 = std::max(j1, j);
            }
        }
    }
    if (i1 < 0) {
        i0 = 0, i1 = plan.width - 1, j0 = 0, j1 = plan.height - 1;
    }
    const float cells_w = static_cast<float>(i1 - i0 + 1) + 2 * MARGIN_CELLS;
    const float cells_h = static_cast<float>(j1 - j0 + 1) + 2 * MARGIN_CELLS;
    MapView view;
    view.width = width;
    view.height = height;
    view.centre_x = plan.x0 + (static_cast<float>(i0 + i1) + 1) * 0.5f * PORT_AUTOMAP_CELL;
    view.centre_z = plan.z0 + (static_cast<float>(j0 + j1) + 1) * 0.5f * PORT_AUTOMAP_CELL;
    view.pixels_per_unit = std::min(width / cells_w, height / cells_h) / PORT_AUTOMAP_CELL;
    view.floor_y = player.y;
    return view;
}

MapView automap_mini_view(const PortAutomapPlayer &player, float side, float reach) {
    MapView view;
    view.width = view.height = side;
    view.centre_x = player.x;
    view.centre_z = player.z;
    view.pixels_per_unit = reach > 0 ? side * 0.5f / reach : 0.01f;
    view.floor_y = player.y;
    return view;
}

std::vector<MapRect> automap_rects(const PortAutomapPlan &plan, const MapView &view) {
    Shapes fills(view), edges(view);
    if (plan.width <= 0 || plan.height <= 0 || plan.layers == nullptr || plan.seen == nullptr ||
        !(view.pixels_per_unit > 0)) {
        return {};
    }
    const float cell = PORT_AUTOMAP_CELL * view.pixels_per_unit;
    const float line = std::max(1.0f, std::min(2.0f, cell * 0.2f));
    // the cells inside the box
    const float half_w = view.width * 0.5f / view.pixels_per_unit, half_h = view.height * 0.5f / view.pixels_per_unit;
    const int i0 = std::max(0, static_cast<int>(std::floor((view.centre_x - half_w - plan.x0) / PORT_AUTOMAP_CELL)));
    const int i1 =
        std::min(plan.width - 1, static_cast<int>(std::floor((view.centre_x + half_w - plan.x0) / PORT_AUTOMAP_CELL)));
    const int j0 = std::max(0, static_cast<int>(std::floor((view.centre_z - half_h - plan.z0) / PORT_AUTOMAP_CELL)));
    const int j1 =
        std::min(plan.height - 1, static_cast<int>(std::floor((view.centre_z + half_h - plan.z0) / PORT_AUTOMAP_CELL)));
    for (int j = j0; j <= j1; j++) {
        const float y = to_py(view, plan.z0 + static_cast<float>(j) * PORT_AUTOMAP_CELL);
        for (int i = i0; i <= i1; i++) {
            const int k = nearest_seen(plan, i, j, view.floor_y);
            if (k < 0) {
                continue;
            }
            const PortAutomapLayer &layer = cell_layers(plan, i, j)[k];
            const float x = to_px(view, plan.x0 + static_cast<float>(i) * PORT_AUTOMAP_CELL);
            const float dy = static_cast<float>(layer.y) - view.floor_y;
            if (std::fabs(dy) > PORT_AUTOMAP_SIGHT_UP) {
                fills.add(x, y, cell, cell, dy < 0 ? ABOVE : BELOW); // (y grows downward: less is higher)
                continue;
            }
            fills.add(x, y, cell, cell, (layer.flags & PORT_AUTOMAP_WALL) != 0 ? WALLED : FLOOR);
            if (!continues(plan, i, j - 1, layer.y)) {
                edges.add(x, y, cell, line, EDGE);
            }
            if (!continues(plan, i, j + 1, layer.y)) {
                edges.add(x, y + cell - line, cell, line, EDGE);
            }
            if (!continues(plan, i - 1, j, layer.y)) {
                edges.add(x, y, line, cell, EDGE);
            }
            if (!continues(plan, i + 1, j, layer.y)) {
                edges.add(x + cell - line, y, line, cell, EDGE);
            }
        }
    }
    std::vector<MapRect> rects = fills.take();
    std::vector<MapRect> lines = edges.take();
    rects.insert(rects.end(), lines.begin(), lines.end());
    return rects;
}

namespace {

constexpr uint32_t MARK_COLOURS[PORT_AUTOMAP_MARK_KINDS] = {
    0xe8c478ff, // item (amber, as the arrow)
    0xd8d0c0ff, // remains (bone)
    0xc46a4aff, // container (ember)
};

// a colour made faint: its alpha a third
uint32_t faint(uint32_t rgba) { return (rgba & 0xffffff00u) | ((rgba & 0xffu) / 3); }

// any floor of the cell where (x, z) is was seen
bool seen_at(const PortAutomapPlan &plan, float x, float z) {
    const int i = static_cast<int>(std::floor((x - plan.x0) / PORT_AUTOMAP_CELL));
    const int j = static_cast<int>(std::floor((z - plan.z0) / PORT_AUTOMAP_CELL));
    return i >= 0 && j >= 0 && i < plan.width && j < plan.height && cell_seen(plan, i, j) != 0;
}

} // namespace

std::vector<MapRect> automap_marker_rects(const PortAutomapPlan &plan, const MapView &view,
                                          std::span<const PortAutomapMarker> markers) {
    Shapes shapes(view);
    if (plan.seen == nullptr || plan.width <= 0 || plan.height <= 0 || !(view.pixels_per_unit > 0)) {
        return {};
    }
    const float side = std::clamp(PORT_AUTOMAP_CELL * view.pixels_per_unit * 0.8f, 5.0f, 9.0f);
    for (const PortAutomapMarker &m : markers) {
        if (m.kind < 0 || m.kind >= PORT_AUTOMAP_MARK_KINDS || !std::isfinite(m.x) || !std::isfinite(m.z)) {
            continue;
        }
        const bool other_floor = std::fabs(m.y - view.floor_y) > PORT_AUTOMAP_SIGHT_UP;
        const bool dim = other_floor || (m.flags & PORT_AUTOMAP_MARK_DONE) != 0;
        if (!seen_at(plan, m.x, m.z)) {
            continue;
        }
        const uint32_t colour = MARK_COLOURS[m.kind];
        shapes.add(to_px(view, m.x) - side / 2, to_py(view, m.z) - side / 2, side, side, dim ? faint(colour) : colour);
    }
    return shapes.take();
}

namespace {
constexpr uint32_t WAY_COLOUR = 0x7cc8e0ffu; // the ways between areas (sea blue: none of the markers')
} // namespace

std::vector<MapRect> automap_way_rects(const PortAutomapPlan &plan, const MapView &view,
                                       std::span<const PortAutomapWay> ways) {
    Shapes shapes(view);
    if (plan.seen == nullptr || plan.width <= 0 || plan.height <= 0 || !(view.pixels_per_unit > 0)) {
        return {};
    }
    const float side = std::clamp(PORT_AUTOMAP_CELL * view.pixels_per_unit * 1.4f, 9.0f, 15.0f);
    const float line = 2.0f;
    for (const PortAutomapWay &way : ways) {
        if (!std::isfinite(way.x) || !std::isfinite(way.y) || !std::isfinite(way.z) || !seen_at(plan, way.x, way.z)) {
            continue;
        }
        const bool other_floor = std::fabs(way.y - view.floor_y) > PORT_AUTOMAP_SIGHT_UP;
        const uint32_t colour = other_floor ? faint(WAY_COLOUR) : WAY_COLOUR;
        const float left = to_px(view, way.x) - side / 2, top = to_py(view, way.z) - side / 2;
        shapes.add(left, top, side, line, colour);
        shapes.add(left, top + side - line, side, line, colour);
        shapes.add(left, top + line, line, side - 2 * line, colour);
        shapes.add(left + side - line, top + line, line, side - 2 * line, colour);
    }
    return shapes.take();
}

std::string automap_title(const PortAutomapPlan &plan, std::span<const PortAutomapWay> ways) {
    std::string title = "Area " + std::to_string(plan.map);
    std::vector<int> to;
    for (const PortAutomapWay &way : ways) {
        if (plan.seen != nullptr && seen_at(plan, way.x, way.z) &&
            std::find(to.begin(), to.end(), way.to) == to.end()) {
            to.push_back(way.to);
        }
    }
    std::sort(to.begin(), to.end());
    for (size_t i = 0; i < to.size(); i++) {
        title += (i == 0 ? "  \u00b7  ways to " : ", ") + std::to_string(to[i]);
    }
    return title;
}

MapArrow automap_arrow(const MapView &view, const PortAutomapPlayer &player, float size) {
    // the game's forward: (-sin yaw, -cos yaw) in x and z (Player_GetForwardVector); z is down on the map
    const float dx = -std::sin(player.heading), dy = -std::cos(player.heading);
    const float px = to_px(view, player.x), py = to_py(view, player.z);
    MapArrow arrow;
    arrow.x[0] = px + dx * size * 0.6f;
    arrow.y[0] = py + dy * size * 0.6f;
    arrow.x[1] = px - dx * size * 0.4f - dy * size * 0.35f;
    arrow.y[1] = py - dy * size * 0.4f + dx * size * 0.35f;
    arrow.x[2] = px - dx * size * 0.4f + dy * size * 0.35f;
    arrow.y[2] = py - dy * size * 0.4f - dx * size * 0.35f;
    return arrow;
}

} // namespace ui
