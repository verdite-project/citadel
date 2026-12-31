// The automap's view and signs (automap_draw.hpp)
#include "automap_draw.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

extern "C" {
#include "port/language.h"
}

namespace ui {
namespace {

constexpr float MARGIN = 500.0f;     // about the explored part, world units
constexpr float FLOOR_APART = 400.0f; // floors this far apart are two
constexpr float FLOOR_BIN = 100.0f;
constexpr float READ_ABOVE = 150.0f, READ_BELOW = 450.0f; // the floor something is read from, about its own height

constexpr uint32_t DARK = 0x0b0d10ff; // about each sign, so that it stands off the floor
constexpr uint32_t ARROW = 0xe8c478ff; // the player (amber)

constexpr uint32_t ICON_COLOURS[MAP_ICONS] = {
    0xe8c478ff, // item (amber, as the arrow)
    0xd8d0c0ff, // remains (bone)
    0xc46a4aff, // container (ember)
    0xc8a0e0ff, // mechanism (violet)
    0x7cc8e0ff, // way (sea blue)
    0x8ed6a0ff, // save (green)
    0xe8d890ff, // merchant (straw)
    0xe89098ff, // heal (rose)
    0xb0b8c8ff, // repair (steel)
    0xc8a0e0ff, // door (violet, as the mechanisms)
    0xc8a0e0ff, // ... open
    0xc8a0e0ff, // ... locked
    0xe04c44ff, // enemy (red)
    0xf4f0e6ff, // someone to talk to (white)
    0xf4f0e6ff, // someone else
    0xe04c44d8, // where an enemy may come (the enemies' red, fainter)
    0xf0dca8ff, // something to read (parchment)
};

uint32_t faded(uint32_t rgba, float strength) {
    return (rgba & 0xffffff00u) |
           static_cast<uint32_t>(static_cast<float>(rgba & 0xffu) * std::clamp(strength, 0.0f, 1.0f) + 0.5f);
}

// A filled convex polygon with soft edges: a pixel more all round, fading to nothing. (Two corners each and no lines:
// with the cheats a map has a thousand signs.)
void solid(ChartMesh &mesh, std::span<const float> xy, uint32_t rgba) {
    const size_t corners = xy.size() / 2;
    const int first = static_cast<int>(mesh.vertices.size()), count = static_cast<int>(corners);
    float mx = 0, my = 0;
    for (size_t i = 0; i < corners; i++) {
        mx += xy[i * 2] / static_cast<float>(corners), my += xy[i * 2 + 1] / static_cast<float>(corners);
    }
    mesh.polygon(xy, rgba);
    // away from the middle, square to the side from corner i to the next
    const auto out_of = [&](size_t i) {
        const size_t j = (i + 1) % corners;
        const float dx = xy[j * 2] - xy[i * 2], dy = xy[j * 2 + 1] - xy[i * 2 + 1];
        const float length = std::max(std::hypot(dx, dy), 1e-4f);
        const float side = (xy[i * 2] - mx) * dy - (xy[i * 2 + 1] - my) * dx < 0 ? -1.0f : 1.0f;
        return std::array{dy / length * side, -dx / length * side};
    };
    for (size_t i = 0; i < corners; i++) {
        const auto a = out_of((i + corners - 1) % corners), b = out_of(i);
        const float x = a[0] + b[0], y = a[1] + b[1];
        const float far = 2.0f / std::max(x * x + y * y, 1.0f); // (a sharp corner's no farther than 2 pixels)
        ChartVertex v = mesh.vertices[static_cast<size_t>(first) + i];
        v.x += x * far, v.y += y * far;
        v.r = v.g = v.b = v.a = 0;
        mesh.vertices.push_back(v);
    }
    for (int i = 0; i < count; i++) {
        const int j = (i + 1) % count;
        mesh.indices.insert(mesh.indices.end(), {first + i, first + j, first + count + i, first + count + i, first + j,
                                                 first + count + j});
    }
}

// a regular polygon's corners
std::vector<float> ring(int corners, float x, float y, float radius, float turn) {
    std::vector<float> xy;
    for (int i = 0; i < corners; i++) {
        const float a = turn + static_cast<float>(i) * 6.2831853f / static_cast<float>(corners);
        xy.push_back(x + std::cos(a) * radius);
        xy.push_back(y + std::sin(a) * radius);
    }
    return xy;
}

template <typename Fn> void each_seen(std::span<const ChartArea> areas, bool reveal, Fn &&fn) {
    for (const ChartArea &area : areas) {
        const PortAutomapPlan &plan = *area.plan;
        if (plan.layers == nullptr || plan.seen == nullptr) {
            continue;
        }
        for (int j = 0; j < plan.height; j++) {
            for (int i = 0; i < plan.width; i++) {
                const size_t c = static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i);
                for (int k = 0; k < PORT_AUTOMAP_LAYERS; k++) {
                    const PortAutomapLayer &layer = plan.layers[c * PORT_AUTOMAP_LAYERS + static_cast<size_t>(k)];
                    if (layer.y == PORT_AUTOMAP_NO_Y) {
                        break;
                    }
                    if (reveal || (plan.seen[c] >> k & 1) != 0) {
                        fn(plan.x0 + (static_cast<float>(i) + 0.5f) * PORT_AUTOMAP_CELL + area.x,
                           static_cast<float>(layer.y) + area.y,
                           plan.z0 + (static_cast<float>(j) + 0.5f) * PORT_AUTOMAP_CELL + area.z);
                    }
                }
            }
        }
    }
}

} // namespace

