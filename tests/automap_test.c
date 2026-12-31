/* The automap's plan (port/platform/automap.c): floors into cells by height (one near another is one, the highest
   first), walls marking the floors they rise from, an area wider than the most cut to its middle, triangles that
   are not numbers left out; what the player sees (to the walls and closed doors, down from a ledge) and where it
   stood; its place and heading between the game's frames; an area's shape kept; the places used; areas kept and shown again; the full map's
   state and the game held under it; the ways between areas, walked or not, kept with the fog. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/automap.h"
#include "port/game_speed.h"
#include "port/mouse_lead.h"
#include "port/platform.h"

static uint64_t vblank;

/* a vblank is a second here, the newest due at its count */
double port_vblank_due_s(void) {
    return (double)vblank;
}

double port_vblank_wall_seconds(void) {
    return 1.0;
}

/* instant mouse look: off until `led` */
static int led;
static double hand_yaw, spent_yaw;

double port_mouse_lead_newest_s(void) {
    return led ? 1.0 : -1.0;
}

MouseTurn port_mouse_lead_hand(double at_s) {
    (void)at_s;
    return (MouseTurn){hand_yaw, 0.0};
}

double port_mouse_lead_spent_yaw(void) {
    return spent_yaw;
}

MouseLeadFrame port_mouse_lead_newest_frame(void) {
    MouseLeadFrame frame;

    memset(&frame, 0, sizeof(frame));
    frame.valid = led;
    return frame;
}

uint64_t port_vblank_count(void) {
    return vblank;
}

void port_log(const char *fmt, ...) {
    (void)fmt;
}

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static const PortAutomapLayer *layers_at(const PortAutomapPlan *plan, int i, int j) {
    return &plan->layers[((size_t)j * (size_t)plan->width + (size_t)i) * PORT_AUTOMAP_LAYERS];
}

/* a square floor from (x0, z0) to (x1, z1) at height y, as two triangles */
static void square(float x0, float z0, float x1, float z1, float y) {
    const float a[3][3] = {{x0, y, z0}, {x1, y, z0}, {x1, y, z1}};
    const float b[3][3] = {{x0, y, z0}, {x1, y, z1}, {x0, y, z1}};
    port_automap_build_floor(a, 0);
    port_automap_build_floor(b, 0);
}

static void player_at(int map, float x, float y, float z) {
    PortAutomapPlayer player = {x, y, z, 0.0f, map, 1};
    port_automap_set_player(&player);
}

static void plans(void) {
    const PortAutomapPlan *plan;
    unsigned version;

    CHECK(port_automap_plan() == NULL);
    port_automap_build_floor((const float[3][3]){{0, 0, 0}, {1, 0, 0}, {0, 0, 1}}, 0); /* (no build begun) */

    /* 0 to 5000 a side: 51 cells; a floor over it all at 0, one over its west half at -500, one at 50 (the same) */
    port_automap_build_begin(7, 0, 0, 5000, 5000);
    square(0, 0, 5000, 5000, 0);
    square(0, 0, 2500, 5000, -500);
    square(0, 0, 5000, 5000, 50);
    {
        const float wall[3][3] = {{1050, -300, 0}, {1050, 0, 0}, {1050, 0, 5000}}; /* along x = 1050 */
        const float nan_floor[3][3] = {{NAN, 0, 0}, {100, 0, 0}, {0, 0, 100}};
        port_automap_build_wall(wall, 0);
        port_automap_build_floor(nan_floor, 0);
    }
    CHECK(port_automap_plan() == NULL); /* (not shown until the build ends) */
    port_automap_build_end();
    plan = port_automap_plan();
    CHECK(plan != NULL && plan->map == 7 && plan->width == 51 && plan->height == 51);
    if (plan == NULL) {
        return;
    }
    CHECK(plan->x0 == 0 && plan->z0 == 0);
    /* the west: two floors, the higher (less y) first; the east one */
    CHECK(layers_at(plan, 3, 3)[0].y == -500 && layers_at(plan, 3, 3)[1].y == 0);
    CHECK(layers_at(plan, 3, 3)[2].y == PORT_AUTOMAP_NO_Y);
    CHECK(layers_at(plan, 40, 3)[0].y == 0 && layers_at(plan, 40, 3)[1].y == PORT_AUTOMAP_NO_Y);
    CHECK(layers_at(plan, 40, 3)[0].kind == PORT_AUTOMAP_FLOOR);
    /* the wall at x = 1050 (cell 10) marks the floor at 0 it rises from, not the one at -500 above its top */
    CHECK((layers_at(plan, 10, 20)[1].flags & PORT_AUTOMAP_WALL) != 0);
    CHECK((layers_at(plan, 10, 20)[0].flags & PORT_AUTOMAP_WALL) == 0);
    CHECK((layers_at(plan, 30, 20)[0].flags & PORT_AUTOMAP_WALL) == 0);
    /* nothing seen yet */
    CHECK(plan->seen[0] == 0);

    /* the player at (1000, 0, 1000): the floor about it seen, not the one over its head; far off not; it walked here */
    version = plan->version;
    player_at(7, 1000, 0, 1000);
    CHECK(plan->version != version);
    CHECK(plan->seen[10 * 51 + 10] == 2);
    CHECK(plan->seen[50 * 51 + 50] == 0);
    CHECK((layers_at(plan, 10, 10)[1].flags & PORT_AUTOMAP_WALKED) != 0);
    CHECK((layers_at(plan, 10, 10)[0].flags & PORT_AUTOMAP_WALKED) == 0);
    version = plan->version;
    player_at(7, 1000, 0, 1000);
    CHECK(plan->version == version); /* (nothing new) */
    player_at(8, 4000, 0, 4000);     /* (another area's place: not this plan's) */
    CHECK(plan->seen[40 * 51 + 40] == 0);
    {
        PortAutomapPlayer player = {4000, 0, 4000, 0, 7, 0}; /* (not in play) */
        port_automap_set_player(&player);
        CHECK(plan->seen[40 * 51 + 40] == 0);
    }

    /* a second area; the first shown again with what was seen */
    port_automap_build_begin(9, -100000, -50, 100000, 50); /* (wider than the most: cut to its middle) */
    square(-1000, -50, 1000, 50, 0);
    port_automap_build_end();
    plan = port_automap_plan();
    CHECK(plan->map == 9 && plan->width == PORT_AUTOMAP_MAX_CELLS && plan->height == 2);
    CHECK(fabsf(plan->x0 + plan->width * PORT_AUTOMAP_CELL * 0.5f) < PORT_AUTOMAP_CELL * 2);
    CHECK(port_automap_show(7) == 1);
    plan = port_automap_plan();
    CHECK(plan->map == 7 && plan->seen[10 * 51 + 10] == 2);
    CHECK(port_automap_show(11) == 0);
    CHECK(port_automap_plan()->map == 7);

    /* the player handed over a moment ago is in play; not after 10 vblanks */
    {
        PortAutomapPlayer out;
        vblank = 100;
        player_at(7, 1000, 0, 1000);
        port_automap_player(&out);
        CHECK(out.in_play == 1 && out.x == 1000);
        vblank = 111;
        port_automap_player(&out);
        CHECK(out.in_play == 0);
    }
}

