// Which areas make one map (automap_places.cpp): those of a named place of the game's own book (a tenth of an area's
// number), where the game's link tables put them, and where a place goes on into another. Only arithmetic, as
// automap_chart.
#pragma once

#include <span>
#include <vector>

#include "automap_chart.hpp"

namespace ui {

constexpr int automap_place_of(int map) { return map >= 0 ? map / 10 : -1; }

// An area as far as it is known: whether it is on the map, and the areas its table leads to
struct KnownArea {
    int map;
    bool shows;
    std::span<const PortAutomapLink> links;
};

struct PagedArea {
    int map;
    float x, y, z; // where its frame begins in the page's
};

// One map: a place's areas that show, in the frame of the first (the least number)
struct MapPage {
    int place = -1;
    std::vector<PagedArea> areas;
    bool has(int map) const;
};

// The maps there are, by the place's number. Only links within a place join (between places the tables do not agree
// with one another); an area known but not on the map still joins those that are. A place in pieces that nothing known
// joins has a map for each.
std::vector<MapPage> automap_pages(std::span<const KnownArea> known);

// Where the floor of `from` goes on in `to`, whose frame begins at (x, y, z) in from's: the middle of each opening, in
// from's frame, on its own floor
std::vector<ChartPoint> automap_crossings(const AreaChart &from, const AreaChart &to, float x, float y, float z);

// A way on the full map, by where its sign stands on the screen
struct WaySpot {
    float x, y;
    bool other_level; // shown dimmed: not on the level looked at
};
// The way under the mouse at (x, y), at most `reach` from it: those of the level looked at first, of them the nearest.
// Whatever other sign is nearer (a door stands in many a way) does not count. -1: none
int automap_way_at(std::span<const WaySpot> ways, float x, float y, float reach);

// How the full map looked at a place, to come back to
struct MapStop {
    int map = -1; // the area whose frame the view is in
    float x = 0, z = 0, pixels_per_unit = 0;
    float floor_y = 0;
    int floor = 0;
};
// The places looked at before the one shown, the player's own first; empty on the player's own
class MapHistory {
  public:
    static constexpr size_t MOST = 32; // the oldest but the player's own go
    // another place is shown than `now`
    void leave(const MapStop &now);
    // the one before; false when there is none
    bool back(MapStop *to);
    void clear() { stops_.clear(); }
    bool empty() const { return stops_.empty(); }
    size_t count() const { return stops_.size(); }

  private:
    std::vector<MapStop> stops_;
};

} // namespace ui
