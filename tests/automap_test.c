/* The automap's plan (port/platform/automap.c): floors into cells by height (one near another is one, the highest
   first), walls marking the floors they rise from, an area wider than the most cut to its middle, triangles that
   are not numbers left out; the fog about the player and where it stood; areas kept and shown again; the full map's
   state and the game held under it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/automap.h"
#include "port/platform.h"

static uint64_t vblank;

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
    port_automap_build_floor(a);
    port_automap_build_floor(b);
}

static void player_at(int map, float x, float y, float z) {
    PortAutomapPlayer player = {x, y, z, 0.0f, map, 1};
    port_automap_set_player(&player);
}

static void plans(void) {
    const PortAutomapPlan *plan;
    unsigned version;

    CHECK(port_automap_plan() == NULL);
    port_automap_build_floor((const float[3][3]){{0, 0, 0}, {1, 0, 0}, {0, 0, 1}}); /* (no build begun) */

    /* 0 to 5000 a side: 51 cells; a floor over it all at 0, one over its west half at -500, one at 50 (the same) */
    port_automap_build_begin(7, 0, 0, 5000, 5000);
    square(0, 0, 5000, 5000, 0);
    square(0, 0, 2500, 5000, -500);
    square(0, 0, 5000, 5000, 50);
    {
        const float wall[3][3] = {{1050, -300, 0}, {1050, 0, 0}, {1050, 0, 5000}}; /* along x = 1050 */
        const float nan_floor[3][3] = {{NAN, 0, 0}, {100, 0, 0}, {0, 0, 100}};
        port_automap_build_wall(wall);
        port_automap_build_floor(nan_floor);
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

    /* the player at (1000, 0, 1000): about it seen, both floors (within the height); far off not; it walked here */
    version = plan->version;
    player_at(7, 1000, 0, 1000);
    CHECK(plan->version != version);
    CHECK(plan->seen[10 * 51 + 10] == 3);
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
    CHECK(plan->map == 7 && plan->seen[10 * 51 + 10] == 3);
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
    player_at(21, 2500, 0, 2500);
    CHECK(port_automap_plan()->seen[25 * 51 + 25] == 1);
    CHECK(port_automap_deserialize(data, size) == 1);
    plan = port_automap_plan();
    CHECK(plan->map == 21 && plan->seen[25 * 51 + 25] == 0 && plan->seen[40 * 51 + 40] == 1);
    CHECK((layers_at(plan, 25, 25)[0].flags & PORT_AUTOMAP_WALKED) == 0);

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
    CHECK(port_automap_markers(&got) == 0);
    list[0].kind = PORT_AUTOMAP_MARK_ITEM;
    list[0].x = 100;
    version = port_automap_plan()->version;
    port_automap_set_markers(40, list, 2);
    CHECK(port_automap_markers(&got) == 2 && got[0].x == 100);
    CHECK(port_automap_plan()->version != version); /* (drawn again) */
    version = port_automap_plan()->version;
    port_automap_set_markers(40, list, 2);
    CHECK(port_automap_plan()->version == version); /* (the same: not) */
    port_automap_set_markers(41, list, 3); /* (another area's: not the shown plan's) */
    CHECK(port_automap_markers(&got) == 0);
    port_automap_set_markers(40, list, PORT_AUTOMAP_MARKERS + 4);
    CHECK(port_automap_markers(&got) == PORT_AUTOMAP_MARKERS);
    port_automap_set_markers(40, NULL, 5);
    CHECK(port_automap_markers(&got) == 0);
    port_automap_set_markers(40, list, -1);
    CHECK(port_automap_markers(&got) == 0);
}

static void full_map(void) {
    port_automap = port_automap_defaults();
    CHECK(port_automap.enabled == 0);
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

int main(void) {
    plans();
    fog_kept();
    markers();
    full_map();
    if (failures != 0) {
        printf("automap: %d failed\n", failures);
        return 1;
    }
    printf("automap: all passed\n");
    return 0;
}
