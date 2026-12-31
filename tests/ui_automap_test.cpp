// The automap's drawing (port/ui/automap_chart.cpp, automap_draw.cpp): an area's lines and light rim from its
// triangles, only what was seen drawn and softly at its edge, other floors dimmer and under the player's, a border
// between two explored areas not drawn; the full map fitted to what was seen; the floors to step through; the signs;
// the arrow the way the player faces (-z up), its left the player's left; the names.
#include "automap_chart.hpp"
#include "automap_draw.hpp"
#include "automap_places.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace ui;

static bool english = true;

extern "C" {
#include "port/language.h"

const char *port_book_text(PortBook book, int id, int, const char *original) {
    return !english                                  ? original
           : book == PORT_BOOK_LOCATIONS && id == 2 ? "Quiet Shore"
           : book == PORT_BOOK_ITEMS && id == 4     ? "Healing Potion"
           : book == PORT_BOOK_CREATURES && id == 7 ? "Cave Rat"
                                                    : original;
}
}

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

// An area: its triangles, and the plan of them with what was seen
struct TestArea {
    int map;
    std::vector<PortAutomapTriangle> triangles;
    std::vector<PortAutomapLayer> layers;
    std::vector<uint8_t> seen;
    PortAutomapPlan plan{};
    AreaChart chart;

    explicit TestArea(int number, int width = 40, int height = 40)
        : map(number), layers(size_t(width) * size_t(height) * PORT_AUTOMAP_LAYERS),
          seen(size_t(width) * size_t(height)) {
        for (PortAutomapLayer &layer : layers) {
            layer = {PORT_AUTOMAP_NO_Y, PORT_AUTOMAP_NONE, 0};
        }
        plan = {map, 0, 0, width, height, layers.data(), seen.data(), 1};
    }
    TestArea(const TestArea &) = delete;
    TestArea &operator=(const TestArea &) = delete;

    void quad(const ChartPoint &a, const ChartPoint &b, const ChartPoint &c, const ChartPoint &d, bool floor) {
        for (const auto &[p, q, r] : {std::array{a, b, c}, std::array{a, c, d}}) {
            triangles.push_back({{{p.x, p.y, p.z}, {q.x, q.y, q.z}, {r.x, r.y, r.z}}, uint8_t(floor), 0, 0});
        }
    }
    // a floor over whole cells
    void floor(float x0, float z0, float x1, float z1, float y) {
        quad({x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}, true);
        for (int j = int(z0 / 100); j < int(z1 / 100); j++) {
            for (int i = int(x0 / 100); i < int(x1 / 100); i++) {
                PortAutomapLayer *cell = &layers[(size_t(j) * size_t(plan.width) + size_t(i)) * PORT_AUTOMAP_LAYERS];
                while (cell->y != PORT_AUTOMAP_NO_Y) {
                    cell++;
                }
                *cell = {int16_t(y), PORT_AUTOMAP_FLOOR, 0};
            }
        }
    }
    void wall(float x0, float z0, float x1, float z1, float y, float height = 300) {
        quad({x0, y, z0}, {x1, y, z1}, {x1, y - height, z1}, {x0, y - height, z0}, false);
    }
    void see(float x0, float z0, float x1, float z1) {
        for (int j = int(z0 / 100); j < int(z1 / 100); j++) {
            for (int i = int(x0 / 100); i < int(x1 / 100); i++) {
                seen[size_t(j) * size_t(plan.width) + size_t(i)] = 0xf;
            }
        }
    }
    const AreaChart &make() {
        const PortAutomapShape shape{map, triangles.data(), int(triangles.size()), nullptr, 0, 1};
        chart.build(shape);
        return chart;
    }
    ChartArea at(float x = 0, float y = 0, float z = 0) { return {&chart, &plan, x, y, z}; }
};

