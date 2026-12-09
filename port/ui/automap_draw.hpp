// The automap as shapes (automap_draw.cpp), for its view (automap_view.hpp): the plan's seen cells as rectangles (a
// row's run of one colour as one), the floors' edges, and the player's arrow, in a box's pixels. Only arithmetic: no
// RmlUi, no game; the tests call them alone. North is -z (up), east +x (right). The game's thread.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

extern "C" {
#include "port/automap.h"
}

namespace ui {

// Where a box shows the plan: the world point at its middle and how many pixels a world unit is
struct MapView {
    float width = 0, height = 0; // the box, pixels
    float centre_x = 0, centre_z = 0;
    float pixels_per_unit = 0.01f;
    float floor_y = 0; // the height whose floor is shown bright (the player's)
};

struct MapRect {
    float x, y, w, h; // pixels, from the box's top left
    uint32_t rgba;    // 0xRRGGBBAA, not premultiplied
};

struct MapArrow {
    float x[3], y[3]; // the tip, then the two back corners
};

// The full map: the explored part of the plan fitted to a box (the whole plan when nothing is seen yet), with a margin
MapView automap_full_view(const PortAutomapPlan &plan, const PortAutomapPlayer &player, float width, float height);
// The minimap: the player at the middle of a square box `side` pixels, `reach` world units from middle to edge
MapView automap_mini_view(const PortAutomapPlayer &player, float side, float reach);
// The seen cells and the floors' edges, inside the box
std::vector<MapRect> automap_rects(const PortAutomapPlan &plan, const MapView &view);
// The markers whose place was seen, inside the box: a small square each, in their kind's colour; one done, or on
// another floor than the player's, faint
std::vector<MapRect> automap_marker_rects(const PortAutomapPlan &plan, const MapView &view,
                                          std::span<const PortAutomapMarker> markers);
// The ways to other areas whose place was seen, inside the box: a hollow square each (in the ways' colour), faint
// on another floor than the player's
std::vector<MapRect> automap_way_rects(const PortAutomapPlan &plan, const MapView &view,
                                       std::span<const PortAutomapWay> ways);
// The full map's title: "Area 12", and the areas its seen ways lead to ("Area 12  ·  ways to 10, 22")
std::string automap_title(const PortAutomapPlan &plan, std::span<const PortAutomapWay> ways);
// The player's arrow, `size` pixels from tip to back, pointing the way it faces
MapArrow automap_arrow(const MapView &view, const PortAutomapPlayer &player, float size);

} // namespace ui