/* one area as plans() builds it: 0 to 5000, a floor at 0 everywhere */
static void build_area(int map) {
    port_automap_build_begin(map, 0, 0, 5000, 5000);
    square(0, 0, 5000, 5000, 0);
    port_automap_build_end();
}

static void fog_kept(void) {
    const PortAutomapPlan *plan;
    uint8_t *data = NULL, *again = NULL;
    size_t size, size_again;
    unsigned fog;

    port_automap_forget();
    build_area(20);
    player_at(20, 1000, 0, 1000);
    build_area(21);
    player_at(21, 4000, 0, 4000);
    size = port_automap_serialize(&data);
    CHECK(data != NULL && size > 16 && memcmp(data, "STAAMAP", 8) == 0);
    if (data == NULL) {
        return;
    }

    /* forgotten, then read back: not built yet, so not shown; built again, each area has what was seen */
    port_automap_forget();
    fog = port_automap_fog_version();
    CHECK(port_automap_deserialize(data, size) == 1);
    CHECK(port_automap_fog_version() != fog);
    CHECK(port_automap_show(20) == 0);
    build_area(20);
    plan = port_automap_plan();
    CHECK(plan->map == 20 && plan->seen[10 * 51 + 10] == 1 && plan->seen[45 * 51 + 45] == 0);
    CHECK((layers_at(plan, 10, 10)[0].flags & PORT_AUTOMAP_WALKED) != 0);
    CHECK((layers_at(plan, 40, 40)[0].flags & PORT_AUTOMAP_WALKED) == 0);
    build_area(21);
    plan = port_automap_plan();
    CHECK(plan->seen[40 * 51 + 40] == 1 && plan->seen[5 * 51 + 5] == 0);
    /* the same bytes again from what was read */
    size_again = port_automap_serialize(&again);
    CHECK(size_again == size && again != NULL && memcmp(again, data, size) == 0);
    free(again);

    /* read onto built plans: what they had is replaced (area 21's walked floor cleared when the bytes say so) */
    player_at(21, 500, 0, 500);
    CHECK(port_automap_plan()->seen[5 * 51 + 5] == 1);
    CHECK(port_automap_deserialize(data, size) == 1);
    plan = port_automap_plan();
    CHECK(plan->map == 21 && plan->seen[5 * 51 + 5] == 0 && plan->seen[40 * 51 + 40] == 1);
    CHECK((layers_at(plan, 5, 5)[0].flags & PORT_AUTOMAP_WALKED) == 0);

    /* damaged or not ours: refused, nothing changed */
    fog = port_automap_fog_version();
    CHECK(port_automap_deserialize(data, size - 1) == 0);
    CHECK(port_automap_deserialize(data, 10) == 0);
    CHECK(port_automap_deserialize(NULL, 0) == 0);
    data[0] = 'X';
    CHECK(port_automap_deserialize(data, size) == 0);
    data[0] = 'S';
    data[16 + 4] = 0xFF; /* (the first area's width: past the most) */
    data[16 + 5] = 0xFF;
    CHECK(port_automap_deserialize(data, size) == 0);
    data[16 + 4] = 51;
    data[16 + 5] = 0;
    data[16 + 20 + 4] = 0; /* (the first run's count: 0) */
    CHECK(port_automap_deserialize(data, size) == 0);
    CHECK(port_automap_fog_version() == fog);
    CHECK(port_automap_plan()->seen[40 * 51 + 40] == 1);
    free(data);

    /* many reads of areas never built take no more room than they need */
    port_automap_forget();
    build_area(30);
    size = port_automap_serialize(&data);
    port_automap_forget(); /* (area 30 not built: each read makes a place for its fog) */
    for (int i = 0; i < 200; i++) {
        CHECK(port_automap_deserialize(data, size) == 1);
    }
    build_area(31);
    CHECK(port_automap_plan() != NULL && port_automap_plan()->map == 31);
    free(data);
}