// The last triangle over a place (mesh pixels), mixed over what is under it: its colour
struct Seen {
    float r = 0, g = 0, b = 0, a = 0;
};
Seen look_at(const ChartMesh &mesh, float x, float y) {
    Seen out;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const ChartVertex &p = mesh.vertices[size_t(mesh.indices[i])], &q = mesh.vertices[size_t(mesh.indices[i + 1])],
                          &r = mesh.vertices[size_t(mesh.indices[i + 2])];
        const float d = (q.y - r.y) * (p.x - r.x) + (r.x - q.x) * (p.y - r.y);
        if (std::fabs(d) < 1e-6f) {
            continue;
        }
        const float u = ((q.y - r.y) * (x - r.x) + (r.x - q.x) * (y - r.y)) / d;
        const float v = ((r.y - p.y) * (x - r.x) + (p.x - r.x) * (y - r.y)) / d, w = 1 - u - v;
        if (u < 0 || v < 0 || w < 0) {
            continue;
        }
        const float a = (u * p.a + v * q.a + w * r.a) / 255;
        out.r = out.r * (1 - a) + u * p.r + v * q.r + w * r.r;
        out.g = out.g * (1 - a) + u * p.g + v * q.g + w * r.g;
        out.b = out.b * (1 - a) + u * p.b + v * q.b + w * r.b;
        out.a = out.a * (1 - a) + a;
    }
    return out;
}

// ... over a place in the world, a tenth of its units from the mesh's (0, 0)
Seen look_at_world(const ChartMesh &mesh, float x, float z) { return look_at(mesh, map_right(x), z); }

float lines_length(const AreaChart &chart, bool wall, bool inner) {
    float sum = 0;
    for (const ChartLine &line : chart.lines) {
        if (line.wall == wall && (line.nx == 0 && line.nz == 0) == inner) {
            sum += std::hypot(line.b.x - line.a.x, line.b.z - line.a.z);
        }
    }
    return sum;
}

ChartLook look(float floor_y = 0) {
    ChartLook l;
    l.reach_x = l.reach_z = 10000;
    l.pixels_per_unit = 0.1f;
    l.floor_y = floor_y;
    return l;
}

void lines() {
    // a room of two floors side by side, walls on three sides, open to the east
    TestArea t(1);
    t.floor(500, 500, 1500, 1500, 0);
    t.floor(1500, 500, 2500, 1500, 0);
    t.wall(500, 500, 2500, 500, 0);
    t.wall(500, 1500, 2500, 1500, 0);
    t.wall(500, 500, 500, 1500, 0);
    const AreaChart &chart = t.make();
    CHECK(std::fabs(lines_length(chart, true, false) - 5000) < 80); // (no line where the two floors meet)
    CHECK(std::fabs(lines_length(chart, false, false) - 1000) < 80);
    CHECK(lines_length(chart, true, true) == 0);
    CHECK(chart.floor_at(1000, 1000, 100, 160) && !chart.floor_at(1000, 1000, 300, 160) &&
          !chart.floor_at(100, 100, 0, 160));
    CHECK(!chart.rims.empty() && chart.coarse_rims.size() < chart.rims.size());
    for (const ChartRim &rim : chart.rims) {
        for (const ChartPoint &p : rim.p) { // (never past the floor)
            CHECK(p.x >= 499.9f && p.x <= 2500.1f && p.z >= 499.9f && p.z <= 1500.1f);
        }
    }

    // a wall across one floor, and a floor running on behind the outer wall: the wall is the line, the bare end is not
    TestArea u(2);
    u.floor(500, 500, 2500, 1500, 0);
    u.wall(1000, 500, 1000, 1500, 0);
    u.wall(2440, 500, 2440, 1500, 0);
    u.make();
    CHECK(std::fabs(lines_length(u.chart, true, true) - 2000) < 120);
    CHECK(std::fabs(lines_length(u.chart, false, false) - 5000) < 300);

    // a step is no edge, a drop is one
    TestArea v(3);
    v.floor(500, 500, 1500, 1500, 0);
    v.floor(1500, 500, 2500, 1500, 100);
    v.floor(2500, 500, 3500, 1500, 500);
    v.make();
    const bool step = std::any_of(v.chart.lines.begin(), v.chart.lines.end(),
                                  [](const ChartLine &l) { return l.a.x == 1500 && l.b.x == 1500; });
    const bool drop = std::any_of(v.chart.lines.begin(), v.chart.lines.end(),
                                  [](const ChartLine &l) { return l.a.x == 2500 && l.b.x == 2500; });
    CHECK(!step && drop);
}