void MapBounds::add(float x, float z, float half) {
    x0 = any ? std::min(x0, x - half) : x - half, x1 = any ? std::max(x1, x + half) : x + half;
    z0 = any ? std::min(z0, z - half) : z - half, z1 = any ? std::max(z1, z + half) : z + half;
    any = true;
    sum_x += static_cast<double>(x), sum_z += static_cast<double>(z);
    count++;
}

void MapBounds::add(const MapBounds &other) {
    if (!other.any) {
        return;
    }
    x0 = any ? std::min(x0, other.x0) : other.x0, x1 = any ? std::max(x1, other.x1) : other.x1;
    z0 = any ? std::min(z0, other.z0) : other.z0, z1 = any ? std::max(z1, other.z1) : other.z1;
    any = true;
    sum_x += other.sum_x, sum_z += other.sum_z;
    count += other.count;
}

MapBounds automap_explored(std::span<const ChartArea> areas, bool reveal) {
    MapBounds bounds;
    each_seen(areas, reveal, [&](float x, float, float z) { bounds.add(x, z, PORT_AUTOMAP_CELL / 2); });
    return bounds;
}

MapView automap_fit(const MapBounds &bounds, float width, float height) {
    MapView view;
    view.x = (bounds.x0 + bounds.x1) / 2;
    view.z = (bounds.z0 + bounds.z1) / 2;
    view.pixels_per_unit = std::min({width / (bounds.x1 - bounds.x0 + 2 * MARGIN),
                                     height / (bounds.z1 - bounds.z0 + 2 * MARGIN), height / FULL_CLOSEST_FIT});
    return view;
}