static void markers(void) {
    PortAutomapMarker list[PORT_AUTOMAP_MARKERS + 4];
    const PortAutomapMarker *got = NULL;
    unsigned version;

    memset(list, 0, sizeof(list));
    port_automap_forget();
    build_area(40);
    CHECK(port_automap_markers_of(40, &got) == 0);
    list[0].kind = PORT_AUTOMAP_MARK_ITEM;
    list[0].x = 100;
    version = port_automap_plan()->version;
    port_automap_set_markers(40, list, 2);
    CHECK(port_automap_markers_of(40, &got) == 2 && got[0].x == 100);
    CHECK(port_automap_plan()->version != version); /* (drawn again) */
    version = port_automap_plan()->version;
    port_automap_set_markers(40, list, 2);
    CHECK(port_automap_plan()->version == version); /* (the same: not) */
    port_automap_set_markers(41, list, 3); /* (an area not built: none) */
    CHECK(port_automap_markers_of(41, &got) == 0 && port_automap_markers_of(40, &got) == 2);
    build_area(41);
    port_automap_set_markers(41, list, 3); /* (each area keeps its own) */
    CHECK(port_automap_markers_of(41, &got) == 3 && port_automap_markers_of(40, &got) == 2);
    port_automap_set_markers(40, list, PORT_AUTOMAP_MARKERS + 4);
    CHECK(port_automap_markers_of(40, &got) == PORT_AUTOMAP_MARKERS);
    port_automap_set_markers(40, NULL, 5);
    CHECK(port_automap_markers_of(40, &got) == 0);
    port_automap_set_markers(40, list, -1);
    CHECK(port_automap_markers_of(40, &got) == 0);
}

/* an area read off the disc, as src/game/ui/automap_disc.c has it built */
static void build_aside(int map, uint32_t parts) {
    const float floor[3][3] = {{0, 0, 0}, {5000, 0, 0}, {0, 0, 5000}};

    port_automap_build_begin(map, 0, 0, 5000, 5000);
    port_automap_build_parts(parts);
    port_automap_build_floor(floor, 0);
    port_automap_build_end_aside();
}

static void areas_not_been_to(void) {
    const PortAutomapPlace there[3] = {
        {PORT_AUTOMAP_PLACE_SAVE, 1000, 0, 1000}, {PORT_AUTOMAP_PLACE_HEAL, 1000, 0, 1000}, {9, 0, 0, 0}};
    PortAutomapPlace found[PORT_AUTOMAP_PLACES];
    const PortAutomapPlace *used = NULL;
    uint8_t *with = NULL, *without = NULL;
    size_t with_size, without_size;
    unsigned loads;

    port_automap = port_automap_defaults();
    port_automap.enabled = 1;
    port_automap_forget();
    build_area(40);
    player_at(40, 1000, 0, 1000);
    without_size = port_automap_serialize(&without);

    /* it is there, and yet neither shown nor seen, and no file knows of it */
    build_aside(41, 7);
    CHECK(port_automap_plan()->map == 40);
    CHECK(port_automap_shape(41) != NULL && port_automap_area_seen(41) == 0);
    CHECK(port_automap_parts_of(41, 0) == 7 && port_automap_parts_of(41, 1) == 0 && port_automap_parts_of(42, 0) == 0);
    with_size = port_automap_serialize(&with);
    CHECK(with_size == without_size && memcmp(with, without, with_size) == 0);
    free(with);

    /* the places there are, less those used */
    port_automap_set_found(40, there, 3);
    CHECK(port_automap_found_of(40, found) == 2 && port_automap_places_of(40, &used) == 0);
    port_automap_place_used(PORT_AUTOMAP_PLACE_SAVE);
    CHECK(port_automap_places_of(40, &used) == 1);
    CHECK(port_automap_found_of(40, found) == 1 && found[0].kind == PORT_AUTOMAP_PLACE_HEAL);
    port_automap_set_found(42, there, 2); /* (not built) */
    CHECK(port_automap_found_of(42, found) == 0);

    /* come into: built from the game, it is an area like any other */
    build_area(41);
    player_at(41, 1000, 0, 1000);
    with_size = port_automap_serialize(&with);
    CHECK(with_size > without_size && port_automap_area_seen(41) == 1);
    free(with);
    free(without);

    loads = port_automap_loads();
    port_automap_forget();
    CHECK(port_automap_loads() != loads && port_automap_shape(41) == NULL);
}

/* the player walks from area 50 (at its east edge) into 51 (at its west edge) */
static void walk_across(float z) {
    player_at(50, 4950, 0, z);
    port_automap_crossed(50, (const float[3]){4990, 0, z}, 51, (const float[3]){10, 0, z});
    player_at(51, 10, 0, z);
}