void drawing() {
    TestArea t(1);
    t.floor(0, 0, 4000, 2000, 0);
    t.make();
    ChartMesh mesh;
    ChartArea areas[] = {t.at()};

    // nothing seen, nothing drawn; revealed, all of it
    chart_mesh(areas, look(), mesh);
    CHECK(mesh.indices.empty());
    ChartLook all = look();
    all.reveal = true;
    chart_mesh(areas, all, mesh);
    CHECK(look_at_world(mesh, 200, 100).a > 0.99f && look_at_world(mesh, 350, 50).a > 0.99f);

    // another area far below: left out where levels are kept apart, and never the first
    TestArea under(2);
    under.floor(0, 0, 4000, 2000, 3000);
    under.make();
    ChartArea levels[] = {t.at(), under.at()};
    const size_t alone = mesh.indices.size();
    chart_mesh(levels, all, mesh);
    CHECK(mesh.indices.size() > alone);
    all.levels_apart = 1650;
    chart_mesh(levels, all, mesh);
    CHECK(mesh.indices.size() == alone);
    all.floor_y = 9000;
    chart_mesh(levels, all, mesh);
    CHECK(!mesh.indices.empty());

    // the west half seen: there whole, softly gone a cell past it
    t.see(0, 0, 2000, 2000);
    chart_mesh(areas, look(), mesh);
    const Seen level = look_at_world(mesh, 100, 100);
    CHECK(level.a > 0.99f && std::fabs(level.r - 0x74) < 2 && std::fabs(level.b - 0x86) < 2);
    CHECK(look_at_world(mesh, 200.3f, 71.3f).a > 0.2f && look_at_world(mesh, 200.3f, 71.3f).a < 0.8f);
    CHECK(look_at_world(mesh, 230, 100).a == 0);
    CHECK(chart_seen(t.plan, 1000, 1000, 0) == 1 && chart_seen(t.plan, 3000, 1000, 0) == 0);

    // looked at from another height: dimmer; half as opaque when asked
    chart_mesh(areas, look(2000), mesh);
    CHECK(look_at_world(mesh, 100, 100).r < level.r * 0.7f && look_at_world(mesh, 100, 100).a > 0.99f);
    ChartLook thin = look();
    thin.opacity = 0.5f;
    chart_mesh(areas, thin, mesh);
    CHECK(std::fabs(look_at_world(mesh, 103.7f, 71.3f).a - 0.5f) < 0.02f);

    // only what is about the place asked for
    ChartLook far = look();
    far.x = 20000;
    far.reach_x = far.reach_z = 1000;
    chart_mesh(areas, far, mesh);
    CHECK(mesh.indices.empty());

    // two floors one over the other: the player's on top, whichever it is
    TestArea two(2);
    two.floor(0, 0, 2000, 2000, 0);
    two.floor(0, 0, 2000, 2000, 1000);
    two.see(0, 0, 2000, 2000);
    two.make();
    ChartArea both[] = {two.at()};
    chart_mesh(both, look(0), mesh);
    CHECK(std::fabs(look_at_world(mesh, 100, 100).r - level.r) < 2);
    chart_mesh(both, look(1000), mesh);
    CHECK(std::fabs(look_at_world(mesh, 100, 100).r - level.r) < 2);
}

