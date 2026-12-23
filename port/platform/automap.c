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

/* An area: its plan (layers NULL until built: an area whose fog was read but that is not built yet) and its fog */
typedef struct {
    PortAutomapPlan view; /* what port_automap_plan hands out: its arrays are layers and seen */
    PortAutomapLayer *layers;
    uint8_t *seen;   /* width * height: a bit a layer seen */
    uint8_t *walked; /* width * height: a bit a layer walked (PORT_AUTOMAP_WALKED, kept apart to outlast a rebuild) */
    PortAutomapWay ways[PORT_AUTOMAP_WAYS]; /* where the player walked into other areas (port_automap_crossed) */
    int way_count;
    int seen_cells;         /* the cells with a bit in seen */
    PortAutomapShape shape; /* what the plan was built from: its arrays are triangles and links */
    PortAutomapTriangle *triangles;
    int triangle_room;
    PortAutomapLink links[PORT_AUTOMAP_LINKS];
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
    unsigned versions;    /* the last version handed to a plan (each change a new one, never one used before) */
    unsigned fog_version; /* port_automap_fog_version */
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
    free(plan->walked);
    free(plan->triangles);
    memset(plan, 0, sizeof(*plan));
    plan->view.map = -1;
}

static void plan_changed(Plan *plan) {
    plan->view.version = ++automap.versions;
}

static void fog_changed(Plan *plan) {
    plan_changed(plan);
    automap.fog_version++;
}

unsigned port_automap_fog_version(void) {
    return automap.fog_version;
}

