// The automap as shapes (port/ui/automap_draw.cpp): only seen cells drawn, the player's floor bright and others dim,
// a row's run of one colour one rectangle, a floor's edges where it ends, all inside the box; the full map fitted to
// what was seen; the minimap about the player; the arrow the way the player faces (north up).
#include "automap_draw.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace ui;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

constexpr uint32_t FLOOR = 0x8c93a0d0, BELOW = 0x3a404a90, EDGE = 0xa8c4e8f0;

// A plan of w x h cells from (0, 0), a floor at y in each cell [i0, i1] x [j0, j1], those seen
struct TestPlan {
    int w, h;
    std::vector<PortAutomapLayer> layers;
    std::vector<uint8_t> seen;
    PortAutomapPlan plan{};

    TestPlan(int width, int height)
        : w(width), h(height), layers(size_t(width) * size_t(height) * PORT_AUTOMAP_LAYERS),
          seen(size_t(width) * size_t(height)) {
        for (PortAutomapLayer &layer : layers) {
            layer = {PORT_AUTOMAP_NO_Y, PORT_AUTOMAP_NONE, 0};
        }
    }
    void floor(int i0, int j0, int i1, int j1, int16_t y, bool seen_too) {
        for (int j = j0; j <= j1; j++) {
            for (int i = i0; i <= i1; i++) {
                PortAutomapLayer *cell = &layers[(size_t(j) * size_t(w) + size_t(i)) * PORT_AUTOMAP_LAYERS];
                int k = 0;
                while (cell[k].y != PORT_AUTOMAP_NO_Y) {
                    k++;
                }
                cell[k] = {y, PORT_AUTOMAP_FLOOR, 0};
                if (seen_too) {
                    seen[size_t(j) * size_t(w) + size_t(i)] |= uint8_t(1u << k);
                }
            }
        }
    }
    const PortAutomapPlan &get() {
        plan = {1, 0, 0, w, h, layers.data(), seen.data(), 1};
        return plan;
    }
};

int count(const std::vector<MapRect> &rects, uint32_t rgba) {
    int n = 0;
    for (const MapRect &rect : rects) {
        n += rect.rgba == rgba;
    }
    return n;
}

void shapes() {
    TestPlan t(20, 20);
    t.floor(2, 2, 5, 3, 0, true);      // a seen floor, 4 x 2 cells
    t.floor(10, 10, 12, 10, 0, false); // not seen: not drawn
    t.floor(8, 2, 8, 2, 900, true);    // a seen floor far below
    const PortAutomapPlayer player{300, 0, 300, 0, 1, 1};
    MapView view = automap_mini_view(player, 400, 1000); // 0.2 pixels a unit: 20 a cell
    const std::vector<MapRect> rects = automap_rects(t.get(), view);
    CHECK(count(rects, FLOOR) == 2); // (a run a row)
    CHECK(count(rects, BELOW) == 1);
    CHECK(count(rects, EDGE) == 2 + 2 + 2 + 2); // (the long sides joined, the short ones a cell each)
    for (const MapRect &rect : rects) {
        CHECK(rect.x >= 0 && rect.y >= 0 && rect.x + rect.w <= 400.01f && rect.y + rect.h <= 400.01f);
        if (rect.rgba == FLOOR) {
            CHECK(std::fabs(rect.w - 80) < 0.01f && std::fabs(rect.h - 20) < 0.01f);
        }
    }
    // the first floor row's left edge: cell 2 at x 200, the player (x 300) at the middle (200 px)
    CHECK(std::fabs(rects[0].x - (200 + (200 - 300) * 0.2f)) < 0.01f);

    // clipped at the box: the player far west, the floor half out of it
    const PortAutomapPlayer west{-1700, 0, 300, 0, 1, 1};
    for (const MapRect &rect : automap_rects(t.get(), automap_mini_view(west, 400, 1000))) {
        CHECK(rect.x >= 0 && rect.x + rect.w <= 400.01f);
    }

    // nothing for an empty plan or a view with no scale
    PortAutomapPlan empty{};
    CHECK(automap_rects(empty, view).empty());
    view.pixels_per_unit = 0;
    CHECK(automap_rects(t.get(), view).empty());
}

void views() {
    TestPlan t(40, 30);
    t.floor(10, 5, 19, 14, 0, true); // seen: 10 x 10 cells, x 1000 to 2000, z 500 to 1500
    const PortAutomapPlayer player{1500, 0, 1000, 0, 1, 1};
    const MapView full = automap_full_view(t.get(), player, 800, 600);
    CHECK(std::fabs(full.centre_x - 1500) < 0.01f && std::fabs(full.centre_z - 1000) < 0.01f);
    CHECK(std::fabs(full.pixels_per_unit - 600.0f / 16 / PORT_AUTOMAP_CELL) < 1e-6f); // (10 cells and a margin)
    // nothing seen: the whole plan
    TestPlan unseen(40, 30);
    unseen.floor(0, 0, 0, 0, 0, false);
    const MapView whole = automap_full_view(unseen.get(), player, 800, 600);
    CHECK(std::fabs(whole.centre_x - 2000) < 0.01f && std::fabs(whole.centre_z - 1500) < 0.01f);

    const MapView mini = automap_mini_view(player, 300, 3000);
    CHECK(mini.width == 300 && mini.height == 300 && std::fabs(mini.pixels_per_unit - 0.05f) < 1e-6f);
}