// a wall that breaks across a floor that goes on behind it: a wall's line there, the floor whole up to it, none past it
void breakable() {
    TestArea t(1);
    t.floor(0, 0, 4000, 500, 0);
    t.wall(2030, 0, 2030, 500, 0, 400);
    for (PortAutomapTriangle &w : t.triangles) {
        w.breakable = w.floor == 0;
    }
    t.see(0, 0, 2000, 500);
    t.make();
    CHECK(t.chart.breakables.size() >= 2);
    ChartMesh mesh;
    const std::array areas{t.at()};
    chart_mesh(areas, look(), mesh);
    CHECK(look_at_world(mesh, 150.3f, 21.3f).a > 0.99f && look_at_world(mesh, 201.7f, 21.3f).a > 0.99f);
    CHECK(look_at_world(mesh, 205.3f, 21.3f).a < 0.02f && look_at_world(mesh, 209, 41.3f).a < 0.02f);
    CHECK(look_at_world(mesh, 203, 21.3f).b > 200); // (the line)
    // the edges of the floor beside it end there too
    CHECK(look_at_world(mesh, 198, 0.2f).a > 0.9f && look_at_world(mesh, 206, 0.2f).a < 0.02f);
}

void borders() {
    // two areas side by side, the second's frame 2000 east of the first's: a line between them until both are explored
    TestArea a(1), b(2);
    a.floor(0, 0, 2000, 1000, 0);
    b.floor(0, 0, 2000, 1000, 0);
    a.see(0, 0, 2000, 1000);
    a.make(), b.make();
    ChartArea areas[] = {a.at(), b.at(2000, 0, 0)};
    ChartMesh mesh;
    const auto line_there = [&] { return look_at_world(mesh, 200, 50).b > 0x86 + 15; };
    chart_mesh(areas, look(), mesh);
    CHECK(line_there());
    b.see(0, 0, 2000, 1000);
    chart_mesh(areas, look(), mesh);
    CHECK(!line_there() && look_at_world(mesh, 300, 50).a > 0.99f);
}

// Something to read, in a wall or on it: by the floor it is read from
void read_from() {
    // a hall, a wall two cells thick, another hall; and a hall far under the first
    TestArea t(1);
    t.floor(0, 0, 1000, 1000, 0);
    t.floor(1200, 0, 2200, 1000, 0);
    t.floor(0, 0, 1000, 1000, 1200);
    t.make();
    const auto shows = [&](float x, float y, float z) { return automap_seen_before(t.plan, x, y, z, 3); };
    const auto see = [&](int i, int j, uint8_t layers) { // a cell's
        t.seen[size_t(j) * size_t(t.plan.width) + size_t(i)] = layers;
    };
    CHECK(!shows(950, -200, 500) && !shows(1050, -200, 500)); // nothing seen
    see(9, 5, 2);
    CHECK(!shows(950, -200, 500)); // the hall under it only
    see(9, 5, 1);
    CHECK(shows(950, -200, 500) && !shows(950, 1000, 500) && !shows(950, -900, 500));
    CHECK(shows(1050, -200, 500) && !shows(1150, -200, 500)); // the side of the wall it is on
    CHECK(!shows(1050, -200, 900)); // the floor before it, not one farther along
    see(12, 5, 1);
    CHECK(shows(1150, -200, 500));
    CHECK(!shows(-9000, 0, 0) && !shows(NAN, 0, 0) && !shows(1700, -200, 1900));
}