static void ways(void) {
    const PortAutomapWay *got = NULL;
    uint8_t *data = NULL;
    size_t size;

    port_automap_forget();
    vblank = 1000;
    build_area(50);
    build_area(51);
    CHECK(port_automap_show(50) == 1 && port_automap_ways(&got) == 0);

    /* a walked crossing: a way in each area, each to the other, where the player was in its frame */
    walk_across(2500);
    CHECK(port_automap_show(51) == 1);
    CHECK(port_automap_ways(&got) == 1 && got[0].to == 50 && got[0].x == 10 && got[0].z == 2500);
    CHECK(port_automap_show(50) == 1 && port_automap_ways(&got) == 1 && got[0].to == 51 && got[0].x == 4990);

    /* the same way again (near): not another; one far along the same edge: another */
    walk_across(2700);
    CHECK(port_automap_ways(&got) == 1);
    walk_across(4500);
    CHECK(port_automap_ways(&got) == 2); /* (area 51's, shown) */

    /* not walked: from far from where the player was last seen in the area left (a load, a warp), or the player
       last seen in another area, or long ago, or no plan for one of them, or not numbers */
    player_at(50, 100, 0, 100);
    port_automap_crossed(50, (const float[3]){4990, 0, 1000}, 51, (const float[3]){10, 0, 1000});
    player_at(52, 4950, 0, 1000);
    port_automap_crossed(50, (const float[3]){4990, 0, 1000}, 51, (const float[3]){10, 0, 1000});
    player_at(50, 4950, 0, 1000);
    vblank += 100;
    port_automap_crossed(50, (const float[3]){4990, 0, 1000}, 51, (const float[3]){10, 0, 1000});
    player_at(50, 4950, 0, 1000);
    port_automap_crossed(50, (const float[3]){4990, 0, 1000}, 99, (const float[3]){10, 0, 1000});
    port_automap_crossed(50, (const float[3]){NAN, 0, 1000}, 51, (const float[3]){10, 0, 1000});
    port_automap_crossed(50, (const float[3]){4990, 0, 1000}, 50, (const float[3]){10, 0, 1000});
    CHECK(port_automap_show(50) == 1 && port_automap_ways(&got) == 2);

    /* a crossing just past the area's floor (the player on the next one's): placed on the nearest of its own */
    player_at(50, 5150, 0, 300);
    port_automap_crossed(50, (const float[3]){5250, 0, 300}, 51, (const float[3]){10, 0, 300});
    CHECK(port_automap_show(50) == 1 && port_automap_ways(&got) == 3);
    if (port_automap_ways(&got) == 3) {
        const PortAutomapPlan *plan = port_automap_plan();
        const int i = (int)floorf((got[2].x - plan->x0) / PORT_AUTOMAP_CELL);
        CHECK(got[2].x < 5100 && i >= 0 && i < plan->width && got[2].z == 300 - fmodf(300 - plan->z0, 100) + 50);
    }

    /* at most PORT_AUTOMAP_WAYS an area */
    for (int i = 0; i < PORT_AUTOMAP_WAYS + 4; i++) {
        player_at(50, 4950, 0, 0);
        port_automap_crossed(50, (const float[3]){4990, -1000.0f * (float)i, 0}, 51, (const float[3]){10, 0, 0});
    }
    CHECK(port_automap_show(50) == 1 && port_automap_ways(&got) == PORT_AUTOMAP_WAYS);

    /* kept with the fog: read back after forgetting, each area's own */
    size = port_automap_serialize(&data);
    CHECK(data != NULL && data[8] == 4);
    port_automap_forget();
    CHECK(port_automap_deserialize(data, size) == 1);
    build_area(51);
    CHECK(port_automap_ways(&got) == 3 && got[0].to == 50 && got[0].x == 10); /* (the loop's one near the third) */
    build_area(50);
    CHECK(port_automap_ways(&got) == PORT_AUTOMAP_WAYS && got[1].z == 4500);
    /* damaged: a way's count past the most, refused */
    data[size - 8 - (size_t)3 * 16 - 4] = PORT_AUTOMAP_WAYS + 1; /* (the last area's: area 51, 3 ways, no places) */
    CHECK(port_automap_deserialize(data, size) == 0);
    free(data);

    /* version 1 (no ways) still read: one area, its way count taken off */
    port_automap_forget();
    build_area(60);
    player_at(60, 1000, 0, 1000);
    size = port_automap_serialize(&data);
    CHECK(data != NULL && size > 4);
    if (data != NULL) {
        data[8] = 1;
        port_automap_forget();
        CHECK(port_automap_deserialize(data, size - 12) == 1);
        build_area(60);
        CHECK(port_automap_plan()->seen[10 * 51 + 10] == 1 && port_automap_ways(&got) == 0);
        data[8] = 2; /* (version 2: ways, no places) */
        CHECK(port_automap_deserialize(data, size - 8) == 1);
        CHECK(port_automap_plan()->seen[10 * 51 + 10] == 1);
        data[8] = 5; /* (a later version: refused) */
        CHECK(port_automap_deserialize(data, size) == 0);
    }
    free(data);
}

/* 1 when the lowest floor of the cell at (i, j) was seen */
static int seen(int i, int j) {
    const PortAutomapPlan *plan = port_automap_plan();
    return (plan->seen[(size_t)j * (size_t)plan->width + (size_t)i] & 1) != 0;
}