void markers() {
    TestPlan t(20, 20);
    t.floor(2, 2, 5, 5, 0, true);
    t.floor(10, 10, 10, 10, 0, false);
    const PortAutomapPlayer player{300, 0, 300, 0, 1, 1};
    const MapView view = automap_mini_view(player, 400, 1000); // 20 pixels a cell: squares of 9
    const PortAutomapMarker list[] = {
        {PORT_AUTOMAP_MARK_ITEM, 0, 250, 0, 250},                         // seen
        {PORT_AUTOMAP_MARK_REMAINS, PORT_AUTOMAP_MARK_DONE, 350, 0, 350}, // seen, done: faint
        {PORT_AUTOMAP_MARK_CONTAINER, 0, 450, 2000, 450},                 // seen, far below: faint
        {PORT_AUTOMAP_MARK_ITEM, 0, 1050, 0, 1050},                       // not seen
        {PORT_AUTOMAP_MARK_KINDS, 0, 250, 0, 250},                        // no such kind
        {PORT_AUTOMAP_MARK_ITEM, 0, NAN, 0, 250},                         // not a place
    };
    const std::vector<MapRect> rects = automap_marker_rects(t.get(), view, list);
    CHECK(rects.size() == 3);
    if (rects.size() == 3) {
        CHECK(rects[0].rgba == 0xe8c478ff && std::fabs(rects[0].w - 9) < 0.01f);
        CHECK(std::fabs(rects[0].x + rects[0].w / 2 - (200 + (250 - 300) * 0.2f)) < 0.01f);
        CHECK(rects[1].rgba == (0xd8d0c000u | (0xffu / 3)));
        CHECK(rects[2].rgba == (0xc46a4a00u | (0xffu / 3)));
    }
    CHECK(automap_marker_rects(t.get(), view, {}).empty());
}

void ways() {
    TestPlan t(20, 20);
    t.floor(2, 2, 5, 5, 0, true);
    t.floor(10, 10, 10, 10, 0, false);
    const PortAutomapPlayer player{300, 0, 300, 0, 1, 1};
    const MapView view = automap_mini_view(player, 400, 1000); // 20 pixels a cell: hollow squares of 15
    const PortAutomapWay list[] = {
        {22, 250, 0, 250},    // seen
        {10, 450, 2000, 450}, // seen, far below: faint
        {22, 350, 0, 550},    // seen, to the same area again
        {30, 1050, 0, 1050},  // not seen: not drawn, not named
        {40, NAN, 0, 250},    // not a place
    };
    const std::vector<MapRect> rects = automap_way_rects(t.get(), view, list);
    CHECK(rects.size() == 12); // (four sides each)
    if (rects.size() == 12) {
        CHECK(rects[0].rgba == 0x7cc8e0ff && std::fabs(rects[0].w - 15) < 0.01f && std::fabs(rects[0].h - 2) < 0.01f);
        CHECK(std::fabs(rects[0].x + 7.5f - (200 + (250 - 300) * 0.2f)) < 0.01f);
        CHECK(rects[4].rgba == (0x7cc8e000u | (0xffu / 3)));
    }
    CHECK(automap_way_rects(t.get(), view, {}).empty());
    CHECK(automap_title(t.get(), list) == "Area 1  \u00b7  ways to 10, 22");
    CHECK(automap_title(t.get(), {}) == "Area 1");
}

void arrow() {
    const PortAutomapPlayer north{0, 0, 0, 0, 1, 1}; // yaw 0 faces -z: up
    const MapView view = automap_mini_view(north, 200, 1000);
    MapArrow a = automap_arrow(view, north, 10);
    CHECK(std::fabs(a.x[0] - 100) < 0.01f && a.y[0] < 100);
    CHECK(a.y[1] > 100 && a.y[2] > 100);
    const PortAutomapPlayer east{0, 0, 0, -1.5707963f, 1, 1}; // yaw -pi/2: forward (1, 0): east, right
    a = automap_arrow(view, east, 10);
    CHECK(a.x[0] > 105 && std::fabs(a.y[0] - 100) < 0.01f);
}

} // namespace

int main() {
    shapes();
    views();
    markers();
    ways();
    arrow();
    if (failures != 0) {
        std::printf("ui_automap: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_automap: all passed\n");
    return 0;
}
