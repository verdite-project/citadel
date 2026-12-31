#include "automap_places.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace ui {

namespace {

constexpr float ONE_OPENING = 700.0f; // edges this near one another are of one opening
constexpr float OPENING_LEAST = 100.0f; // a narrower one is a crack between two meshes
constexpr float STEP = 60.0f; // looked at this often along an edge
constexpr float SAME_HEIGHT = 150.0f;

} // namespace

bool MapPage::has(int map) const {
    return std::any_of(areas.begin(), areas.end(), [map](const PagedArea &area) { return area.map == map; });
}

std::vector<MapPage> automap_pages(std::span<const KnownArea> known) {
    // the links within a place, both ways round (some tables lead one way only), and to areas not known themselves
    std::map<int, std::vector<PagedArea>> joined;
    std::vector<int> showing;
    for (const KnownArea &area : known) {
        for (const PortAutomapLink &link : area.links) {
            if (link.to != area.map && automap_place_of(link.to) == automap_place_of(area.map)) {
                joined[area.map].push_back({link.to, link.x, link.y, link.z});
                joined[link.to].push_back({area.map, -link.x, -link.y, -link.z});
            }
        }
        if (area.shows) {
            showing.push_back(area.map);
        }
    }
    std::sort(showing.begin(), showing.end()); // (by place too)
    std::vector<MapPage> pages;
    for (int map : showing) {
        if (std::any_of(pages.begin(), pages.end(), [map](const MapPage &page) { return page.has(map); })) {
            continue;
        }
        std::vector<PagedArea> reached{{map, 0, 0, 0}};
        for (size_t n = 0; n < reached.size(); n++) {
            const PagedArea from = reached[n];
            for (const PagedArea &to : joined[from.map]) {
                if (std::none_of(reached.begin(), reached.end(), [&](const PagedArea &r) { return r.map == to.map; })) {
                    reached.push_back({to.map, from.x + to.x, from.y + to.y, from.z + to.z});
                }
            }
        }
        MapPage page{automap_place_of(map), {}};
        for (const PagedArea &area : reached) {
            if (std::binary_search(showing.begin(), showing.end(), area.map)) {
                page.areas.push_back(area);
            }
        }
        pages.push_back(std::move(page));
    }
    return pages;
}

std::vector<ChartPoint> automap_crossings(const AreaChart &from, const AreaChart &to, float x, float y, float z) {
    struct Opening {
        ChartPoint sum; // of its pieces
        int pieces;
        ChartPoint middle() const {
            const auto n = static_cast<float>(pieces);
            return {sum.x / n, sum.y / n, sum.z / n};
        }
    };
    std::vector<Opening> openings;
    for (const ChartLine &line : from.lines) {
        if (line.wall || std::max(line.a.x, line.b.x) < to.x_min + x - STEP || std::min(line.a.x, line.b.x) > to.x_max + x + STEP ||
            std::max(line.a.z, line.b.z) < to.z_min + z - STEP || std::min(line.a.z, line.b.z) > to.z_max + z + STEP) {
            continue;
        }
        const float length = std::hypot(line.b.x - line.a.x, line.b.z - line.a.z);
        const int steps = std::max(static_cast<int>(length / STEP), 1);
        if (length < 1) {
            continue;
        }
        for (int i = 0; i < steps; i++) {
            const float k = (static_cast<float>(i) + 0.5f) / static_cast<float>(steps);
            const ChartPoint at{line.a.x + (line.b.x - line.a.x) * k, line.a.y + (line.b.y - line.a.y) * k,
                                line.a.z + (line.b.z - line.a.z) * k};
            if (!to.floor_at(at.x + line.nx * 20 - x, at.z + line.nz * 20 - z, at.y - y, SAME_HEIGHT)) {
                continue;
            }
            const auto near = std::find_if(openings.begin(), openings.end(), [&](const Opening &o) {
                const ChartPoint m = o.middle();
                return std::hypot(m.x - at.x, m.z - at.z) < ONE_OPENING && std::fabs(m.y - at.y) < 2 * SAME_HEIGHT;
            });
            Opening &o = near != openings.end() ? *near : openings.emplace_back(Opening{{0, 0, 0}, 0});
            o.sum.x += at.x, o.sum.y += at.y, o.sum.z += at.z;
            o.pieces++;
        }
    }
    std::vector<ChartPoint> middles;
    for (const Opening &o : openings) {
        if (static_cast<float>(o.pieces) * STEP >= OPENING_LEAST) {
            middles.push_back(o.middle());
        }
    }
    return middles;
}

int automap_way_at(std::span<const WaySpot> ways, float x, float y, float reach) {
    int best = -1;
    float nearest = reach;
    for (size_t i = 0; i < ways.size(); i++) {
        const float away = std::hypot(ways[i].x - x, ways[i].y - y);
        if (away > reach) {
            continue;
        }
        const bool same = best >= 0 && ways[i].other_level == ways[static_cast<size_t>(best)].other_level;
        if (best < 0 || (same ? away < nearest : !ways[i].other_level)) {
            best = static_cast<int>(i);
            nearest = away;
        }
    }
    return best;
}

void MapHistory::leave(const MapStop &now) {
    if (stops_.size() == MOST) {
        stops_.erase(stops_.begin() + 1);
    }
    stops_.push_back(now);
}

bool MapHistory::back(MapStop *to) {
    if (stops_.empty()) {
        return false;
    }
    *to = stops_.back();
    stops_.pop_back();
    return true;
}

} // namespace ui