/* a wall along x, from z0 to z1, 300 high */
static void wall_at_x(float x, float z0, float z1) {
    const float a[3][3] = {{x, -300, z0}, {x, 0, z0}, {x, 0, z1}};
    const float b[3][3] = {{x, -300, z0}, {x, 0, z1}, {x, -300, z1}};
    port_automap_build_wall(a, 0);
    port_automap_build_wall(b, 0);
}

static void sight(void) {
    PortAutomapBlock door[2] = {{{{2050, -300, 2000}, {2050, 0, 2000}, {2050, 0, 3000}}},
                                {{{2050, -300, 2000}, {2050, 0, 3000}, {2050, -300, 3000}}}};
    unsigned version;

    /* a wall across at x = 2050 but for a gap from z 2000 to 3000 */
    port_automap_forget();
    port_automap_build_begin(70, 0, 0, 5000, 5000);
    square(0, 0, 5000, 5000, 0);
    wall_at_x(2050, 0, 2000);
    wall_at_x(2050, 3000, 5000);
    port_automap_build_end();
    port_automap_set_blocks(70, door, 2); /* a closed door in the gap */
    player_at(70, 1000, 0, 2500);
    CHECK(seen(10, 25) && seen(18, 5) && seen(19, 25));
    CHECK(!seen(25, 25) && !seen(25, 5)); /* (behind the door, behind the wall) */
    version = port_automap_plan()->version;
    player_at(70, 1005, 0, 2500); /* (hardly moved: not looked again) */
    CHECK(port_automap_plan()->version == version);
    port_automap_set_blocks(70, NULL, 0); /* the door opens: what it hid is seen from where the player stands */
    player_at(70, 1005, 0, 2500);
    CHECK(seen(25, 25) && seen(38, 25));
    CHECK(!seen(25, 5) && !seen(45, 25)); /* (still behind the wall; past SIGHT) */

    /* a ledge: the floor 500 below its edge is seen from it, one 900 below is not, nor the ledge from below */
    port_automap_forget();
    port_automap_build_begin(71, 0, 0, 4000, 1000);
    square(1000, 0, 2000, 1000, 0);
    square(0, 0, 1000, 1000, 900);
    square(2000, 0, 4000, 1000, 500);
    port_automap_build_end();
    player_at(71, 1500, 0, 500);
    CHECK(seen(15, 5));
    CHECK(seen(25, 5));
    CHECK(!seen(5, 5));
    port_automap_forget();
    port_automap_build_begin(72, 0, 0, 4000, 1000);
    square(1000, 0, 2000, 1000, 0);
    square(2000, 0, 4000, 1000, 500);
    port_automap_build_end();
    player_at(72, 3000, 500, 500);
    CHECK(seen(30, 5) && !seen(15, 5));
}

/* a wall that breaks across a passage (x 0 to 4000, z 0 to 500), its faces at x = 2020 and 2260 */
static void passage(int map, int stands) {
    port_automap_build_begin(map, 0, 0, 4000, 500);
    square(0, 0, 4000, 500, 0);
    for (int n = 0; stands && n < 2; n++) {
        const float x = n == 0 ? 2020.0f : 2260.0f;
        const float a[3][3] = {{x, -400, 0}, {x, 0, 0}, {x, 0, 500}}, b[3][3] = {{x, -400, 0}, {x, 0, 500}, {x, -400, 500}};

        port_automap_build_breakable(a);
        port_automap_build_breakable(b);
    }
    port_automap_build_end();
}

static void breakable(void) {
    uint8_t *shape = NULL, *fog = NULL;
    size_t size, fog_size;

    /* it stands: seen up to it, and not the cells it is in, nor from right up against it */
    port_automap_forget();
    passage(75, 1);
    player_at(75, 1000, 0, 250);
    CHECK(seen(10, 2) && seen(19, 2) && !seen(20, 2) && !seen(21, 2) && !seen(23, 2) && !seen(30, 2));
    player_at(75, 1990, 0, 250);
    CHECK(seen(19, 2) && !seen(20, 2) && !seen(21, 2) && !seen(23, 2));
    /* its file keeps that it breaks */
    size = port_automap_shape_write(75, &shape);
    port_automap_forget();
    CHECK(port_automap_shape_read(shape, size) == 1);
    CHECK(port_automap_shape(75)->triangles[2].breakable && !port_automap_shape(75)->triangles[0].breakable);

    /* broken: seen past */
    passage(75, 0);
    player_at(75, 1600, 0, 250);
    CHECK(seen(20, 2) && seen(23, 2) && seen(30, 2));
    fog_size = port_automap_serialize(&fog);
    /* a map of now: all of it is kept, whatever stands there */
    passage(75, 1);
    CHECK(seen(16, 2) && seen(30, 2));
    /* a map from before it was known to be one: what lies past it is forgotten, the larger piece is not */
    fog[8] = 3;
    port_automap_forget();
    CHECK(port_automap_deserialize(fog, fog_size) == 1);
    CHECK(port_automap_shape_read(shape, size) == 1); /* (its shape read back tells nothing yet) */
    CHECK((port_automap_plan_of(75)->seen[2 * 41 + 30] & 1) != 0);
    passage(75, 1);
    CHECK(seen(16, 2) && seen(19, 2) && !seen(23, 2) && !seen(30, 2) && port_automap_area_seen(75));
    /* the same with the area built first; once: what is seen there later stays */
    CHECK(port_automap_deserialize(fog, fog_size) == 1);
    CHECK(seen(16, 2) && seen(19, 2) && !seen(23, 2) && !seen(30, 2));
    player_at(75, 3000, 0, 250);
    passage(75, 1);
    CHECK(seen(16, 2) && seen(30, 2));
    /* walked on both sides: kept, from an old map too */
    free(fog);
    fog_size = port_automap_serialize(&fog);
    fog[8] = 3;
    CHECK(port_automap_deserialize(fog, fog_size) == 1);
    CHECK(seen(16, 2) && seen(30, 2));
    /* the player's place is its middle, some 200 over its floor: walked there */
    player_at(75, 850, -205, 250);
    CHECK((layers_at(port_automap_plan(), 8, 2)[0].flags & PORT_AUTOMAP_WALKED) != 0);
    free(shape);
    free(fog);
}