void views() {
    TestArea t(1);
    t.floor(0, 0, 4000, 4000, 0);
    t.floor(0, 0, 1000, 1000, 1200);
    t.floor(0, 0, 500, 500, -900);
    t.see(1000, 1000, 2000, 1500);
    t.make();
    ChartArea areas[] = {t.at(100, 0, 0)};
    const MapBounds bounds = automap_explored(areas, false);
    CHECK(bounds.any && std::fabs(bounds.x0 - 1100) < 0.1f && std::fabs(bounds.x1 - 2100) < 0.1f &&
          std::fabs(bounds.z1 - 1500) < 0.1f);
    CHECK(automap_explored(areas, true).x1 > 4000);
    MapView view = automap_fit(bounds, 800, 600);
    CHECK(std::fabs(view.x - 1600) < 0.1f && std::fabs(view.z - 1250) < 0.1f);
    CHECK(std::fabs(view.pixels_per_unit - 600 / FULL_CLOSEST_FIT) < 1e-5f); // (a small part: not closer)
    view = automap_fit({0, 19000, 0, 1000, true}, 800, 600);
    CHECK(std::fabs(view.pixels_per_unit - 800.0f / 20000) < 1e-5f);

    // the floors above and below that were seen
    CHECK(automap_next_floor(areas, 0, false, false) == 0 && automap_next_floor(areas, 0, true, false) == 0);
    CHECK(std::fabs(automap_next_floor(areas, 0, false, true) - 1200) < 101);
    CHECK(std::fabs(automap_next_floor(areas, 0, true, true) + 900) < 101);
    CHECK(automap_next_floor(areas, 1200, false, true) == 1200);
    CHECK(automap_seen_at(t.plan, 1050, 1050) && !automap_seen_at(t.plan, 50, 50) && !automap_seen_at(t.plan, -50, 0) &&
          !automap_seen_at(t.plan, NAN, 0));
    // over a floor not seen, over no floor near what was seen, and far from it
    CHECK(automap_seen_about(t.plan, 1050, 1050, 3) && !automap_seen_about(t.plan, 50, 50, 3));
    CHECK(!automap_seen_about(t.plan, -9000, 1050, 3) && !automap_seen_about(t.plan, NAN, 0, 3));
    read_from();
}

void signs() {
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_MESSAGE, 0) == MapIcon::message);
    for (int i = 0; i < MAP_ICONS; i++) {
        ChartMesh mesh;
        automap_icon(mesh, static_cast<MapIcon>(i), 50, 50, 10, 1);
        CHECK(!mesh.indices.empty());
        for (const ChartVertex &v : mesh.vertices) {
            CHECK(std::fabs(v.x - 50) < 11 && std::fabs(v.y - 50) < 11);
        }
        ChartMesh faint;
        automap_icon(faint, static_cast<MapIcon>(i), 50, 50, 10, 0.4f);
        CHECK(look_at(faint, 50, 50).a < look_at(mesh, 50, 50).a);
        ChartMesh bigger;
        automap_icon(bigger, static_cast<MapIcon>(i), 0, 0, 23, 0.2f);
        CHECK(bigger.vertices.size() == mesh.vertices.size() && bigger.indices == mesh.indices); // (written over it)
    }
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_REMAINS, 0) == MapIcon::remains);
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_MECHANISM, 0) == MapIcon::mechanism);
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_DOOR, 0) == MapIcon::door);
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_DOOR, PORT_AUTOMAP_MARK_LOCKED) == MapIcon::door_locked);
    CHECK(automap_marker_icon(PORT_AUTOMAP_MARK_DOOR, PORT_AUTOMAP_MARK_OPEN) == MapIcon::door_open);
    CHECK(automap_place_icon(PORT_AUTOMAP_PLACE_MERCHANT) == MapIcon::merchant);
    CHECK(automap_actor_icon(PORT_AUTOMAP_ACTOR_ENEMY) == MapIcon::enemy);
    CHECK(automap_actor_icon(PORT_AUTOMAP_ACTOR_TALKER) == MapIcon::talker);
    CHECK(automap_actor_icon(PORT_AUTOMAP_ACTOR_PERSON) == MapIcon::person);
}

void arrow() {
    ChartMesh ahead, right, left;
    automap_arrow(ahead, 0, 20);            // yaw 0 faces -z: up
    automap_arrow(right, 1.5707963f, 20);   // the game's turn right adds to the yaw (PLAYER_AXIS_TURN_RIGHT)
    automap_arrow(left, -1.5707963f, 20);
    CHECK(ahead.vertices.size() == right.vertices.size() && ahead.indices == right.indices);
    CHECK(look_at(ahead, 0, -9).a > 0.9f && look_at(ahead, 0, 14).a == 0 && look_at(ahead, -9, -9).a == 0);
    CHECK(look_at(right, 9, 0).a > 0.9f && look_at(right, -14, 0).a == 0);
    CHECK(look_at(left, -9, 0).a > 0.9f && look_at(left, 14, 0).a == 0);
}