float automap_next_floor(std::span<const ChartArea> areas, float y, bool up, bool reveal) {
    // how much of each height past the one shown; its nearest, then the fullest of those about it
    std::vector<int> bins;
    each_seen(areas, reveal, [&](float, float at, float) {
        const float past = (up ? y - at : at - y) - FLOOR_APART;
        if (past >= 0) {
            const size_t bin = static_cast<size_t>(past / FLOOR_BIN);
            if (bin >= bins.size() && bin < 4096) {
                bins.resize(bin + 1);
            }
            if (bin < bins.size()) {
                bins[bin]++;
            }
        }
    });
    size_t first = 0;
    while (first < bins.size() && bins[first] == 0) {
        first++;
    }
    if (first == bins.size()) {
        return y;
    }
    size_t best = first;
    for (size_t b = first; b < bins.size() && b < first + static_cast<size_t>(FLOOR_APART / FLOOR_BIN); b++) {
        if (bins[b] > bins[best]) {
            best = b;
        }
    }
    const float past = FLOOR_APART + (static_cast<float>(best) + 0.5f) * FLOOR_BIN;
    return up ? y - past : y + past;
}

float automap_fullest_floor(std::span<const ChartArea> areas, bool reveal) {
    std::map<int, int> bins;
    each_seen(areas, reveal, [&](float, float y, float) { bins[static_cast<int>(std::floor(y / FLOOR_BIN))]++; });
    int best = 0, most = 0;
    for (const auto &[at, count] : bins) { // what is drawn bright with it: some 300 up and down
        int about = 0;
        for (auto it = bins.lower_bound(at - 3); it != bins.end() && it->first <= at + 3; ++it) {
            about += it->second;
        }
        if (about > most) {
            most = about, best = at;
        }
    }
    return (static_cast<float>(best) + 0.5f) * FLOOR_BIN;
}

MapIcon automap_marker_icon(int kind, int flags) {
    switch (kind) {
    case PORT_AUTOMAP_MARK_DOOR:
        return (flags & PORT_AUTOMAP_MARK_OPEN) != 0     ? MapIcon::door_open
               : (flags & PORT_AUTOMAP_MARK_LOCKED) != 0 ? MapIcon::door_locked
                                                         : MapIcon::door;
    case PORT_AUTOMAP_MARK_REMAINS: return MapIcon::remains;
    case PORT_AUTOMAP_MARK_CONTAINER: return MapIcon::container;
    case PORT_AUTOMAP_MARK_MECHANISM: return MapIcon::mechanism;
    case PORT_AUTOMAP_MARK_MESSAGE: return MapIcon::message;
    default: return MapIcon::item;
    }
}

MapIcon automap_place_icon(int kind) {
    switch (kind) {
    case PORT_AUTOMAP_PLACE_MERCHANT: return MapIcon::merchant;
    case PORT_AUTOMAP_PLACE_HEAL: return MapIcon::heal;
    case PORT_AUTOMAP_PLACE_REPAIR: return MapIcon::repair;
    default: return MapIcon::save;
    }
}

MapIcon automap_actor_icon(int kind) {
    switch (kind) {
    case PORT_AUTOMAP_ACTOR_TALKER: return MapIcon::talker;
    case PORT_AUTOMAP_ACTOR_PERSON: return MapIcon::person;
    default: return MapIcon::enemy;
    }
}