static void between_frames(void) {
    PortAutomapPlayer out, turned = {200, 0, 0, 1.0f, 80, 1};

    /* a game frame each 2 vblanks; shown PORT_AUTOMAP_SHOWN_LATE behind the newest */
    port_automap_forget();
    build_area(80);
    build_area(81);
    vblank = 5000;
    player_at(80, 100, 0, 0);
    vblank = 5002;
    port_automap_set_player(&turned);
    vblank = 5004;
    turned.x = 300, turned.heading = -3.0f; /* (the short way round from 1.0 is up, through pi) */
    port_automap_set_player(&turned);
    vblank = 5005;
    port_automap_player_shown(5005, &out); /* at 5001: half way from 100 to 200 */
    CHECK(fabsf(out.x - 150) < 0.01f && fabsf(out.heading - 0.5f) < 0.001f);
    port_automap_player_shown(5005.5, &out); /* a picture half a vblank on */
    CHECK(fabsf(out.x - 175) < 0.01f && fabsf(out.heading - 0.75f) < 0.001f);
    vblank = 5007;
    port_automap_player_shown(5007, &out);
    CHECK(fabsf(out.x - 250) < 0.01f);
    CHECK(fabsf(out.heading - (float)remainder(1.0 + 0.5 * remainder(-4.0, 6.283185307179586), 6.283185307179586)) <
          0.001f);
    vblank = 5009;
    port_automap_player_shown(5009, &out); /* (past the newest: there) */
    CHECK(fabsf(out.x - 300) < 0.01f);

    /* a warp within the area is not slid through */
    turned.x = 4000;
    vblank = 5010;
    port_automap_set_player(&turned);
    vblank = 5013;
    port_automap_player_shown(5013, &out);
    CHECK(fabsf(out.x - 4000) < 0.01f);

    /* instant mouse look: turned to the hand, less the turns the frame already had */
    led = 1;
    spent_yaw = 0.2;
    hand_yaw = 0.5;
    vblank = 5020;
    turned.heading = 1.0f;
    port_automap_set_player(&turned);
    vblank = 5022;
    port_automap_set_player(&turned);
    vblank = 5025;
    port_automap_player_shown(5025, &out);
    CHECK(fabsf(out.heading - 1.3f) < 0.001f);
    led = 0;

    /* over the border into an area whose place the one left tells: the way goes on in the new one's frame */
    port_automap_forget();
    port_automap_build_begin(82, 0, 0, 1000, 1000);
    square(0, 0, 1000, 1000, 0);
    port_automap_build_link(83, (const float[3]){1000, 0, 0});
    port_automap_build_end();
    vblank = 6000;
    player_at(82, 950, 0, 500);
    port_automap_build_begin(83, 0, 0, 1000, 1000);
    square(0, 0, 1000, 1000, 0);
    port_automap_build_end();
    vblank = 6002;
    player_at(83, 50, 0, 500);
    vblank = 6005;
    port_automap_player_shown(6005, &out);
    CHECK(out.map == 83 && fabsf(out.x - 0) < 0.01f);
}

static void who_is_there(void) {
    PortAutomapPlayer player = {100, 0, 100, 0, 84, 1};
    PortAutomapActor list[3] = {{7, PORT_AUTOMAP_ACTOR_ENEMY, 21, 84, 100, 10, 200},
                                {8, PORT_AUTOMAP_ACTOR_TALKER, 25, 85, 500, 0, 500},
                                {9, PORT_AUTOMAP_ACTOR_ENEMY, 21, 84, 0, 0, 0}};
    const PortAutomapActor *shown = NULL;

    port_automap_forget();
    build_area(84);
    CHECK(port_automap_actors_shown(7000, &shown) == 0);
    vblank = 7000;
    port_automap_set_actors(list, 3);
    port_automap_set_player(&player);
    vblank = 7002;
    list[0].x = 200;          /* it walks */
    list[1].x = 4000;         /* put elsewhere */
    port_automap_set_actors(list, 2); /* (the third is dead) */
    port_automap_set_player(&player);
    vblank = 7005;
    CHECK(port_automap_actors_shown(7005, &shown) == 2); /* at 7001: half way, as the player is */
    CHECK(shown[0].id == 7 && fabsf(shown[0].x - 150) < 0.01f && shown[0].z == 200 && shown[0].kind == 0);
    CHECK(shown[1].id == 8 && shown[1].x == 4000 && shown[1].map == 85 && shown[1].creature == 25);
    /* the game held (the full map open): as they were last */
    vblank = 7100;
    CHECK(port_automap_actors_shown(7100, &shown) == 2 && shown[0].x == 200);
    port_automap_set_actors(NULL, 3);
    port_automap_set_player(&player);
    vblank = 7110;
    CHECK(port_automap_actors_shown(7110, &shown) == 0);
    list[0].x = NAN;
    port_automap_set_actors(list, 2);
    port_automap_set_player(&player);
    vblank = 7116;
    CHECK(port_automap_actors_shown(7116, &shown) == 1);
    port_automap_forget();
    CHECK(port_automap_actors_shown(7116, &shown) == 0);
}

