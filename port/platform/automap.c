/* The automap's host side (port/include/port/automap.h): the settings and the switch, the plans (one an area, built
   from its triangles as the game's side hands them over, kept while the game runs), the fog of war (what the player
   has come near), and the full map's state. The game's thread. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "port/automap.h"
#include "port/platform.h"

PortAutomapSettings port_automap;

#define PLANS 64 /* areas kept (STA has under 30) */
#define STALE_VBLANKS 10 /* the player not handed over for this long: not in play (a menu, a load) */

typedef struct {
    PortAutomapPlan view; /* what port_automap_plan hands out: its arrays are the two below */
    PortAutomapLayer *layers;
    uint8_t *seen;
} Plan;

static struct {
    Plan plans[PLANS];
    int count;
    int shown;    /* plans[shown] is the shown plan, -1: none */
    int building; /* plans[building] is being built, -1: none */
    PortAutomapPlayer player;
    uint64_t polled_vblank; /* when the game's side last handed the player over */
    int full_open;
    int for_tools; /* the full map was opened by port_automap_toggle_full_for_tools: the game runs on */
} automap = {.shown = -1, .building = -1};

/* ---- Settings ---------------------------------------------------------------------------------------------------- */
static int clamp_int(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

PortAutomapSettings port_automap_defaults(void) {
    PortAutomapSettings settings = {0, 1, 0, 28, 40, 85};
    return settings;
}

void port_automap_set_on(int on) {
    port_automap.enabled = on != 0;
    if (!on) {
        automap.full_open = 0;
    }
}

/* ---- The full map ------------------------------------------------------------------------------------------------ */
int port_automap_full_open(void) {
    return automap.full_open && port_automap.enabled && automap.shown >= 0;
}

void port_automap_set_full_open(int open) {
    automap.full_open = open && port_automap.enabled && automap.shown >= 0;
}

void port_automap_toggle_full(void) {
    port_automap_set_full_open(!port_automap_full_open());
    automap.for_tools = 0;
}

void port_automap_toggle_full_for_tools(void) {
    port_automap_set_full_open(!port_automap_full_open());
    automap.for_tools = 1;
}

int port_automap_holds_game(void) {
    return port_automap_full_open() && !automap.for_tools;
}

/* ---- The plans --------------------------------------------------------------------------------------------------- */
static void plan_free(Plan *plan) {
    free(plan->layers);
    free(plan->seen);
    memset(plan, 0, sizeof(*plan));
    plan->view.map = -1;
}

const PortAutomapPlan *port_automap_plan(void) {
    return automap.shown >= 0 ? &automap.plans[automap.shown].view : NULL;
}

static int plan_find(int map) {
    for (int i = 0; i < automap.count; i++) {
        if (automap.plans[i].view.map == map) {
            return i;
        }
    }
    return -1;
}

/* how many cells across an extent, at most PORT_AUTOMAP_MAX_CELLS (*low moved in to keep the middle) */
static int cells_across(float *low, float high) {
    float span = high - *low;
    int cells;

    if (!(span >= 0.0f)) {
        span = 0.0f;
    }
    cells = (int)(span / PORT_AUTOMAP_CELL) + 1;
    if (cells > PORT_AUTOMAP_MAX_CELLS) {
        *low += (float)(cells - PORT_AUTOMAP_MAX_CELLS) * PORT_AUTOMAP_CELL * 0.5f;
        cells = PORT_AUTOMAP_MAX_CELLS;
    }
    return cells;
}

void port_automap_build_begin(int map, float x_min, float z_min, float x_max, float z_max) {
    int index = plan_find(map);
    Plan *plan;
    size_t cells;

    automap.building = -1;
    if (index < 0) {
        if (automap.count == PLANS) {
            return; /* (more areas than the game has) */
        }
        index = automap.count++;
    }
    plan = &automap.plans[index];
    plan_free(plan);
    plan->view.map = map;
    plan->view.x0 = x_min;
    plan->view.z0 = z_min;
    plan->view.width = cells_across(&plan->view.x0, x_max);
    plan->view.height = cells_across(&plan->view.z0, z_max);
    cells = (size_t)plan->view.width * (size_t)plan->view.height;
    plan->layers = malloc(cells * PORT_AUTOMAP_LAYERS * sizeof(PortAutomapLayer));
    plan->seen = calloc(cells, 1);
    if (plan->layers == NULL || plan->seen == NULL) {
        port_log("[automap] no memory for area %d's plan (%dx%d)", map, plan->view.width, plan->view.height);
        plan_free(plan);
        return;
    }
    for (size_t i = 0; i < cells * PORT_AUTOMAP_LAYERS; i++) {
        plan->layers[i].y = PORT_AUTOMAP_NO_Y;
        plan->layers[i].kind = PORT_AUTOMAP_NONE;
        plan->layers[i].flags = 0;
    }
    plan->view.layers = plan->layers;
    plan->view.seen = plan->seen;
    automap.building = index;
}

/* the layers of cell (i, j) of the plan being built; NULL outside it */
static PortAutomapLayer *cell_layers(Plan *plan, int i, int j) {
    if (i < 0 || j < 0 || i >= plan->view.width || j >= plan->view.height) {
        return NULL;
    }
    return &plan->layers[((size_t)j * (size_t)plan->view.width + (size_t)i) * PORT_AUTOMAP_LAYERS];
}

/* a floor at y in a cell: one it has near y, or a new one in its place by height (the lowest dropped when full) */
static void cell_add_floor(PortAutomapLayer *layers, int y) {
    int at = 0;

    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        if (abs(layers[k].y - y) < PORT_AUTOMAP_SAME_FLOOR) {
            return;
        }
    }
    while (at < PORT_AUTOMAP_LAYERS && layers[at].y != PORT_AUTOMAP_NO_Y && layers[at].y < y) {
        at++;
    }
    if (at == PORT_AUTOMAP_LAYERS) {
        return;
    }
    memmove(&layers[at + 1], &layers[at], (size_t)(PORT_AUTOMAP_LAYERS - 1 - at) * sizeof(*layers));
    layers[at].y = (int16_t)y;
    layers[at].kind = PORT_AUTOMAP_FLOOR;
    layers[at].flags = 0;
}

