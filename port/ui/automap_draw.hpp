// The automap's view and signs (automap_draw.cpp), for automap_view.cpp: where a box looks, how far the explored part
// reaches, the floors to step through, the icons and the player's arrow (as triangles, automap_chart.hpp's ChartMesh),
// and an area's name. Only arithmetic: no RmlUi, no game; the tests call them alone. -z is up, -x is
// right (map_right). The game's thread.
#pragma once

#include <span>
#include <string>
#include <vector>

#include "automap_chart.hpp"

namespace ui {

// A stretch of the map, world units
struct MapBounds {
    float x0 = 0, x1 = 0, z0 = 0, z1 = 0;
    bool any = false;
    double sum_x = 0, sum_z = 0; // of what was added: its middle is theirs by count
    int count = 0;
    void add(float x, float z, float half);
    void add(const MapBounds &other);
};

// What was explored of the areas (everything with a floor, revealed)
MapBounds automap_explored(std::span<const ChartArea> areas, bool reveal);

// How a box `width` x `height` pixels looks at the map
struct MapView {
    float x = 0, z = 0; // at its middle
    float pixels_per_unit = 0.01f;
};
// The whole of `bounds` in the box, with a margin; never closer than FULL_CLOSEST_FIT
MapView automap_fit(const MapBounds &bounds, float width, float height);
constexpr float FULL_CLOSEST_FIT = 6000.0f; // world units the box's height shows at least, fitted

// The next floor above (up) or below the height y that has something explored: its height; y itself when there is none
// (y grows downward)
float automap_next_floor(std::span<const ChartArea> areas, float y, bool up, bool reveal);
// The height about which the most of it lies: a place's to begin with, where the player is not
float automap_fullest_floor(std::span<const ChartArea> areas, bool reveal);

// What stands on the map
enum class MapIcon { item, remains, container, mechanism, way, save, merchant, heal, repair, door, door_open, door_locked,
                     enemy, talker, person, spawn, message };
constexpr int MAP_ICONS = 17;
MapIcon automap_marker_icon(int kind, int flags); // PORT_AUTOMAP_MARK_..., a door's as it stands
MapIcon automap_place_icon(int kind);  // PORT_AUTOMAP_PLACE_...
MapIcon automap_actor_icon(int kind);  // PORT_AUTOMAP_ACTOR_...
// its sign about (x, y), `size` pixels wide; strength: 1, less when it is done with or on another floor. A sign's
// vertices are as many whatever its size and strength
void automap_icon(ChartMesh &mesh, MapIcon icon, float x, float y, float size, float strength);
// Whether anything of the cell where (x, z) is was seen
bool automap_seen_at(const PortAutomapPlan &plan, float x, float z);
// ... or, where the cell has no floor (over a pit, over water), of a cell within `cells` of it
bool automap_seen_about(const PortAutomapPlan &plan, float x, float z, int cells);
// Whether the floor something at (x, y, z) is read from was seen: that very one, not one far above or below it; where
// the cell has none at that height, the nearest that has, within `cells`
bool automap_seen_before(const PortAutomapPlan &plan, float x, float y, float z, int cells);

// The player's arrow about (0, 0), `size` pixels from tip to back, pointing the way it faces (heading: radians, the
// game's yaw). Always as many vertices, so that a later one can be written over it.
void automap_arrow(ChartMesh &mesh, float heading, float size);

// What a sign says when it is pointed at: "Healing Potion", "Holds Healing Potion", "Remains, searched", "Way to Quiet
// Shore", "Save point". An item is named when the overlays' font can show its name (as automap_area_name), else "Item".
std::string automap_marker_label(const PortAutomapMarker &marker);
std::string automap_way_label(int to);
// ... whose place is not known yet; ... that only leads here from `from`
constexpr const char *UNKNOWN_WAY = "???";
std::string automap_way_in_label(int from);
// an enemy by its name in the game's book of creatures, else "Enemy"; a person's is not given away
std::string automap_actor_label(const PortAutomapActor &actor);
// a spot an enemy may still come from: whether it shows (one is left and none is out), and what it says
bool automap_spawn_shows(const PortAutomapSpawn &spawn);
std::string automap_spawn_label(const PortAutomapSpawn &spawn);
std::string automap_place_label(int kind); // PORT_AUTOMAP_PLACE_...

// A sign on the map that can be pointed at
struct MapSign {
    float x, y; // pixels
    std::string label;
};
// The signs within `reach` pixels of (x, y), the nearest first
std::vector<const MapSign *> automap_signs_at(std::span<const MapSign> signs, float x, float y, float reach);

// The name of the part of the world an area is in, as the game's own book of places has it in English; "Area 22" when
// it has none that the overlays' font can show
std::string automap_area_name(int map);

} // namespace ui