/* a plan's fog arrays for width x height cells, cleared: 1, or 0 out of memory (none then) */
static int fog_alloc(Plan *plan) {
    size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;

    free(plan->seen);
    free(plan->walked);
    plan->seen_cells = 0;
    plan->seen = calloc(cells, 1);
    plan->walked = calloc(cells, 1);
    plan->view.seen = plan->seen;
    if (plan->seen == NULL || plan->walked == NULL) {
        free(plan->seen);
        free(plan->walked);
        plan->seen = plan->walked = NULL;
        plan->view.seen = NULL;
        return 0;
    }
    return 1;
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

/* the area's place: its own, else a freed one, else a new one; -1 when all are taken */
static int plan_slot(int map) {
    int index = plan_find(map);

    for (int i = 0; index < 0 && i < automap.count; i++) {
        if (automap.plans[i].view.map == -1 && automap.plans[i].seen == NULL && automap.plans[i].layers == NULL) {
            index = i;
        }
    }
    if (index < 0 && automap.count < PLANS) {
        index = automap.count++;
        memset(&automap.plans[index], 0, sizeof(Plan));
        automap.plans[index].view.map = -1;
    }
    return index;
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
    int index = plan_slot(map);
    Plan *plan;
    PortAutomapPlan now = {map, x_min, z_min, 0, 0, NULL, NULL, 0};
    size_t cells;

    automap.building = -1;
    if (index < 0) {
        return; /* (more areas than the game has) */
    }
    plan = &automap.plans[index];
    now.width = cells_across(&now.x0, x_max);
    now.height = cells_across(&now.z0, z_max);
    free(plan->layers);
    plan->layers = NULL;
    /* the fog kept when the area is the same shape as before (as it is: the same mesh), else none */
    if (plan->seen == NULL || plan->view.map != map || plan->view.width != now.width ||
        plan->view.height != now.height || plan->view.x0 != now.x0 || plan->view.z0 != now.z0) {
        plan->view = now;
        if (!fog_alloc(plan)) {
            port_log("[automap] no memory for area %d's plan (%dx%d)", map, now.width, now.height);
            plan_free(plan);
            return;
        }
    }
    cells = (size_t)plan->view.width * (size_t)plan->view.height;
    plan->layers = malloc(cells * PORT_AUTOMAP_LAYERS * sizeof(PortAutomapLayer));
    if (plan->layers == NULL) {
        port_log("[automap] no memory for area %d's plan (%dx%d)", map, plan->view.width, plan->view.height);
        plan_free(plan);
        return;
    }
    for (size_t i = 0; i < cells * PORT_AUTOMAP_LAYERS; i++) {
        plan->layers[i].y = PORT_AUTOMAP_NO_Y;
        plan->layers[i].kind = PORT_AUTOMAP_NONE;
        plan->layers[i].flags = 0;
    }
    plan->view.layers = NULL; /* (until the build ends) */
    plan->shape = (PortAutomapShape){map, NULL, 0, plan->links, 0, 0};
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

/* a triangle kept in the shape of the plan being built */
static void shape_add(Plan *plan, const float corners[3][3], int floor, int type) {
    PortAutomapTriangle *t;

    if (plan->shape.triangle_count == plan->triangle_room) {
        const int room = plan->triangle_room > 0 ? plan->triangle_room * 2 : 1024;
        PortAutomapTriangle *more = realloc(plan->triangles, (size_t)room * sizeof(*more));

        if (more == NULL) {
            return; /* (the map without it) */
        }
        plan->triangles = more;
        plan->triangle_room = room;
    }
    t = &plan->triangles[plan->shape.triangle_count++];
    memset(t, 0, sizeof(*t));
    memcpy(t->p, corners, sizeof(t->p));
    t->floor = (uint8_t)(floor != 0);
    t->type = (uint8_t)type;
}

void port_automap_build_link(int to, const float at[3]) {
    Plan *plan;

    if (automap.building < 0 || !isfinite(at[0]) || !isfinite(at[1]) || !isfinite(at[2])) {
        return;
    }
    plan = &automap.plans[automap.building];
    for (int i = 0; i < plan->shape.link_count; i++) {
        if (plan->links[i].to == to) {
            return;
        }
    }
    if (plan->shape.link_count < PORT_AUTOMAP_LINKS) {
        plan->links[plan->shape.link_count++] = (PortAutomapLink){to, at[0], at[1], at[2]};
    }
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

void port_automap_build_floor(const float corners[3][3], int type) {
    Plan *plan;
    float ax, az, bx, bz, cx, cz, area;
    int i0, i1, j0, j1;

    if (automap.building < 0 || corners == NULL || !finite3(corners)) {
        return;
    }
    plan = &automap.plans[automap.building];
    shape_add(plan, corners, 1, type);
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

void port_automap_build_wall(const float corners[3][3], int type) {
    Plan *plan;
    float top, bottom;

    if (automap.building < 0 || corners == NULL || !finite3(corners)) {
        return;
    }
    plan = &automap.plans[automap.building];
    shape_add(plan, corners, 0, type);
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

static void build_end(int show) {
    Plan *plan;
    size_t cells;

    if (automap.building < 0) {
        return;
    }
    plan = &automap.plans[automap.building];
    cells = (size_t)plan->view.width * (size_t)plan->view.height;
    for (size_t c = 0; c < cells; c++) {
        for (int k = 0; k < PORT_AUTOMAP_LAYERS; k++) {
            if (plan->walked[c] & (1u << k)) {
                plan->layers[c * PORT_AUTOMAP_LAYERS + (size_t)k].flags |= PORT_AUTOMAP_WALKED;
            }
        }
    }
    plan->view.layers = plan->layers;
    plan->shape.triangles = plan->triangles;
    plan_changed(plan);
    plan->shape.version = plan->view.version;
    if (show) {
        automap.shown = automap.building;
    }
    automap.building = -1;
}

void port_automap_build_end(void) { build_end(1); }

void port_automap_build_end_aside(void) { build_end(0); }

const PortAutomapPlan *port_automap_plan_of(int map) {
    const int index = plan_find(map);

    return index >= 0 && automap.plans[index].view.layers != NULL ? &automap.plans[index].view : NULL;
}

int port_automap_area_count(void) { return automap.count; }

int port_automap_area_at(int i) { return i >= 0 && i < automap.count ? automap.plans[i].view.map : -1; }

int port_automap_area_seen(int map) {
    const int index = plan_find(map);

    return index >= 0 && automap.plans[index].seen_cells > 0;
}

const PortAutomapShape *port_automap_shape(int map) {
    const int index = plan_find(map);

    return index >= 0 && automap.plans[index].view.layers != NULL ? &automap.plans[index].shape : NULL;
}

int port_automap_show(int map) {
    int index = plan_find(map);

    if (index < 0 || automap.plans[index].layers == NULL) {
        return 0;
    }
    if (automap.shown != index) {
        automap.shown = index;
        plan_changed(&automap.plans[index]);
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
    automap.fog_version++;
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
                    plan->seen_cells += *seen == 0;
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
                plan->walked[(size_t)pj * (size_t)plan->view.width + (size_t)pi] |= (uint8_t)(1u << k);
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
        fog_changed(&automap.plans[automap.shown]);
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

/* ---- The fog kept ------------------------------------------------------------------------------------------------
   "STAAMAP\0", u32 version 2, u32 areas; each area: s32 map, u32 width, u32 height, f32 x0, f32 z0 (their bits), then
   its seen bytes and its walked bytes, each as u32 length and runs (u8 count 1 to 255, u8 value), then its ways: u32
   count (at most PORT_AUTOMAP_WAYS), each s32 to, f32 x, y, z. Little-endian. Version 1 had no ways. */
static const uint8_t fog_magic[8] = {'S', 'T', 'A', 'A', 'M', 'A', 'P', 0};
#define FOG_VERSION 2u /* (1: no ways; still read) */
#define FOG_HEADER 16

typedef struct {
    uint8_t *data;
    size_t size, used;
} Bytes;

static int bytes_put(Bytes *b, const void *data, size_t size) {
    if (b->used + size > b->size) {
        size_t grown = b->size * 2 + size + 256;
        uint8_t *more = realloc(b->data, grown);

        if (more == NULL) {
            return 0;
        }
        b->data = more;
        b->size = grown;
    }
    memcpy(b->data + b->used, data, size);
    b->used += size;
    return 1;
}

static int bytes_put32(Bytes *b, uint32_t value) {
    uint8_t le[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    return bytes_put(b, le, 4);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t float_bits(float value) {
    uint32_t bits;
    memcpy(&bits, &value, 4);
    return bits;
}

static float bits_float(uint32_t bits) {
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

/* cells bytes as runs, after their length */
static int bytes_put_runs(Bytes *b, const uint8_t *cells, size_t count) {
    size_t length_at = b->used, start = b->used;

    if (!bytes_put32(b, 0)) {
        return 0;
    }
    for (size_t i = 0; i < count;) {
        uint8_t run[2] = {1, cells[i]};

        while (i + run[0] < count && run[0] < 255 && cells[i + run[0]] == run[1]) {
            run[0]++;
        }
        if (!bytes_put(b, run, 2)) {
            return 0;
        }
        i += run[0];
    }
    {
        uint32_t length = (uint32_t)(b->used - start - 4);
        uint8_t le[4] = {(uint8_t)length, (uint8_t)(length >> 8), (uint8_t)(length >> 16), (uint8_t)(length >> 24)};
        memcpy(b->data + length_at, le, 4);
    }
    return 1;
}

size_t port_automap_serialize(uint8_t **out) {
    Bytes b = {NULL, 0, 0};
    uint32_t areas = 0;
    int ok;

    *out = NULL;
    for (int i = 0; i < automap.count; i++) {
        areas += automap.plans[i].seen != NULL;
    }
    ok = bytes_put(&b, fog_magic, 8) && bytes_put32(&b, FOG_VERSION) && bytes_put32(&b, areas);
    for (int i = 0; ok && i < automap.count; i++) {
        const Plan *plan = &automap.plans[i];
        size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;

        if (plan->seen == NULL) {
            continue;
        }
        ok = bytes_put32(&b, (uint32_t)plan->view.map) && bytes_put32(&b, (uint32_t)plan->view.width) &&
             bytes_put32(&b, (uint32_t)plan->view.height) && bytes_put32(&b, float_bits(plan->view.x0)) &&
             bytes_put32(&b, float_bits(plan->view.z0)) && bytes_put_runs(&b, plan->seen, cells) &&
             bytes_put_runs(&b, plan->walked, cells) && bytes_put32(&b, (uint32_t)plan->way_count);
        for (int w = 0; ok && w < plan->way_count; w++) {
            const PortAutomapWay *way = &plan->ways[w];
            ok = bytes_put32(&b, (uint32_t)way->to) && bytes_put32(&b, float_bits(way->x)) &&
                 bytes_put32(&b, float_bits(way->y)) && bytes_put32(&b, float_bits(way->z));
        }
    }
    if (!ok) {
        free(b.data);
        return 0;
    }
    *out = b.data;
    return b.used;
}

/* runs at data[*at...] into exactly count cells: 1, or 0 when damaged */
static int read_runs(const uint8_t *data, size_t size, size_t *at, uint8_t *cells, size_t count) {
    size_t length, end, filled = 0;

    if (size - *at < 4) {
        return 0;
    }
    length = get32(data + *at);
    *at += 4;
    if (length > size - *at || length % 2 != 0) {
        return 0;
    }
    end = *at + length;
    for (; *at < end; *at += 2) {
        size_t run = data[*at];

        if (run == 0 || run > count - filled) {
            return 0;
        }
        memset(cells + filled, data[*at + 1], run);
        filled += run;
    }
    return filled == count;
}

/* a record read whole (its arrays the caller's) */
typedef struct {
    PortAutomapPlan view;
    uint8_t *seen, *walked;
    PortAutomapWay ways[PORT_AUTOMAP_WAYS];
    int way_count;
} FogRecord;

/* a record's ways at data[*at...] (version 2): 1, or 0 when damaged */
static int read_ways(const uint8_t *data, size_t size, size_t *at, FogRecord *r) {
    uint32_t count;

    if (size - *at < 4) {
        return 0;
    }
    count = get32(data + *at);
    *at += 4;
    if (count > PORT_AUTOMAP_WAYS || (size - *at) / 16 < count) {
        return 0;
    }
    for (uint32_t w = 0; w < count; w++, *at += 16) {
        PortAutomapWay *way = &r->ways[w];

        way->to = (int)get32(data + *at);
        way->x = bits_float(get32(data + *at + 4));
        way->y = bits_float(get32(data + *at + 8));
        way->z = bits_float(get32(data + *at + 12));
        if (!isfinite(way->x) || !isfinite(way->y) || !isfinite(way->z)) {
            return 0;
        }
    }
    r->way_count = (int)count;
    return 1;
}

static void records_free(FogRecord *records, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        free(records[i].seen);
        free(records[i].walked);
    }
    free(records);
}

/* every record, checked: the count read, or -1 when damaged (nothing kept) */
static long records_read(const uint8_t *data, size_t size, FogRecord **out) {
    uint32_t count, version;
    size_t at = FOG_HEADER;
    FogRecord *records;

    *out = NULL;
    if (data == NULL || size < FOG_HEADER || memcmp(data, fog_magic, 8) != 0) {
        return -1;
    }
    version = get32(data + 8);
    if (version != 1u && version != FOG_VERSION) {
        return -1;
    }
    count = get32(data + 12);
    if (count > PLANS) {
        return -1;
    }
    records = calloc(count + 1u, sizeof(*records));
    if (records == NULL) {
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        FogRecord *r = &records[i];
        size_t cells;

        if (size - at < 20) {
            records_free(records, count);
            return -1;
        }
        r->view.map = (int)get32(data + at);
        r->view.width = (int)get32(data + at + 4);
        r->view.height = (int)get32(data + at + 8);
        r->view.x0 = bits_float(get32(data + at + 12));
        r->view.z0 = bits_float(get32(data + at + 16));
        at += 20;
        if (r->view.width < 1 || r->view.width > PORT_AUTOMAP_MAX_CELLS || r->view.height < 1 ||
            r->view.height > PORT_AUTOMAP_MAX_CELLS || !isfinite(r->view.x0) || !isfinite(r->view.z0)) {
            records_free(records, count);
            return -1;
        }
        cells = (size_t)r->view.width * (size_t)r->view.height;
        r->seen = malloc(cells);
        r->walked = malloc(cells);
        if (r->seen == NULL || r->walked == NULL || !read_runs(data, size, &at, r->seen, cells) ||
            !read_runs(data, size, &at, r->walked, cells) || (version >= 2u && !read_ways(data, size, &at, r))) {
            records_free(records, count);
            return -1;
        }
    }
    *out = records;
    return (long)count;
}

/* a record's fog given to its area: a plan built in the same shape takes it, and its walked floors; an area not
   built yet keeps it for its build */
static void fog_take(FogRecord *r) {
    int index = plan_slot(r->view.map);
    Plan *plan;
    size_t cells = (size_t)r->view.width * (size_t)r->view.height;

    if (index < 0) {
        return;
    }
    plan = &automap.plans[index];
    if (plan->layers != NULL && (plan->view.width != r->view.width || plan->view.height != r->view.height ||
                                 plan->view.x0 != r->view.x0 || plan->view.z0 != r->view.z0)) {
        return; /* (a different shape: not this area's fog) */
    }
    if (plan->layers == NULL) {
        plan->view = r->view;
    }
    free(plan->seen);
    free(plan->walked);
    plan->seen = r->seen;
    plan->walked = r->walked;
    r->seen = r->walked = NULL;
    memcpy(plan->ways, r->ways, sizeof(plan->ways));
    plan->way_count = r->way_count;
    plan->view.seen = plan->seen;
    plan->seen_cells = 0;
    for (size_t c = 0; c < cells; c++) {
        plan->seen_cells += plan->seen[c] != 0;
    }
    for (size_t c = 0; plan->layers != NULL && c < cells; c++) {
        for (int k = 0; k < PORT_AUTOMAP_LAYERS; k++) {
            PortAutomapLayer *layer = &plan->layers[c * PORT_AUTOMAP_LAYERS + (size_t)k];

            layer->flags = (uint8_t)((layer->flags & ~PORT_AUTOMAP_WALKED) |
                                     ((plan->walked[c] & (1u << k)) ? PORT_AUTOMAP_WALKED : 0));
        }
    }
    plan_changed(plan);
}

int port_automap_deserialize(const uint8_t *data, size_t size) {
    FogRecord *records;
    long count = records_read(data, size, &records);

    if (count < 0) {
        return 0;
    }
    /* every area's fog cleared, then the records' taken */
    for (int i = 0; i < automap.count; i++) {
        Plan *plan = &automap.plans[i];

        if (plan->layers == NULL) {
            plan_free(plan);
            continue;
        }
        memset(plan->seen, 0, (size_t)plan->view.width * (size_t)plan->view.height);
        memset(plan->walked, 0, (size_t)plan->view.width * (size_t)plan->view.height);
        plan->way_count = 0;
        plan->seen_cells = 0;
        for (size_t c = 0; c < (size_t)plan->view.width * (size_t)plan->view.height * PORT_AUTOMAP_LAYERS; c++) {
            plan->layers[c].flags &= (uint8_t)~PORT_AUTOMAP_WALKED;
        }
        plan_changed(plan);
    }
    for (long i = 0; i < count; i++) {
        fog_take(&records[i]);
    }
    records_free(records, (uint32_t)count);
    automap.fog_version++;
    return 1;
}

/* ---- A shape kept ------------------------------------------------------------------------------------------------
   "STASHAP\0", u32 version 1, s32 map, u32 triangles, u32 links; each link: s32 to, f32 x, y, z; each triangle: nine
   f32 and u32 floor | type << 8. Little-endian. */
static const uint8_t shape_magic[8] = {'S', 'T', 'A', 'S', 'H', 'A', 'P', 0};
#define SHAPE_VERSION 1u
#define SHAPE_HEADER 24
#define SHAPE_TRIANGLE 40u
#define SHAPE_TRIANGLES_MOST 200000u

size_t port_automap_shape_write(int map, uint8_t **out) {
    const PortAutomapShape *shape = port_automap_shape(map);
    Bytes b = {NULL, 0, 0};
    int ok;

    *out = NULL;
    if (shape == NULL) {
        return 0;
    }
    ok = bytes_put(&b, shape_magic, 8) && bytes_put32(&b, SHAPE_VERSION) && bytes_put32(&b, (uint32_t)map) &&
         bytes_put32(&b, (uint32_t)shape->triangle_count) && bytes_put32(&b, (uint32_t)shape->link_count);
    for (int i = 0; ok && i < shape->link_count; i++) {
        const PortAutomapLink *link = &shape->links[i];

        ok = bytes_put32(&b, (uint32_t)link->to) && bytes_put32(&b, float_bits(link->x)) &&
             bytes_put32(&b, float_bits(link->y)) && bytes_put32(&b, float_bits(link->z));
    }
    for (int i = 0; ok && i < shape->triangle_count; i++) {
        const PortAutomapTriangle *t = &shape->triangles[i];

        for (int k = 0; ok && k < 9; k++) {
            ok = bytes_put32(&b, float_bits(t->p[k / 3][k % 3]));
        }
        ok = ok && bytes_put32(&b, t->floor | (uint32_t)t->type << 8);
    }
    if (!ok) {
        free(b.data);
        return 0;
    }
    *out = b.data;
    return b.used;
}

static void read_corners(const uint8_t *data, float p[3][3]) {
    for (int k = 0; k < 9; k++) {
        p[k / 3][k % 3] = bits_float(get32(data + (size_t)k * 4));
    }
}

int port_automap_shape_read(const uint8_t *data, size_t size) {
    float low[2] = {0, 0}, high[2] = {0, 0};
    const uint8_t *triangles;
    uint32_t count, links;
    int map, any = 0;

    if (data == NULL || size < SHAPE_HEADER || memcmp(data, shape_magic, 8) != 0 || get32(data + 8) != SHAPE_VERSION) {
        return 0;
    }
    map = (int)get32(data + 12);
    count = get32(data + 16);
    links = get32(data + 20);
    if (count > SHAPE_TRIANGLES_MOST || links > PORT_AUTOMAP_LINKS ||
        size != SHAPE_HEADER + (size_t)links * 16 + (size_t)count * SHAPE_TRIANGLE) {
        return 0;
    }
    triangles = data + SHAPE_HEADER + (size_t)links * 16;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *at = triangles + (size_t)i * SHAPE_TRIANGLE;
        float p[3][3];

        read_corners(at, p);
        if (!finite3(p)) {
            return 0;
        }
        for (int c = 0; (get32(at + 36) & 1u) && c < 3; c++, any = 1) {
            for (int k = 0; k < 2; k++) {
                low[k] = !any || p[c][k * 2] < low[k] ? p[c][k * 2] : low[k];
                high[k] = !any || p[c][k * 2] > high[k] ? p[c][k * 2] : high[k];
            }
        }
    }
    if (!any) {
        return 0;
    }
    port_automap_build_begin(map, low[0], low[1], high[0], high[1]);
    for (uint32_t i = 0; i < links; i++) {
        const uint8_t *at = data + SHAPE_HEADER + (size_t)i * 16;
        const float to[3] = {bits_float(get32(at + 4)), bits_float(get32(at + 8)), bits_float(get32(at + 12))};

        port_automap_build_link((int)get32(at), to);
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *at = triangles + (size_t)i * SHAPE_TRIANGLE;
        const uint32_t kind = get32(at + 36);
        float p[3][3];

        read_corners(at, p);
        if (kind & 1u) {
            port_automap_build_floor(p, (int)(kind >> 8 & 0xffu));
        } else {
            port_automap_build_wall(p, (int)(kind >> 8 & 0xffu));
        }
    }
    port_automap_build_end_aside();
    return port_automap_shape(map) != NULL;
}

/* ---- Markers ----------------------------------------------------------------------------------------------------- */
static struct {
    PortAutomapMarker list[PORT_AUTOMAP_MARKERS];
    int count;
    int map;
} markers = {.map = -1};

void port_automap_set_markers(int map, const PortAutomapMarker *list, int count) {
    if (count < 0 || list == NULL) {
        count = 0;
    }
    if (count > PORT_AUTOMAP_MARKERS) {
        count = PORT_AUTOMAP_MARKERS;
    }
    if (markers.map == map && markers.count == count &&
        (count == 0 || memcmp(markers.list, list, (size_t)count * sizeof(*list)) == 0)) {
        return; /* (the same: the drawing is not made again) */
    }
    if (count > 0) {
        memcpy(markers.list, list, (size_t)count * sizeof(*list));
    }
    markers.count = count;
    markers.map = map;
    if (automap.shown >= 0 && automap.plans[automap.shown].view.map == map) {
        plan_changed(&automap.plans[automap.shown]);
    }
}

int port_automap_markers(const PortAutomapMarker **list) {
    const PortAutomapPlan *plan = port_automap_plan();

    *list = markers.list;
    return plan != NULL && plan->map == markers.map ? markers.count : 0;
}

/* ---- Ways between areas ------------------------------------------------------------------------------------------ */
/* The way's place on the area's own floor: the crossing is where the player already stands on the next area's floor,
   often just past this one's (outside its plan, or over a cell with no floor of its own). The nearest cell within
   WAY_REACH cells with a floor about the player's height, its middle; (x, z) as it was when its own cell has one, or
   none is near (a plan not built: it is placed when shown, as read) */
#define WAY_REACH 4
static int floor_near(const Plan *plan, int i, int j, float y) {
    const PortAutomapLayer *layers;

    if (plan->layers == NULL || i < 0 || j < 0 || i >= plan->view.width || j >= plan->view.height) {
        return 0;
    }
    layers = &plan->layers[((size_t)j * (size_t)plan->view.width + (size_t)i) * PORT_AUTOMAP_LAYERS];
    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        if (fabsf((float)layers[k].y - y) <= PORT_AUTOMAP_SIGHT_UP) {
            return 1;
        }
    }
    return 0;
}

static void way_place(const Plan *plan, float at[3]) {
    const float limit = (float)(PORT_AUTOMAP_MAX_CELLS + WAY_REACH) * PORT_AUTOMAP_CELL;
    int pi, pj, best_i = 0, best_j = 0, best = -1;

    if (plan->layers == NULL || fabsf(at[0] - plan->view.x0) > limit || fabsf(at[2] - plan->view.z0) > limit) {
        return; /* (far outside: left as it is, and not drawn) */
    }
    pi = cell_i(plan, at[0]);
    pj = cell_j(plan, at[2]);
    if (floor_near(plan, pi, pj, at[1])) {
        return;
    }
    for (int j = pj - WAY_REACH; j <= pj + WAY_REACH; j++) {
        for (int i = pi - WAY_REACH; i <= pi + WAY_REACH; i++) {
            const int d = (i - pi) * (i - pi) + (j - pj) * (j - pj);

            if ((best < 0 || d < best) && floor_near(plan, i, j, at[1])) {
                best = d;
                best_i = i;
                best_j = j;
            }
        }
    }
    if (best >= 0) {
        at[0] = cell_x(plan, best_i);
        at[2] = cell_z(plan, best_j);
    }
}

/* a way to `to` at (x, y, z) kept in the plan (placed on its floor), unless one to the same area is near: 1 when
   added */
static int way_add(Plan *plan, int to, const float where[3]) {
    float at[3] = {where[0], where[1], where[2]};

    way_place(plan, at);
    for (int w = 0; w < plan->way_count; w++) {
        const PortAutomapWay *way = &plan->ways[w];
        const float dx = way->x - at[0], dy = way->y - at[1], dz = way->z - at[2];

        if (way->to == to && dx * dx + dy * dy + dz * dz < PORT_AUTOMAP_WAY_NEAR * PORT_AUTOMAP_WAY_NEAR) {
            return 0;
        }
    }
    if (plan->way_count >= PORT_AUTOMAP_WAYS) {
        return 0;
    }
    plan->ways[plan->way_count++] = (PortAutomapWay){to, at[0], at[1], at[2]};
    fog_changed(plan);
    return 1;
}

static int finite_point(const float p[3]) { return p != NULL && isfinite(p[0]) && isfinite(p[1]) && isfinite(p[2]); }

void port_automap_crossed(int from_map, const float from[3], int to_map, const float to[3]) {
    const PortAutomapPlayer *last = &automap.player;
    int from_index = plan_find(from_map), to_index = plan_find(to_map);
    float dx, dz;

    if (from_map == to_map || !finite_point(from) || !finite_point(to) || from_index < 0 || to_index < 0 ||
        automap.plans[from_index].seen == NULL || automap.plans[to_index].seen == NULL) {
        return;
    }
    /* walked: the player was in the area left a moment ago, a step from where it is now in that area's frame */
    dx = from[0] - last->x;
    dz = from[2] - last->z;
    if (!last->in_play || last->map != from_map || port_vblank_count() > automap.polled_vblank + STALE_VBLANKS ||
        dx * dx + dz * dz > PORT_AUTOMAP_WAY_STEP * PORT_AUTOMAP_WAY_STEP) {
        return;
    }
    int added = way_add(&automap.plans[from_index], to_map, from);
    added += way_add(&automap.plans[to_index], from_map, to);
    if (added > 0) {
        port_log("[automap] a way from area %d (%.0f, %.0f, %.0f) to area %d (%.0f, %.0f, %.0f)", from_map,
                 (double)from[0], (double)from[1], (double)from[2], to_map, (double)to[0], (double)to[1],
                 (double)to[2]);
    }
}

int port_automap_ways(const PortAutomapWay **list) {
    if (automap.shown < 0) {
        *list = NULL;
        return 0;
    }
    *list = automap.plans[automap.shown].ways;
    return automap.plans[automap.shown].way_count;
}