// The map is not the world's mirror image: what is ahead after a turn right is on the right of the picture, where the
// arrow then points
void handed() {
    TestArea t(1);
    t.floor(0, 0, 4000, 4000, 0);
    t.make();
    ChartArea areas[] = {t.at()};
    ChartLook about = look();
    about.reveal = true;
    // the player at the +x end of the floor, so that all of it is ahead once it has turned to face -x
    about.x = 3900, about.z = 2000;
    const float yaw = 1.5707963f, ahead_x = about.x - 1000 * std::sin(yaw); // Player_GetForwardVector
    CHECK(ahead_x < about.x && t.chart.floor_at(ahead_x, 2000, 0, 10));
    ChartMesh mesh;
    chart_mesh(areas, about, mesh);
    CHECK(look_at(mesh, 100, 0).a > 0.99f && look_at(mesh, -100, 0).a == 0);
}

void labels() {
    const auto said = [](int kind, int flags, int item) { return automap_marker_label({kind, flags, item, 0, 0, 0}); };
    CHECK(said(PORT_AUTOMAP_MARK_ITEM, 0, 4) == "Healing Potion" && said(PORT_AUTOMAP_MARK_ITEM, 0, 0) == "Item");
    CHECK(said(PORT_AUTOMAP_MARK_CONTAINER, 0, 4) == "Holds Healing Potion");
    CHECK(said(PORT_AUTOMAP_MARK_CONTAINER, PORT_AUTOMAP_MARK_DONE, 4) == "Opened");
    CHECK(said(PORT_AUTOMAP_MARK_REMAINS, PORT_AUTOMAP_MARK_DONE, 0) == "Remains, searched");
    CHECK(said(PORT_AUTOMAP_MARK_MECHANISM, 0, 0) == "Mechanism" && said(PORT_AUTOMAP_MARK_DOOR, 0, 0) == "Door");
    CHECK(said(PORT_AUTOMAP_MARK_DOOR, PORT_AUTOMAP_MARK_OPEN, 0) == "Door, open");
    CHECK(said(PORT_AUTOMAP_MARK_DOOR, PORT_AUTOMAP_MARK_LOCKED, 0) == "Door, locked");
    CHECK(automap_way_label(22) == "Way to Quiet Shore");
    const auto who = [](int kind, int creature) { return automap_actor_label({1, kind, creature, 0, 0, 0, 0}); };
    CHECK(who(PORT_AUTOMAP_ACTOR_ENEMY, 3) == "Enemy" && who(PORT_AUTOMAP_ACTOR_TALKER, 3) == "Someone to talk to");
    CHECK(who(PORT_AUTOMAP_ACTOR_PERSON, 3) == "Someone");
    // where an enemy may come: while one is left and none is out
    const auto spot = [](int left, int out) { return PortAutomapSpawn{1, 3, left, out, 0, 0, 0, 7}; };
    CHECK(automap_spawn_shows(spot(1, 0)) && !automap_spawn_shows(spot(2, 1)) && !automap_spawn_shows(spot(0, 0)));
    CHECK(automap_spawn_label(spot(2, 0)) == "Cave Rat, not here now (up to 2 more)");
    CHECK(automap_spawn_label(spot(1, 0)) == "Cave Rat, not here now (1 more)");
    CHECK(automap_spawn_label({1, 3, 1, 0, 0, 0, 0, -1}) == "Enemy, not here now (1 more)");
    CHECK(automap_place_label(PORT_AUTOMAP_PLACE_MERCHANT) == "Merchant");
    CHECK(said(PORT_AUTOMAP_MARK_MESSAGE, 0, 0) == "Message");
    english = false;
    CHECK(said(PORT_AUTOMAP_MARK_ITEM, 0, 4) == "Item" && said(PORT_AUTOMAP_MARK_CONTAINER, 0, 4) == "Holds something");
    english = true;

    const MapSign signs[] = {{100, 100, "far"}, {108, 100, "near"}, {300, 100, "elsewhere"}};
    const auto near = automap_signs_at(signs, 110, 100, 12);
    CHECK(near.size() == 2 && near[0]->label == "near" && near[1]->label == "far");
    CHECK(automap_signs_at(signs, 200, 100, 12).empty());
}

