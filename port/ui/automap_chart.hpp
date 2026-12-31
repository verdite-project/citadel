// The automap's drawing as triangles (automap_chart.cpp): each area's floors as the collision mesh has them, a light
// rim along their walls, and lines where the floor ends or a wall stands on it, soft at the edge of what was seen.
// Only arithmetic: no RmlUi, no game; the tests call it alone. -z is up and -x is right (map_right). y grows downward.
//
// Two steps. AreaChart is what follows from an area's shape alone (once an area). chart_mesh draws the areas about a
// place at a scale (when the fog, the height or the scale changes); between, the mesh is only moved.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

extern "C" {
#include "port/automap.h"
}

namespace ui {

// A world x as the map has it, growing to the right. The game's world has -x on the right of one who faces -z: turning
// right adds to the yaw, whose forward is (-sin, -cos) in x and z, and a step right goes to -x. With +x on the right the
// map would be the world's mirror image. Its own inverse.
constexpr float map_right(float x) { return -x; }

struct ChartPoint {
    float x, y, z;
};

// Triangles by the square they cross, for a point's floors and walls
class ChartGrid {
  public:
    void build(std::span<const PortAutomapTriangle> triangles, bool floors, float reach);
    // the triangles of the square at (x, z)
    std::span<const uint32_t> at(float x, float z) const;

  private:
    float x0_ = 0, z0_ = 0;
    int width_ = 0, height_ = 0;
    std::vector<uint32_t> from_, list_;
};

struct ChartLine {
    ChartPoint a, b;
    float nx, nz; // away from the floor (0, 0: a wall with floor on both sides)
    bool wall;    // a wall stands there (else the floor just ends: a drop, or the area goes on in the next one)
};

// a piece of the light rim along a wall: how strong at each corner
struct ChartRim {
    ChartPoint p[3];
    float strength[3];
};

// a wall that breaks and stands whole, from above: what was seen this side of it does not show past it
struct ChartBreakable {
    float ax, az, bx, bz;
    float top, bottom;
};

struct AreaChart {
    int map = -1;
    unsigned version = 0; // PortAutomapShape::version
    float x_min = 0, x_max = 0, z_min = 0, z_max = 0;
    std::vector<PortAutomapTriangle> triangles;
    std::vector<ChartLine> lines;
    std::vector<ChartRim> rims;        // in small pieces, for a close look
    std::vector<ChartRim> coarse_rims; // in a quarter as many, for the minimap and the whole map
    std::vector<ChartBreakable> breakables;
    ChartGrid floors, walls;

    void build(const PortAutomapShape &shape);
    // a floor at (x, z) within `most` of height y
    bool floor_at(float x, float z, float y, float most) const;
};

// An area to draw: its chart, its fog, and where its frame begins in the frame drawn in
struct ChartArea {
    const AreaChart *chart;
    const PortAutomapPlan *plan;
    float x, y, z;
    // How much of it shows: all, 1. Less than that, only the stretches past these openings (in its frame) for sure,
    // fading into the distance; 0, no more than those
    float whole = 1;
    std::vector<ChartPoint> openings = {};
};
constexpr float STRETCH_REACH = 1800.0f;   // a stretch past an opening goes this far
constexpr float STRETCH_STRENGTH = 0.6f;   // ... and shows this strongly
constexpr float STRETCH_HEIGHT = 900.0f;   // ... what is this far above or below the opening has no part in it
// How strongly the area shows at a place of its own
float chart_shows(const ChartArea &area, float x, float z, float y);

struct ChartLook {
    float x = 0, z = 0;       // the mesh's (0, 0)
    float reach_x = 0, reach_z = 0; // drawn this far from it, world units
    float pixels_per_unit = 0.01f;
    float floor_y = 0;        // the height drawn bright
    float line = 1.5f;        // a wall's line, pixels
    float opacity = 1.0f;
    bool reveal = false;      // everything as if seen
    float levels_apart = 0;   // the other areas' parts farther than this above or below are left out (0: none)
};

struct ChartVertex {
    float x, y;         // pixels from the mesh's (0, 0)
    uint8_t r, g, b, a; // premultiplied
};

struct ChartMesh {
    std::vector<ChartVertex> vertices;
    std::vector<int> indices;
    void clear() { vertices.clear(), indices.clear(); }
    // a convex polygon of one colour (0xRRGGBBAA, not premultiplied)
    void polygon(std::span<const float> xy, uint32_t rgba);
    // a line `width` pixels wide with soft sides
    void line(float ax, float ay, float bx, float by, float width, uint32_t rgba_a, uint32_t rgba_b);
};

// The areas, the farthest in height first, then each one's lines over it; the first area drawn over the others at the
// same height
void chart_mesh(std::span<const ChartArea> areas, const ChartLook &look, ChartMesh &mesh);

// How much of the floor at (x, z), height y, was seen: 0 to 1, soft over a cell, but sharp at a wall that breaks
float chart_seen(const PortAutomapPlan &plan, float x, float z, float y,
                 std::span<const ChartBreakable> breakables = {});

} // namespace ui