static void places(void) {
    const PortAutomapPlace *got = NULL;
    uint8_t *data = NULL;
    size_t size;

    port_automap = port_automap_defaults();
    port_automap.enabled = 1;
    port_automap_forget();
    build_area(90);
    vblank = 7000;
    player_at(90, 1000, 0, 1000);
    port_automap_place_used(PORT_AUTOMAP_PLACE_SAVE);
    port_automap_place_used(PORT_AUTOMAP_PLACE_SAVE); /* (the same) */
    port_automap_place_used(PORT_AUTOMAP_PLACE_HEAL);
    port_automap_place_used(PORT_AUTOMAP_PLACE_KINDS); /* (no such kind) */
    port_automap.enabled = 0;
    port_automap_place_used(PORT_AUTOMAP_PLACE_REPAIR); /* (the automap off) */
    port_automap.enabled = 1;
    CHECK(port_automap_places_of(90, &got) == 2 && got[0].kind == PORT_AUTOMAP_PLACE_SAVE && got[0].x == 1000);
    CHECK(port_automap_places_of(91, &got) == 0);
    size = port_automap_serialize(&data);
    port_automap_forget();
    CHECK(port_automap_deserialize(data, size) == 1);
    CHECK(port_automap_places_of(90, &got) == 2 && got[1].kind == PORT_AUTOMAP_PLACE_HEAL && got[1].z == 1000);
    data[size - 36] = 9; /* (the first place's kind: none) */
    CHECK(port_automap_deserialize(data, size) == 0);
    free(data);
    port_automap_forget();
}

static void shapes(void) {
    const PortAutomapShape *shape;
    uint8_t *data = NULL, *fog = NULL;
    size_t size, fog_size;

    port_automap_forget();
    port_automap_build_begin(95, 0, 0, 1000, 1000);
    square(0, 0, 1000, 1000, 0);
    wall_at_x(500, 0, 1000);
    port_automap_build_link(96, (const float[3]){1, 2, 3});
    port_automap_build_end();
    player_at(95, 250, 0, 500);
    size = port_automap_shape_write(95, &data);
    fog_size = port_automap_serialize(&fog);
    CHECK(data != NULL && size > 24 && memcmp(data, "STASHAP", 8) == 0);
    CHECK(port_automap_shape_write(96, &(uint8_t *){NULL}) == 0);

    /* a later run: the fog, then the shape read back: built, seen, not shown */
    port_automap_forget();
    CHECK(port_automap_deserialize(fog, fog_size) == 1);
    CHECK(port_automap_area_seen(95) == 1 && port_automap_shape(95) == NULL);
    CHECK(port_automap_shape_read(data, size) == 1);
    shape = port_automap_shape(95);
    CHECK(port_automap_plan() == NULL && shape != NULL && shape->triangle_count == 4 && shape->link_count == 1);
    if (shape != NULL) {
        CHECK(shape->links[0].to == 96 && shape->links[0].z == 3 && !shape->triangles[2].floor);
        CHECK(port_automap_plan_of(95)->seen[5 * 11 + 2] == 1 && port_automap_plan_of(95)->seen[5 * 11 + 8] == 0);
    }
    CHECK(port_automap_shape_read(data, size - 1) == 0 && port_automap_shape_read(data, 10) == 0);
    data[0] = 'X';
    CHECK(port_automap_shape_read(data, size) == 0);

    /* a script puts another part of the floor there, to the west: what was seen stays where it was */
    port_automap_build_begin(95, -500, 0, 1000, 1000);
    square(-500, 0, 1000, 1000, 0);
    wall_at_x(500, 0, 1000);
    port_automap_build_end();
    CHECK(port_automap_plan()->width == 16 && seen(7, 5) && !seen(13, 5) && !seen(1, 5));
    /* ... and a fog saved before it did goes the same way */
    CHECK(port_automap_deserialize(fog, fog_size) == 1);
    CHECK(port_automap_plan()->width == 16 && seen(7, 5) && !seen(13, 5) && !seen(1, 5));
    free(data);
    free(fog);
}