void names() {
    CHECK(automap_area_name(22) == "Quiet Shore" && automap_area_name(30) == "Area 30");
    english = false; // (the book's own names are in Japanese, which the overlays' font does not have)
    CHECK(automap_area_name(22) == "Area 22");
}

// one map a named place
void places() {
    const PortAutomapLink from10[] = {{11, 100, 5, 0}}, from11[] = {{10, -100, -5, 0}, {12, 0, 0, 200}, {22, 9, 9, 9}},
                          from12[] = {{13, 10, 0, 0}}, from22[] = {{11, -9, -9, -9}}, from60[] = {{61, 1, 0, 0}};
    std::vector<KnownArea> known = {{22, true, from22}, {60, true, from60}, {12, true, from12}, {10, true, from10},
                                    {13, true, {}},     {11, true, from11}, {62, true, {}}};
    // by the places' numbers whatever order they became known in; links within a place only, one-way ones too
    auto pages = automap_pages(known);
    CHECK(pages.size() == 4 && pages[0].place == 1 && pages[1].place == 2 && pages[2].place == 6 && pages[3].place == 6);
    CHECK(pages[0].areas.size() == 4 && pages[0].areas[0].map == 10 && pages[0].areas[0].x == 0);
    const auto at = [&](int map) {
        return *std::find_if(pages[0].areas.begin(), pages[0].areas.end(), [map](const PagedArea &a) { return a.map == map; });
    };
    CHECK(at(12).x == 100 && at(12).y == 5 && at(12).z == 200 && at(13).x == 110);
    CHECK(!pages[0].has(22) && pages[1].areas.size() == 1);
    // one not explored is neither on the map nor counted, but joins what is
    known[5].shows = false;
    known[0].shows = false;
    pages = automap_pages(known);
    CHECK(pages.size() == 3 && pages[0].areas.size() == 3 && !pages[0].has(11) && at(12).x == 100);
    // with nothing known that joins them, a map for each piece
    known.erase(known.begin() + 5);
    known[3].links = {};
    pages = automap_pages(known);
    CHECK(pages.size() == 4 && pages[0].has(10) && !pages[0].has(12) && pages[1].has(12) && pages[1].has(13));
    CHECK(automap_pages({}).empty() && automap_place_of(140) == 14 && automap_place_of(-1) == -1);
}

// a floor x0 to x1, z0 to z1 with walls along x
struct Hall {
    std::vector<PortAutomapTriangle> triangles;
    AreaChart chart;
    Hall(int map, float x0, float x1, float z0, float z1, float y) {
        const auto add = [&](std::initializer_list<ChartPoint> points, int floor) {
            PortAutomapTriangle t{};
            int i = 0;
            for (const ChartPoint &p : points) {
                t.p[i][0] = p.x, t.p[i][1] = p.y, t.p[i][2] = p.z;
                i++;
            }
            t.floor = floor;
            triangles.push_back(t);
        };
        add({{x0, y, z0}, {x1, y, z0}, {x1, y, z1}}, 1);
        add({{x0, y, z0}, {x1, y, z1}, {x0, y, z1}}, 1);
        for (float x : {x0, x1}) {
            add({{x, y, z0}, {x, y, z1}, {x, y - 800, z1}}, 0);
            add({{x, y, z0}, {x, y - 800, z1}, {x, y - 800, z0}}, 0);
        }
        PortAutomapShape shape{};
        shape.map = map;
        shape.triangles = triangles.data();
        shape.triangle_count = static_cast<int>(triangles.size());
        chart.build(shape);
    }
};