void automap_icon(ChartMesh &mesh, MapIcon icon, float x, float y, float size, float strength) {
    const uint32_t colour = faded(ICON_COLOURS[static_cast<int>(icon)], strength), dark = faded(DARK, strength);
    const float r = size / 2;
    const auto cross = [&](float half, float arm, uint32_t c) {
        solid(mesh, std::array{x - half, y - arm, x + half, y - arm, x + half, y + arm, x - half, y + arm}, c);
        solid(mesh, std::array{x - arm, y - half, x + arm, y - half, x + arm, y + half, x - arm, y + half}, c);
    };
    const auto upright = [&](float half, float up, uint32_t c) {
        solid(mesh, std::array{x - half, y - up, x + half, y - up, x + half, y + up, x - half, y + up}, c);
    };
    switch (icon) {
    case MapIcon::item: // a diamond
        solid(mesh, ring(4, x, y, r * 1.25f + 1.2f, 0), dark);
        solid(mesh, ring(4, x, y, r * 1.25f, 0), colour);
        break;
    case MapIcon::remains: // a disc
        solid(mesh, ring(12, x, y, r + 1, 0), dark);
        solid(mesh, ring(12, x, y, r, 0), colour);
        break;
    case MapIcon::container: // a square
        solid(mesh, ring(4, x, y, r * 1.25f + 1.4f, 0.7853982f), dark);
        solid(mesh, ring(4, x, y, r * 1.25f, 0.7853982f), colour);
        break;
    case MapIcon::mechanism: // a hexagon with a hole
    case MapIcon::repair:
        solid(mesh, ring(6, x, y, r * 1.2f + 1.2f, 0), dark);
        solid(mesh, ring(6, x, y, r * 1.2f, 0), colour);
        solid(mesh, ring(8, x, y, r * 0.45f, 0), dark);
        break;
    case MapIcon::way: // a hollow diamond
        solid(mesh, ring(4, x, y, r * 1.35f + 1.2f, 0), dark);
        solid(mesh, ring(4, x, y, r * 1.35f, 0), colour);
        solid(mesh, ring(4, x, y, r * 0.7f, 0), dark);
        break;
    case MapIcon::save: // a ring with a dot
        solid(mesh, ring(16, x, y, r * 1.2f + 1, 0), dark);
        solid(mesh, ring(16, x, y, r * 1.2f, 0), colour);
        solid(mesh, ring(16, x, y, r * 0.8f, 0), dark);
        solid(mesh, ring(10, x, y, r * 0.4f, 0), colour);
        break;
    case MapIcon::merchant: // a coin
        solid(mesh, ring(16, x, y, r * 1.2f + 1, 0), dark);
        solid(mesh, ring(16, x, y, r * 1.2f, 0), colour);
        solid(mesh, ring(4, x, y, r * 0.5f, 0.7853982f), dark);
        break;
    case MapIcon::heal: // a cross
        cross(r * 1.2f + 1, r * 0.4f + 1, dark);
        cross(r * 1.2f, r * 0.4f, colour);
        break;
    case MapIcon::door: // a door leaf with its handle
    case MapIcon::door_open: // ... the frame alone
    case MapIcon::door_locked: // ... a bar across it
        upright(r * 0.8f + 1.2f, r * 1.25f + 1.2f, dark);
        upright(r * 0.8f, r * 1.25f, colour);
        if (icon == MapIcon::door) {
            solid(mesh, ring(6, x + r * 0.35f, y + r * 0.1f, r * 0.25f, 0), dark);
        } else if (icon == MapIcon::door_open) {
            upright(r * 0.4f, r * 0.85f, dark);
        } else {
            solid(mesh, std::array{x - r * 1.3f, y - r * 0.4f, x + r * 1.3f, y - r * 0.4f, x + r * 1.3f, y + r * 0.4f,
                                   x - r * 1.3f, y + r * 0.4f}, dark);
            solid(mesh, std::array{x - r * 1.3f, y - r * 0.12f, x + r * 1.3f, y - r * 0.12f, x + r * 1.3f,
                                   y + r * 0.12f, x - r * 1.3f, y + r * 0.12f}, colour);
        }
        break;
    case MapIcon::enemy: // a triangle on its point
        solid(mesh, ring(3, x, y - r * 0.2f, r * 1.35f + 2.2f, 1.5707963f), dark);
        solid(mesh, ring(3, x, y - r * 0.2f, r * 1.35f, 1.5707963f), colour);
        break;
    case MapIcon::talker: { // a speech bubble
        const auto bubble = [&](float more, uint32_t c) {
            const float wide = r * 1.35f + more, high = r * 0.85f + more, cut = r * 0.4f, top = y - r * 0.3f;
            solid(mesh, std::array{x - r * 0.7f - more, top, x + r * 0.2f + more, top, x - r * 0.7f - more * 0.5f,
                                   y + r * 1.35f + more * 1.6f}, c);
            solid(mesh, std::array{x - wide + cut, top - high, x + wide - cut, top - high, x + wide, top - high + cut,
                                   x + wide, top + high - cut, x + wide - cut, top + high, x - wide + cut, top + high,
                                   x - wide, top + high - cut, x - wide, top - high + cut}, c);
        };
        bubble(1.2f, dark);
        bubble(0, colour);
        for (float dot = -1; dot <= 1; dot++) {
            solid(mesh, ring(6, x + dot * r * 0.65f, y - r * 0.3f, r * 0.17f, 0), dark);
        }
        break;
    }
    case MapIcon::spawn: { // a thin ring about a point
        const std::vector<float> xy = ring(14, x, y, r * 1.2f, 0);
        const float wide = std::max(size * 0.16f, 1.6f);
        const auto around = [&](float width, uint32_t c) { // (four rings of corners: soft, whole, whole, soft)
            const int first = static_cast<int>(mesh.vertices.size()), corners = static_cast<int>(xy.size() / 2);
            for (const float off : {-width / 2 - 0.5f, -width / 2 + 0.5f, width / 2 - 0.5f, width / 2 + 0.5f}) {
                const bool soft = std::fabs(off) > width / 2;
                const float k = (r * 1.2f + off) / (r * 1.2f);
                for (size_t i = 0; i < xy.size(); i += 2) {
                    const std::array at{x + (xy[i] - x) * k, y + (xy[i + 1] - y) * k};
                    mesh.polygon(at, soft ? c & 0xffffff00u : c); // (a corner alone: no triangle)
                }
            }
            for (int band = 0; band < 3; band++) {
                for (int i = 0; i < corners; i++) {
                    const int a = first + band * corners + i, b = first + band * corners + (i + 1) % corners;
                    mesh.indices.insert(mesh.indices.end(), {a, b, a + corners, a + corners, b, b + corners});
                }
            }
        };
        around(wide + 2, dark);
        around(wide, colour);
        solid(mesh, ring(8, x, y, r * 0.4f, 0), colour);
        break;
    }
    case MapIcon::message: // a page with lines
        upright(r * 1.0f + 1.2f, r * 1.25f + 1.2f, dark);
        upright(r * 1.0f, r * 1.25f, colour);
        for (int line = -1; line <= 1; line++) { // (the last one shorter)
            const float top = y + static_cast<float>(line) * r * 0.65f - r * 0.13f, right = line == 1 ? 0.1f : 0.65f;
            solid(mesh, std::array{x - r * 0.65f, top, x + r * right, top, x + r * right, top + r * 0.26f, x - r * 0.65f,
                                   top + r * 0.26f}, dark);
        }
        break;
    case MapIcon::person: { // a head over shoulders
        const auto figure = [&](float more, uint32_t c) {
            solid(mesh, std::array{x - r * 0.45f - more, y - more, x + r * 0.45f + more, y - more, x + r * 0.95f + more,
                                   y + r * 1.2f + more, x - r * 0.95f - more, y + r * 1.2f + more}, c);
            solid(mesh, ring(10, x, y - r * 0.65f, r * 0.55f + more, 0), c);
        };
        figure(1.2f, dark);
        figure(0, colour);
        break;
    }
    }
}