static void spawns(void) {
    const PortAutomapSpawn list[2] = {{12, 3, 9, 9, 100, 5, 200, 0}, {63, 1, 0, 0, 700, 0, 200, 41}};
    const PortAutomapSpawn *got = NULL;
    uint8_t *data = NULL;
    size_t size;
    unsigned version;

    port_automap_forget();
    CHECK(port_automap_spawns_of(97, &got) == 0);
    port_automap_set_spawns(97, list, 2); /* (no such area: nothing) */
    CHECK(port_automap_spawns_of(97, &got) == 0);
    build_area(97);
    port_automap_set_spawns(97, list, 2);
    CHECK(port_automap_spawns_of(97, &got) == 2 && got[0].id == 12 && got[0].left == 0 && got[0].out == 0);
    version = port_automap_plan()->version;
    port_automap_spawn_now(97, 0, 3, 0);
    CHECK(got[0].left == 3 && port_automap_plan()->version != version); /* (drawn again) */
    version = port_automap_plan()->version;
    port_automap_spawn_now(97, 0, 3, 0);
    port_automap_spawn_now(97, 2, 3, 0);
    port_automap_spawn_now(98, 0, 3, 0);
    CHECK(port_automap_plan()->version == version); /* (the same: not) */
    port_automap_spawn_now(97, 0, 2, 1);
    CHECK(got[0].left == 2 && got[0].out == 1);

    /* kept in the shape's file, how many are left not */
    size = port_automap_shape_write(97, &data);
    port_automap_forget();
    CHECK(port_automap_shape_read(data, size) == 1);
    CHECK(port_automap_spawns_of(97, &got) == 2 && got[0].most == 3 && got[1].id == 63 && got[1].x == 700);
    CHECK(got[0].left == 0 && got[0].out == 0);
    CHECK(got[0].creature == 0 && got[1].creature == 41);
    CHECK(port_automap_shape_read(data, 40) == 0 && port_automap_shape_read(data, size - 4) == 0);
    /* a file of version 1 had none: the same without them */
    memmove(data + 24, data + 28 + 2 * 20, size - 28 - 2 * 20);
    data[8] = 1;
    port_automap_forget();
    CHECK(port_automap_shape_read(data, size - 4 - 2 * 20) == 1 && port_automap_shape(97) != NULL);
    CHECK(port_automap_spawns_of(97, &got) == 0);
    data[8] = 3;
    CHECK(port_automap_shape_read(data, size - 4 - 2 * 20) == 0);
    free(data);
}

static void full_map(void) {
    port_automap = port_automap_defaults();
    CHECK(port_automap.enabled == 0);
    /* nothing is given away unless asked for */
    CHECK(!port_automap.cheat_items && !port_automap.cheat_mechanisms && !port_automap.cheat_reveal &&
          !port_automap.cheat_enemies);
    port_automap_toggle_full();
    CHECK(!port_automap_full_open()); /* (off) */
    port_automap_set_on(1);
    port_automap_toggle_full();
    CHECK(port_automap_full_open() && port_automap_holds_game());
    port_automap_toggle_full();
    CHECK(!port_automap_full_open() && !port_automap_holds_game());
    port_automap_toggle_full_for_tools();
    CHECK(port_automap_full_open() && !port_automap_holds_game()); /* (for tools: the game runs on) */
    port_automap_set_on(0);
    CHECK(!port_automap_full_open());
    port_automap_set_on(1);
    CHECK(!port_automap_full_open()); /* (turned off: closed, and stays so) */

    /* forgotten: no plan, and no full map without one */
    port_automap_forget();
    CHECK(port_automap_plan() == NULL);
    CHECK(port_automap_show(7) == 0);
    port_automap_toggle_full();
    CHECK(!port_automap_full_open());
}

/* a door by its size as it stands closed: the least of the game's are, a pedestal and what is as deep as wide are not */
static void doors_by_size(void) {
    CHECK(port_automap_fills_passage(350, 20, 280) && port_automap_fills_passage(357, 40, 286));
    CHECK(port_automap_fills_passage(409, 90, 270) && port_automap_fills_passage(600, 60, 660));
    CHECK(!port_automap_fills_passage(124, 40, 228) && !port_automap_fills_passage(209, 90, 200));
    CHECK(!port_automap_fills_passage(288, 60, 228)); /* (no door: what a lift is called with) */
    CHECK(!port_automap_fills_passage(376, 90, 170)); /* (wide, but low) */
    CHECK(!port_automap_fills_passage(534, 500, 550) && !port_automap_fills_passage(0, 0, 0));
}

/* what is there to be read: a line of its area's own or a picture, with nothing done besides */
static void to_be_read(void) {
    CHECK(port_automap_to_read(0, 43012) == 1 && port_automap_to_read(0, 12) == 0); /* (said all over the game) */
    CHECK(port_automap_to_read(0, -1) == 0); /* (no number in the script itself) */
    CHECK(port_automap_to_read(10, 9) == 1); /* a picture */
    CHECK(port_automap_to_read(10, 5) == 0 && port_automap_to_read(1, 43012) == 0 && port_automap_to_read(65, 1) == 0);
    CHECK(port_automap_to_read(10, 3) == -1); /* gives an item */
    CHECK(port_automap_to_read(10, 7) == -1 && port_automap_to_read(10, -1) == -1);
    CHECK(port_automap_to_read(14, 43) == -1 && port_automap_to_read(58, 1) == -1); /* moves something; a menu */
}

int main(void) {
    doors_by_size();
    to_be_read();
    plans();
    fog_kept();
    markers();
    areas_not_been_to();
    ways();
    sight();
    breakable();
    between_frames();
    who_is_there();
    places();
    spawns();
    shapes();
    full_map();
    if (failures != 0) {
        printf("automap: %d failed\n", failures);
        return 1;
    }
    printf("automap: all passed\n");
    return 0;
}