static float cell_x(const Plan *plan, int i) {
    return plan->view.x0 + ((float)i + 0.5f) * PORT_AUTOMAP_CELL;
}

static float cell_z(const Plan *plan, int j) {
    return plan->view.z0 + ((float)j + 0.5f) * PORT_AUTOMAP_CELL;
}

static int cell_i(const Plan *plan, float x) {
    return (int)floorf((x - plan->view.x0) / PORT_AUTOMAP_CELL);
}

static int cell_j(const Plan *plan, float z) {
    return (int)floorf((z - plan->view.z0) / PORT_AUTOMAP_CELL);
}

static int16_t height_of(float y) {
    return (int16_t)(y < -32000.0f ? -32000.0f : y > 32000.0f ? 32000.0f : y);
}

static int finite3(const float corners[3][3]) {
    for (int c = 0; c < 3; c++) {
        for (int k = 0; k < 3; k++) {
            if (!isfinite(corners[c][k])) {
                return 0;
            }
        }
    }
    return 1;
}

void port_automap_build_floor(const float corners[3][3]) {
    Plan *plan;
    float ax, az, bx, bz, cx, cz, area;
    int i0, i1, j0, j1;

    if (automap.building < 0 || corners == NULL || !finite3(corners)) {
        return;
    }
    plan = &automap.plans[automap.building];
    ax = corners[0][0], az = corners[0][2];
    bx = corners[1][0], bz = corners[1][2];
    cx = corners[2][0], cz = corners[2][2];
    area = (bx - ax) * (cz - az) - (cx - ax) * (bz - az);
    /* the cells each corner is in (so a sliver still shows), then those whose middles it covers */
    for (int c = 0; c < 3; c++) {
        PortAutomapLayer *layers = cell_layers(plan, cell_i(plan, corners[c][0]), cell_j(plan, corners[c][2]));
        if (layers != NULL) {
            cell_add_floor(layers, height_of(corners[c][1]));
        }
    }
    if (fabsf(area) < 1e-3f) {
        return;
    }
    i0 = cell_i(plan, fminf(ax, fminf(bx, cx)));
    i1 = cell_i(plan, fmaxf(ax, fmaxf(bx, cx)));
    j0 = cell_j(plan, fminf(az, fminf(bz, cz)));
    j1 = cell_j(plan, fmaxf(az, fmaxf(bz, cz)));
    i0 = clamp_int(i0, 0, plan->view.width - 1), i1 = clamp_int(i1, 0, plan->view.width - 1);
    j0 = clamp_int(j0, 0, plan->view.height - 1), j1 = clamp_int(j1, 0, plan->view.height - 1);
    for (int j = j0; j <= j1; j++) {
        for (int i = i0; i <= i1; i++) {
            float px = cell_x(plan, i), pz = cell_z(plan, j);
            /* barycentric weights of the cell's middle */
            float wb = ((px - ax) * (cz - az) - (cx - ax) * (pz - az)) / area;
            float wc = ((bx - ax) * (pz - az) - (px - ax) * (bz - az)) / area;
            float wa = 1.0f - wb - wc;

            if (wa < 0.0f || wb < 0.0f || wc < 0.0f) {
                continue;
            }
            cell_add_floor(cell_layers(plan, i, j),
                           height_of(wa * corners[0][1] + wb * corners[1][1] + wc * corners[2][1]));
        }
    }
}