bool automap_seen_at(const PortAutomapPlan &plan, float x, float z) {
    if (plan.seen == nullptr || !std::isfinite(x) || !std::isfinite(z)) {
        return false;
    }
    const float i = std::floor((x - plan.x0) / PORT_AUTOMAP_CELL), j = std::floor((z - plan.z0) / PORT_AUTOMAP_CELL);
    return i >= 0 && j >= 0 && i < static_cast<float>(plan.width) && j < static_cast<float>(plan.height) &&
           plan.seen[static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i)] != 0;
}

bool automap_seen_about(const PortAutomapPlan &plan, float x, float z, int cells) {
    if (automap_seen_at(plan, x, z)) {
        return true;
    }
    if (plan.layers == nullptr || !std::isfinite(x) || !std::isfinite(z)) {
        return false;
    }
    const float i = std::floor((x - plan.x0) / PORT_AUTOMAP_CELL), j = std::floor((z - plan.z0) / PORT_AUTOMAP_CELL);
    if (i >= 0 && j >= 0 && i < static_cast<float>(plan.width) && j < static_cast<float>(plan.height) &&
        plan.layers[(static_cast<size_t>(j) * static_cast<size_t>(plan.width) + static_cast<size_t>(i)) *
                    PORT_AUTOMAP_LAYERS].y != PORT_AUTOMAP_NO_Y) {
        return false; // (a floor of its own, not seen)
    }
    for (int dj = -cells; dj <= cells; dj++) {
        for (int di = -cells; di <= cells; di++) {
            if (automap_seen_at(plan, x + static_cast<float>(di) * PORT_AUTOMAP_CELL,
                                z + static_cast<float>(dj) * PORT_AUTOMAP_CELL)) {
                return true;
            }
        }
    }
    return false;
}