void crossings() {
    const Hall from(11, -300, 300, 0, 4000, 0), to(22, -300, 300, 0, 3000, 100);
    // to's frame puts its floor at from's end, at its height
    auto at = automap_crossings(from.chart, to.chart, 0, -100, 4000);
    CHECK(at.size() == 1 && std::fabs(at[0].x) < 40 && std::fabs(at[0].z - 4000) < 1 && std::fabs(at[0].y) < 1);
    at = automap_crossings(to.chart, from.chart, 0, 100, -4000); // and back
    CHECK(at.size() == 1 && std::fabs(at[0].z) < 1 && std::fabs(at[0].y - 100) < 1);
    CHECK(automap_crossings(from.chart, to.chart, 0, 600, 4000).empty()); // over another floor
    CHECK(automap_crossings(from.chart, to.chart, 0, -100, 5000).empty()); // farther on
    CHECK(automap_crossings(from.chart, to.chart, 550, -100, 4000).empty()); // a crack
}

// a place only looked into
void stretches() {
    ChartArea area{};
    area.whole = 0;
    area.openings = {{0, 0, 0}};
    CHECK(chart_shows(area, 0, 100, 0) > 0.55f && chart_shows(area, 0, 100, 0) < 0.65f);
    CHECK(chart_shows(area, 0, STRETCH_REACH + 1, 0) == 0 && chart_shows(area, 0, 100, STRETCH_HEIGHT + 1) == 0);
    area.whole = 0.5f; // (being come into: more of all of it)
    CHECK(chart_shows(area, 0, STRETCH_REACH + 1, 0) == 0.5f && chart_shows(area, 0, 0, 0) > 0.75f);
    area.whole = 1;
    CHECK(chart_shows(area, 0, 0, 0) == 1 && chart_shows(area, 9e4f, 0, 0) == 1);
}

void ways_clicked() {
    english = true;
    const WaySpot ways[] = {{100, 100, false}, {110, 100, false}, {104, 100, true}, {300, 300, true}};
    CHECK(automap_way_at(ways, 101, 100, 18) == 0 && automap_way_at(ways, 109, 100, 18) == 1);
    CHECK(automap_way_at(ways, 104, 100, 18) == 0); // (the dimmed one is nearest: of another level)
    CHECK(automap_way_at(ways, 305, 300, 18) == 3 && automap_way_at(ways, 330, 300, 18) == -1);
    CHECK(automap_way_at({}, 0, 0, 18) == -1);
    CHECK(automap_way_in_label(22) == "From Quiet Shore, one way");
}

void history() {
    MapHistory history;
    MapStop stop;
    CHECK(history.empty() && !history.back(&stop));
    history.leave({33, 1, 2, 0.5f, -10, 0});
    history.leave({22, 3, 4, 0.25f, 20, 2});
    CHECK(history.count() == 2 && history.back(&stop) && stop.map == 22 && stop.z == 4 && stop.floor == 2);
    CHECK(history.back(&stop) && stop.map == 33 && stop.pixels_per_unit == 0.5f && history.empty());
    history.leave({33});
    for (int i = 0; i < 100; i++) { // (the player's own is never dropped)
        history.leave({100 + i});
    }
    CHECK(history.count() == MapHistory::MOST && history.back(&stop) && stop.map == 199);
    while (!history.empty()) {
        history.back(&stop);
    }
    CHECK(stop.map == 33);
    history.leave({33});
    history.clear();
    CHECK(history.empty());
}

} // namespace

int main() {
    lines();
    drawing();
    breakable();
    borders();
    views();
    signs();
    arrow();
    handed();
    labels();
    names();
    places();
    crossings();
    stretches();
    ways_clicked();
    history();
    if (failures != 0) {
        std::printf("ui_automap: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_automap: all passed\n");
    return 0;
}