/* the floors of a cell between top and bottom (a wall's span), less a little: walled here */
static void cell_mark_wall(PortAutomapLayer *layers, float top, float bottom) {
    if (layers == NULL) {
        return;
    }
    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        float y = (float)layers[k].y;

        if (y >= top - PORT_AUTOMAP_SAME_FLOOR && y <= bottom + PORT_AUTOMAP_SAME_FLOOR && y > top + 40.0f) {
            layers[k].flags |= PORT_AUTOMAP_WALL;
        }
    }
}

void port_automap_build_wall(const float corners[3][3]) {
    Plan *plan;
    float top, bottom;

    if (automap.building < 0 || corners == NULL || !finite3(corners)) {
        return;
    }
    plan = &automap.plans[automap.building];
    top = fminf(corners[0][1], fminf(corners[1][1], corners[2][1]));
    bottom = fmaxf(corners[0][1], fmaxf(corners[1][1], corners[2][1]));
    /* along each edge, a step under half a cell */
    for (int e = 0; e < 3; e++) {
        const float *from = corners[e], *to = corners[(e + 1) % 3];
        float length = hypotf(to[0] - from[0], to[2] - from[2]);
        int steps = (int)(length / (PORT_AUTOMAP_CELL * 0.4f)) + 1;

        if (steps > 4 * PORT_AUTOMAP_MAX_CELLS) {
            steps = 4 * PORT_AUTOMAP_MAX_CELLS;
        }
        for (int s = 0; s <= steps; s++) {
            float t = (float)s / (float)steps;
            float x = from[0] + (to[0] - from[0]) * t, z = from[2] + (to[2] - from[2]) * t;

            cell_mark_wall(cell_layers(plan, cell_i(plan, x), cell_j(plan, z)), top, bottom);
        }
    }
}

void port_automap_build_end(void) {
    if (automap.building < 0) {
        return;
    }
    automap.shown = automap.building;
    automap.plans[automap.shown].view.version++;
    automap.building = -1;
}

int port_automap_show(int map) {
    int index = plan_find(map);

    if (index < 0 || automap.plans[index].layers == NULL) {
        return 0;
    }
    if (automap.shown != index) {
        automap.shown = index;
        automap.plans[index].view.version++;
    }
    return 1;
}

void port_automap_forget(void) {
    for (int i = 0; i < automap.count; i++) {
        plan_free(&automap.plans[i]);
    }
    automap.count = 0;
    automap.shown = -1;
    automap.building = -1;
    automap.full_open = 0;
}

/* ---- The player -------------------------------------------------------------------------------------------------- */
/* the cells about the player seen, the layer it stands on walked: 1 if any of it is new */
static int plan_see(Plan *plan, const PortAutomapPlayer *player) {
    int reach = (int)(PORT_AUTOMAP_SIGHT / PORT_AUTOMAP_CELL) + 1;
    int pi = cell_i(plan, player->x), pj = cell_j(plan, player->z);
    float sight2 = PORT_AUTOMAP_SIGHT * PORT_AUTOMAP_SIGHT;
    int changed = 0;

    for (int j = pj - reach; j <= pj + reach; j++) {
        for (int i = pi - reach; i <= pi + reach; i++) {
            PortAutomapLayer *layers = cell_layers(plan, i, j);
            float dx = cell_x(plan, i) - player->x, dz = cell_z(plan, j) - player->z;
            uint8_t *seen;

            if (layers == NULL || dx * dx + dz * dz > sight2) {
                continue;
            }
            seen = &plan->seen[(size_t)j * (size_t)plan->view.width + (size_t)i];
            for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
                if (!(*seen & (1u << k)) && fabsf((float)layers[k].y - player->y) <= PORT_AUTOMAP_SIGHT_UP) {
                    *seen |= (uint8_t)(1u << k);
                    changed = 1;
                }
            }
        }
    }
    {
        PortAutomapLayer *layers = cell_layers(plan, pi, pj);
        for (int k = 0; layers != NULL && k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
            if (fabsf((float)layers[k].y - player->y) < PORT_AUTOMAP_SAME_FLOOR &&
                !(layers[k].flags & PORT_AUTOMAP_WALKED)) {
                layers[k].flags |= PORT_AUTOMAP_WALKED;
                changed = 1;
            }
        }
    }
    return changed;
}

void port_automap_set_player(const PortAutomapPlayer *player) {
    if (player == NULL) {
        return;
    }
    automap.player = *player;
    automap.polled_vblank = port_vblank_count();
    if (!player->in_play || automap.shown < 0 || automap.plans[automap.shown].view.map != player->map ||
        !isfinite(player->x) || !isfinite(player->y) || !isfinite(player->z)) {
        return;
    }
    if (plan_see(&automap.plans[automap.shown], player)) {
        automap.plans[automap.shown].view.version++;
    }
}

void port_automap_player(PortAutomapPlayer *out) {
    if (out != NULL) {
        *out = automap.player;
        if (port_vblank_count() > automap.polled_vblank + STALE_VBLANKS) {
            out->in_play = 0;
        }
    }
}