bool automap_seen_before(const PortAutomapPlan &plan, float x, float y, float z, int cells) {
    if (plan.layers == nullptr || plan.seen == nullptr || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        return false;
    }
    const float i = std::floor((x - plan.x0) / PORT_AUTOMAP_CELL), j = std::floor((z - plan.z0) / PORT_AUTOMAP_CELL);
    const auto reach = static_cast<float>(cells);
    if (i < -reach || j < -reach || i >= static_cast<float>(plan.width) + reach ||
        j >= static_cast<float>(plan.height) + reach) {
        return false;
    }
    int nearest = cells * cells + 1;
    bool seen = false;
    for (int b = std::max(static_cast<int>(j) - cells, 0); b <= std::min(static_cast<int>(j) + cells, plan.height - 1);
         b++) {
        for (int a = std::max(static_cast<int>(i) - cells, 0); a <= std::min(static_cast<int>(i) + cells, plan.width - 1);
             a++) {
            const int di = a - static_cast<int>(i), dj = b - static_cast<int>(j), away = di * di + dj * dj;
            if (away > nearest || away > cells * cells) {
                continue;
            }
            const size_t c = static_cast<size_t>(b) * static_cast<size_t>(plan.width) + static_cast<size_t>(a);
            for (int k = 0; k < PORT_AUTOMAP_LAYERS; k++) { // (y grows downward)
                const PortAutomapLayer &layer = plan.layers[c * PORT_AUTOMAP_LAYERS + static_cast<size_t>(k)];
                if (layer.y == PORT_AUTOMAP_NO_Y) {
                    break;
                }
                const float below = static_cast<float>(layer.y) - y;
                if (below < -READ_ABOVE || below > READ_BELOW) {
                    continue;
                }
                const bool shows = (plan.seen[c] >> k & 1) != 0;
                seen = away < nearest ? shows : seen && shows; // (as near on both sides of a wall: both)
                nearest = away;
            }
        }
    }
    return seen;
}

void automap_arrow(ChartMesh &mesh, float heading, float size) {
    // the game's forward: (-sin yaw, -cos yaw) in x and z (Player_GetForwardVector); z is down on the map
    const float dx = map_right(-std::sin(heading)), dy = -std::cos(heading);
    const auto shape = [&](float tip, float back, float wide, float notch) {
        return std::array{dx * tip,  dy * tip,  -dx * back - dy * wide, -dy * back + dx * wide,
                          -dx * notch, -dy * notch, -dx * back + dy * wide, -dy * back - dx * wide};
    };
    // (two halves, each convex: the back is notched)
    const auto draw = [&](const std::array<float, 8> &p, uint32_t rgba) {
        solid(mesh, std::array{p[0], p[1], p[2], p[3], p[4], p[5]}, rgba);
        solid(mesh, std::array{p[0], p[1], p[4], p[5], p[6], p[7]}, rgba);
    };
    draw(shape(size * 0.6f + 2.4f, size * 0.42f + 1.6f, size * 0.38f + 1.8f, size * 0.22f + 1.6f), DARK);
    draw(shape(size * 0.6f, size * 0.42f, size * 0.38f, size * 0.22f), ARROW);
}

std::string automap_marker_label(const PortAutomapMarker &marker) {
    const char *name = marker.item > 0 ? port_book_text(PORT_BOOK_ITEMS, marker.item, 0, nullptr) : nullptr;
    const bool done = (marker.flags & PORT_AUTOMAP_MARK_DONE) != 0;
    switch (marker.kind) {
    case PORT_AUTOMAP_MARK_REMAINS: return done ? "Remains, searched" : "Remains";
    case PORT_AUTOMAP_MARK_CONTAINER:
        return done ? "Opened" : name != nullptr ? std::string("Holds ") + name : "Holds something";
    case PORT_AUTOMAP_MARK_MECHANISM: return done ? "Mechanism, used" : "Mechanism";
    case PORT_AUTOMAP_MARK_DOOR:
        return (marker.flags & PORT_AUTOMAP_MARK_OPEN) != 0     ? "Door, open"
               : (marker.flags & PORT_AUTOMAP_MARK_LOCKED) != 0 ? "Door, locked"
                                                                : "Door";
    case PORT_AUTOMAP_MARK_MESSAGE: return "Message";
    default: return name != nullptr ? name : "Item";
    }
}

std::string automap_way_label(int to) { return "Way to " + automap_area_name(to); }

std::string automap_way_in_label(int from) { return "From " + automap_area_name(from) + ", one way"; }

std::string automap_actor_label(const PortAutomapActor &actor) {
    if (actor.kind != PORT_AUTOMAP_ACTOR_ENEMY) {
        return actor.kind == PORT_AUTOMAP_ACTOR_TALKER ? "Someone to talk to" : "Someone";
    }
    const char *name = port_book_text(PORT_BOOK_CREATURES, actor.creature, 0, nullptr);
    return name != nullptr ? name : "Enemy";
}

bool automap_spawn_shows(const PortAutomapSpawn &spawn) { return spawn.left > 0 && spawn.out == 0; }

std::string automap_spawn_label(const PortAutomapSpawn &spawn) {
    const char *name = spawn.creature >= 0 ? port_book_text(PORT_BOOK_CREATURES, spawn.creature, 0, nullptr) : nullptr;
    return (name != nullptr ? name : std::string("Enemy")) + ", not here now (" +
           (spawn.left > 1 ? "up to " + std::to_string(spawn.left) : "1") + " more)";
}

std::string automap_place_label(int kind) {
    switch (kind) {
    case PORT_AUTOMAP_PLACE_MERCHANT: return "Merchant";
    case PORT_AUTOMAP_PLACE_HEAL: return "Healing";
    case PORT_AUTOMAP_PLACE_REPAIR: return "Repairs";
    default: return "Save point";
    }
}

std::vector<const MapSign *> automap_signs_at(std::span<const MapSign> signs, float x, float y, float reach) {
    std::vector<const MapSign *> near;
    const auto away = [&](const MapSign *sign) { return std::hypot(sign->x - x, sign->y - y); };
    for (const MapSign &sign : signs) {
        if (away(&sign) <= reach) {
            near.push_back(&sign);
        }
    }
    std::stable_sort(near.begin(), near.end(),
                     [&](const MapSign *a, const MapSign *b) { return away(a) < away(b); });
    return near;
}

std::string automap_area_name(int map) {
    const char *name = map >= 0 ? port_book_text(PORT_BOOK_LOCATIONS, map / 10, 0, nullptr) : nullptr;
    return name != nullptr ? name : "Area " + std::to_string(map);
}

} // namespace ui
