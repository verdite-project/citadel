/* The automap's host side (port/include/port/automap.h): the settings and the switch, the plans (one an area, built
   from its triangles as the game's side hands them over, kept while the game runs), the fog of war (what the player
   has come near), and the full map's state. The game's thread. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/automap.h"
#include "port/game_speed.h"
#include "port/mouse_lead.h"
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
    int breakables; /* those of them that are walls that break */
    int from_game;  /* built from the game, not from its shape file (which may be older than those) */
    int old;        /* what was seen of it is from a version before 4 (forget_behind) */
    int unvisited;  /* read off the disc, with nothing known of it before: no fog to keep */
    uint32_t parts; /* port_automap_build_parts */
    PortAutomapMarker *markers; /* what it holds */
    int marker_count;
    PortAutomapPlace found[PORT_AUTOMAP_PLACES]; /* the places there are to save, trade..., used or not */
    int found_count;
    int triangle_room;
    PortAutomapLink links[PORT_AUTOMAP_LINKS];
    PortAutomapPlace places[PORT_AUTOMAP_PLACES]; /* where the player used a save point, a merchant... */
    int place_count;
    PortAutomapSpawn spawns[PORT_AUTOMAP_SPAWNS]; /* where its enemies come from */
    int spawn_count;
    /* the walls crossing each cell: cell c's are wall_of[wall_from[c]] to wall_of[wall_from[c + 1] - 1], indices of
       triangles */
    uint32_t *wall_from, *wall_of;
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
    PortAutomapPlayer saw; /* where the player stood as it last looked about (plan_see) */
    int look;              /* 1: it looks again wherever it stands (another plan, a door opened) */
    void (*fill)(void);    /* port_automap_set_filler */
    unsigned loads;        /* port_automap_loads */
} automap = {.shown = -1, .building = -1};

/* ---- Settings ---------------------------------------------------------------------------------------------------- */
static int clamp_int(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

PortAutomapSettings port_automap_defaults(void) {
    PortAutomapSettings settings = {0, 1, 0, 28, 40, 85, 1, 0, 0, 0, 0};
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
    free(plan->wall_from);
    free(plan->wall_of);
    free(plan->markers);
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

/* a plan given the cells of `now` (its corner and size), what was seen of it before kept where it was: 1, or 0 out of
   memory */
static int fog_move(Plan *plan, const PortAutomapPlan *now) {
    const PortAutomapPlan old = plan->view;
    uint8_t *seen = plan->seen, *walked = plan->walked;
    int di, dj, ok;

    plan->seen = plan->walked = NULL;
    plan->view = *now;
    ok = fog_alloc(plan);
    if (ok && seen != NULL && walked != NULL && old.map == now->map) {
        di = (int)lroundf((old.x0 - now->x0) / PORT_AUTOMAP_CELL);
        dj = (int)lroundf((old.z0 - now->z0) / PORT_AUTOMAP_CELL);
        for (int j = 0; j < old.height; j++) {
            for (int i = 0; i < old.width; i++) {
                const size_t from = (size_t)j * (size_t)old.width + (size_t)i;
                const int ni = i + di, nj = j + dj;

                if (seen[from] != 0 && ni >= 0 && nj >= 0 && ni < now->width && nj < now->height) {
                    const size_t to = (size_t)nj * (size_t)now->width + (size_t)ni;

                    plan->seen[to] = seen[from];
                    plan->walked[to] = walked[from];
                    plan->seen_cells++;
                }
            }
        }
    }
    free(seen);
    free(walked);
    return ok;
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
    plan->parts = 0;
    plan->unvisited |= plan->seen == NULL;
    now.width = cells_across(&now.x0, x_max);
    now.height = cells_across(&now.z0, z_max);
    free(plan->layers);
    plan->layers = NULL;
    /* the fog kept when the area is the same shape as before; moved to the new cells when a script has added or taken
       away a part of its floor */
    if (plan->seen == NULL || plan->view.map != map || plan->view.width != now.width ||
        plan->view.height != now.height || plan->view.x0 != now.x0 || plan->view.z0 != now.z0) {
        if (!fog_move(plan, &now)) {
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
    plan->breakables = 0;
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
static void shape_add(Plan *plan, const float corners[3][3], int floor, int type, int breakable) {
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
    t->breakable = (uint8_t)(breakable != 0);
    plan->breakables += t->breakable;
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
    shape_add(plan, corners, 1, type, 0);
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

static void build_wall(const float corners[3][3], int type, int breakable) {
    Plan *plan;
    float top, bottom;

    if (automap.building < 0 || corners == NULL || !finite3(corners)) {
        return;
    }
    plan = &automap.plans[automap.building];
    shape_add(plan, corners, 0, type, breakable);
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

void port_automap_build_wall(const float corners[3][3], int type) { build_wall(corners, type, 0); }

void port_automap_build_breakable(const float corners[3][3]) { build_wall(corners, 0, 1); }

/* the floor of a cell nearest y, -1: none within `most` of it */
static int layer_near(const PortAutomapLayer *layers, float y, float most) {
    int best = -1;

    for (int k = 0; k < PORT_AUTOMAP_LAYERS && layers[k].y != PORT_AUTOMAP_NO_Y; k++) {
        const float d = fabsf((float)layers[k].y - y);

        if (d <= most) {
            most = d;
            best = k;
        }
    }
    return best;
}

#define WALL_LEAST 120.0f /* a wall lower than this hides nothing */

/* each wall's cells, by its extent: fn 0 counts them into wall_from[c + 1], 1 writes them */
static void walls_each(Plan *plan, int write) {
    for (int n = 0; n < plan->shape.triangle_count; n++) {
        const PortAutomapTriangle *t = &plan->triangles[n];
        const float (*p)[3] = t->p;
        int i0, i1, j0, j1;

        if (t->floor || fmaxf(p[0][1], fmaxf(p[1][1], p[2][1])) - fminf(p[0][1], fminf(p[1][1], p[2][1])) < WALL_LEAST) {
            continue;
        }
        i0 = clamp_int(cell_i(plan, fminf(p[0][0], fminf(p[1][0], p[2][0]))), 0, plan->view.width - 1);
        i1 = clamp_int(cell_i(plan, fmaxf(p[0][0], fmaxf(p[1][0], p[2][0]))), 0, plan->view.width - 1);
        j0 = clamp_int(cell_j(plan, fminf(p[0][2], fminf(p[1][2], p[2][2]))), 0, plan->view.height - 1);
        j1 = clamp_int(cell_j(plan, fmaxf(p[0][2], fmaxf(p[1][2], p[2][2]))), 0, plan->view.height - 1);
        for (int j = j0; j <= j1; j++) {
            for (int i = i0; i <= i1; i++) {
                const size_t c = (size_t)j * (size_t)plan->view.width + (size_t)i;

                if (write) {
                    plan->wall_of[plan->wall_from[c]++] = (uint32_t)n;
                } else {
                    plan->wall_from[c + 1]++;
                }
            }
        }
    }
}

/* the walls by cell (none when out of memory: then nothing hides anything) */
static void walls_index(Plan *plan) {
    const size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;

    free(plan->wall_from);
    free(plan->wall_of);
    plan->wall_of = NULL;
    plan->wall_from = calloc(cells + 1, sizeof(*plan->wall_from));
    if (plan->wall_from == NULL) {
        return;
    }
    walls_each(plan, 0);
    for (size_t c = 0; c < cells; c++) {
        plan->wall_from[c + 1] += plan->wall_from[c];
    }
    plan->wall_of = malloc(((size_t)plan->wall_from[cells] + 1) * sizeof(*plan->wall_of));
    if (plan->wall_of == NULL) {
        free(plan->wall_from);
        plan->wall_from = NULL;
        return;
    }
    walls_each(plan, 1);
    for (size_t c = cells; c > 0; c--) { /* (the writing moved each start to its end) */
        plan->wall_from[c] = plan->wall_from[c - 1];
    }
    plan->wall_from[0] = 0;
}

/* how a ray of plan_see goes: up and down slopes by RAY_CLIMB a step, RAY_HEIGHT over the floor (what is lower is seen
   over) */
#define RAY_CLIMB 130.0f
#define RAY_HEIGHT 160.0f

/* 1 when the segment from a to b goes through triangle p */
static int segment_hits(const float a[3], const float b[3], const float p[3][3]) {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float e1[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
    const float e2[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
    const float h[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
    float s[3], q[3], u, v, t;

    if (fabsf(det) < 1e-3f) {
        return 0;
    }
    for (int k = 0; k < 3; k++) {
        s[k] = a[k] - p[0][k];
    }
    u = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) / det;
    if (u < 0.0f || u > 1.0f) {
        return 0;
    }
    q[0] = s[1] * e1[2] - s[2] * e1[1];
    q[1] = s[2] * e1[0] - s[0] * e1[2];
    q[2] = s[0] * e1[1] - s[1] * e1[0];
    v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
    t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
    return v >= 0.0f && u + v <= 1.0f && t >= 0.0f && t <= 1.0f;
}

/* one of the shape's walls stands between a and b, looked for among those of cell (i, j) */
static int shape_between(const Plan *plan, int i, int j, const float a[3], const float b[3]) {
    const size_t c = (size_t)j * (size_t)plan->view.width + (size_t)i;

    for (uint32_t w = plan->wall_from[c]; w < plan->wall_from[c + 1]; w++) {
        if (segment_hits(a, b, plan->triangles[plan->wall_of[w]].p)) {
            return 1;
        }
    }
    return 0;
}

/* over the middle of a cell's floor, as high as an eye's ray goes */
static void cell_middle(const Plan *plan, int i, int j, int layer, float out[3]) {
    out[0] = plan->view.x0 + ((float)i + 0.5f) * PORT_AUTOMAP_CELL;
    out[1] = (float)plan->layers[((size_t)j * (size_t)plan->view.width + (size_t)i) * PORT_AUTOMAP_LAYERS + (size_t)layer].y -
             RAY_HEIGHT;
    out[2] = plan->view.z0 + ((float)j + 0.5f) * PORT_AUTOMAP_CELL;
}

/* All that was seen in one piece with floor `at` (cell * PORT_AUTOMAP_LAYERS + layer) with no wall between, into
   `list`, each marked in `found`: how many; *walked: 1 when the player has walked on any of it */
static size_t seen_piece(const Plan *plan, uint32_t at, uint8_t *found, uint32_t *list, int *walked) {
    static const int beside[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    const int width = plan->view.width;
    size_t count = 0;

    *walked = 0;
    list[count++] = at;
    found[at] = 1;
    for (size_t n = 0; n < count; n++) {
        const size_t c = list[n] / PORT_AUTOMAP_LAYERS;
        const int k = (int)(list[n] % PORT_AUTOMAP_LAYERS), i = (int)(c % (size_t)width), j = (int)(c / (size_t)width);
        float here[3];

        *walked |= (plan->walked[c] >> k) & 1;
        cell_middle(plan, i, j, k, here);
        for (int d = 0; d < 4; d++) {
            const int ni = i + beside[d][0], nj = j + beside[d][1];
            float there[3];
            size_t nc;
            uint32_t next;
            int nk;

            if (ni < 0 || nj < 0 || ni >= width || nj >= plan->view.height) {
                continue;
            }
            nc = (size_t)nj * (size_t)width + (size_t)ni;
            nk = layer_near(&plan->layers[nc * PORT_AUTOMAP_LAYERS], here[1] + RAY_HEIGHT, RAY_CLIMB);
            if (nk < 0 || !(plan->seen[nc] & (1u << nk))) {
                continue;
            }
            next = (uint32_t)(nc * PORT_AUTOMAP_LAYERS + (size_t)nk);
            cell_middle(plan, ni, nj, nk, there);
            if (!found[next] && !shape_between(plan, i, j, here, there) && !shape_between(plan, ni, nj, here, there)) {
                found[next] = 1;
                list[count++] = next;
            }
        }
    }
    return count;
}

#define BEHIND_MOST 200 /* cells: no more than these are taken for what was seen past one */
#define BEHIND_NEAR 3 /* cells from the wall: what it hid in part was seen in bits */

/* The pieces of what was seen that lie at a wall that breaks and stands: the most cells of any; those of at most
   `least` cells and none walked on are forgotten. (found and list: seen_piece's) */
static size_t pieces_behind(Plan *plan, size_t least, uint8_t *found, uint32_t *list) {
    size_t most = 0;

    memset(found, 0, (size_t)plan->view.width * (size_t)plan->view.height * PORT_AUTOMAP_LAYERS);
    for (int n = 0; n < plan->shape.triangle_count; n++) {
        const PortAutomapTriangle *t = &plan->triangles[n];
        const float (*p)[3] = t->p;
        int i0, i1, j0, j1;

        if (!t->breakable) {
            continue;
        }
        i0 = clamp_int(cell_i(plan, fminf(p[0][0], fminf(p[1][0], p[2][0]))) - BEHIND_NEAR, 0, plan->view.width - 1);
        i1 = clamp_int(cell_i(plan, fmaxf(p[0][0], fmaxf(p[1][0], p[2][0]))) + BEHIND_NEAR, 0, plan->view.width - 1);
        j0 = clamp_int(cell_j(plan, fminf(p[0][2], fminf(p[1][2], p[2][2]))) - BEHIND_NEAR, 0, plan->view.height - 1);
        j1 = clamp_int(cell_j(plan, fmaxf(p[0][2], fmaxf(p[1][2], p[2][2]))) + BEHIND_NEAR, 0, plan->view.height - 1);
        for (int at = 0; at < (i1 - i0 + 1) * (j1 - j0 + 1) * PORT_AUTOMAP_LAYERS; at++) {
            const int k = at % PORT_AUTOMAP_LAYERS, cell = at / PORT_AUTOMAP_LAYERS;
            const size_t c = (size_t)(j0 + cell / (i1 - i0 + 1)) * (size_t)plan->view.width + (size_t)(i0 + cell % (i1 - i0 + 1));
            const uint32_t first = (uint32_t)(c * PORT_AUTOMAP_LAYERS + (size_t)k);
            size_t count;
            int walked;

            if (plan->layers[first].y == PORT_AUTOMAP_NO_Y || !(plan->seen[c] & (1u << k)) || found[first]) {
                continue;
            }
            count = seen_piece(plan, first, found, list, &walked);
            most = count > most ? count : most;
            for (size_t m = 0; !walked && count <= least && m < count; m++) {
                uint8_t *seen = &plan->seen[list[m] / PORT_AUTOMAP_LAYERS];

                *seen &= (uint8_t)~(1u << list[m] % PORT_AUTOMAP_LAYERS);
                plan->seen_cells -= *seen == 0;
            }
        }
    }
    return most;
}

/* A map from before walls that break were known (its file older than version 4) had what lies past them seen through
   them: forgotten, once, as the area is next built from the game. Only a small piece, never the largest: those maps do
   not tell where the player walked, and what it explored is worth more than the hint. */
static void forget_behind(Plan *plan) {
    const size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;
    uint8_t *found;
    uint32_t *list;

    if (!plan->old || !plan->from_game || plan->layers == NULL || plan->seen == NULL || plan->walked == NULL ||
        plan->wall_from == NULL) {
        return;
    }
    found = malloc(cells * PORT_AUTOMAP_LAYERS);
    list = malloc(cells * PORT_AUTOMAP_LAYERS * sizeof(*list));
    if (found != NULL && list != NULL) {
        const size_t most = plan->breakables > 0 ? pieces_behind(plan, 0, found, list) : 0;

        if (most > 1) {
            pieces_behind(plan, most - 1 < BEHIND_MOST ? most - 1 : BEHIND_MOST, found, list);
        }
        plan->old = 0;
        fog_changed(plan);
    }
    free(found);
    free(list);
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
    walls_index(plan);
    plan->from_game = show;
    plan->unvisited &= !show;
    forget_behind(plan);
    if (show || automap.building == automap.shown) {
        automap.look = 1;
    }
    if (show) {
        automap.shown = automap.building;
    }
    automap.building = -1;
}

void port_automap_build_end(void) { build_end(1); }

void port_automap_build_end_aside(void) { build_end(0); }

void port_automap_build_parts(uint32_t parts) {
    if (automap.building >= 0) {
        automap.plans[automap.building].parts = parts;
    }
}

uint32_t port_automap_parts_of(int map, int live) {
    const int index = plan_find(map);

    return index >= 0 && automap.plans[index].view.layers != NULL && (!live || automap.plans[index].from_game)
               ? automap.plans[index].parts
               : 0;
}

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

/* The least of the game's doors measures 350 by 280, as wide as a player who goes through needs; what else plays its own
   motions as it is worked is a pedestal's 124 by 228. A wall that looks like the rest until it opens is as deep as it is
   wide in some places: those are left as they are, no doors */
#define DOOR_WIDE 320.0f
#define DOOR_HIGH 260.0f
#define DOOR_FLAT 0.65f

int port_automap_fills_passage(float wide, float deep, float high) {
    return wide >= DOOR_WIDE && high >= DOOR_HIGH && deep <= wide * DOOR_FLAT;
}

int port_automap_to_read(int command, int argument) {
    switch (command) {
    case 0: /* MapCmd_ShowMapMessage: area * 1000 + line; under 1000 it is one said all over the game */
        return argument >= 1000;
    case 1:  /* MapCmd_ShowMessage: the same line, when the area has none of that number */
    case 65: /* MapCmd_AdjustBusy: keeps count of those waiting */
        return 0;
    case 10: /* MapCmd_RunAction: 5 closes the box, 9 shows a picture over the screen (MapSheet_Open) */
        return argument == 9 ? 1 : argument == 5 ? 0 : -1;
    }
    return -1;
}

int port_automap_area_beside(int map) {
    for (int i = 0; i < automap.count; i++) {
        const PortAutomapShape *shape = &automap.plans[i].shape;

        if (automap.plans[i].seen_cells <= 0 || automap.plans[i].view.map / 10 == map / 10) {
            continue;
        }
        for (int k = 0; k < shape->link_count; k++) {
            if (shape->links[k].to == map) {
                return 1;
            }
        }
    }
    return 0;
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
        automap.look = 1;
        plan_changed(&automap.plans[index]);
    }
    return 1;
}

static void actors_forget(void);

void port_automap_forget(void) {
    for (int i = 0; i < automap.count; i++) {
        plan_free(&automap.plans[i]);
    }
    automap.count = 0;
    automap.shown = -1;
    automap.building = -1;
    automap.full_open = 0;
    automap.fog_version++;
    automap.loads++;
    actors_forget();
}

unsigned port_automap_loads(void) { return automap.loads; }

void port_automap_loaded(void) { automap.loads++; }

void port_automap_set_filler(void (*fill)(void)) { automap.fill = fill; }

void port_automap_held_poll(void) {
    PortAutomapPlayer player;

    port_automap_player(&player);
    if (automap.fill != NULL && port_automap.enabled && player.in_play) {
        const uint32_t mode = port_ee_float_begin();

        automap.fill();
        port_host_float_end(mode);
    }
}

/* ---- The player -------------------------------------------------------------------------------------------------- */
static struct {
    PortAutomapBlock list[PORT_AUTOMAP_BLOCKS];
    int count;
    int map;
    uint8_t *cells; /* a cell of the shown plan: 1 when one of them crosses it (made as the player looks about) */
    size_t cell_count;
} blocks = {.map = -1};

void port_automap_set_blocks(int map, const PortAutomapBlock *list, int count) {
    if (count < 0 || list == NULL) {
        count = 0;
    }
    if (count > PORT_AUTOMAP_BLOCKS) {
        count = PORT_AUTOMAP_BLOCKS;
    }
    if (blocks.map == map && blocks.count == count &&
        (count == 0 || memcmp(blocks.list, list, (size_t)count * sizeof(*list)) == 0)) {
        return;
    }
    if (count > 0) {
        memcpy(blocks.list, list, (size_t)count * sizeof(*list));
    }
    blocks.map = map;
    blocks.count = count;
    automap.look = 1;
}

/* Looking about (as Holyland's reveal, Zeptar's amap_fog_reveal): RAYS rays from the player along the floor, SIGHT far,
   each stopped by the first wall at the height of the eye's lower half or by a closed door. A ray follows the floor up
   and down by CLIMB a step; past an edge it sees the floor below and goes on over the gap for GAP steps. */
#define RAYS 256
#define RAY_STEP 50.0f
#define STANDS 350.0f /* the player is told this far over the floor it stands on, at most (its middle: about 200) */
#define RAY_GAP 16

static float looking_from[3]; /* the eye of plan_see */

/* 1 when the middle of a cell is past a wall that breaks: the cell is not seen, though what is this side of the wall is */
static int past_breakable(const Plan *plan, int i, int j, int layer) {
    float middle[3];

    if (plan->breakables == 0) {
        return 0;
    }
    cell_middle(plan, i, j, layer, middle);
    for (int n = 0; n < plan->shape.triangle_count; n++) {
        if (plan->triangles[n].breakable && segment_hits(looking_from, middle, plan->triangles[n].p)) {
            return 1;
        }
    }
    return 0;
}

static int see_cell(Plan *plan, int i, int j, int layer) {
    uint8_t *seen = &plan->seen[(size_t)j * (size_t)plan->view.width + (size_t)i];

    if ((*seen & (1u << layer)) || past_breakable(plan, i, j, layer)) {
        return 0;
    }
    plan->seen_cells += *seen == 0;
    *seen |= (uint8_t)(1u << layer);
    return 1;
}

/* a floor seen: its cell, and those beside it a wall crosses with the same floor (what of them lies this side of the
   wall is often a sliver no ray enters) */
static int see_floor(Plan *plan, int i, int j, int layer) {
    const float y = (float)cell_layers(plan, i, j)[layer].y;

    if (!see_cell(plan, i, j, layer)) {
        return 0;
    }
    for (int n = 0; plan->wall_from != NULL && n < 9; n++) {
        const int ni = i + n % 3 - 1, nj = j + n / 3 - 1;
        const PortAutomapLayer *layers = cell_layers(plan, ni, nj);
        const size_t c = (size_t)nj * (size_t)plan->view.width + (size_t)ni;
        int k;

        if (layers == NULL || plan->wall_from[c] == plan->wall_from[c + 1]) {
            continue;
        }
        k = layer_near(layers, y, RAY_CLIMB);
        if (k >= 0) {
            see_cell(plan, ni, nj, k);
        }
    }
    return 1;
}

static int wall_between(const Plan *plan, int i, int j, const float a[3], const float b[3]) {
    size_t c;

    if (plan->wall_from == NULL || i < 0 || j < 0 || i >= plan->view.width || j >= plan->view.height) {
        return 0;
    }
    if (shape_between(plan, i, j, a, b)) {
        return 1;
    }
    c = (size_t)j * (size_t)plan->view.width + (size_t)i;
    if (blocks.cells[c]) {
        for (int n = 0; n < blocks.count; n++) {
            if (segment_hits(a, b, blocks.list[n].p)) {
                return 1;
            }
        }
    }
    return 0;
}

/* the cells the objects' walls cross, marked: 0 out of memory */
static int blocks_mark(const Plan *plan) {
    const size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;

    if (blocks.cell_count < cells) {
        uint8_t *more = realloc(blocks.cells, cells);

        if (more == NULL) {
            return 0;
        }
        blocks.cells = more;
        blocks.cell_count = cells;
    }
    memset(blocks.cells, 0, cells);
    for (int n = 0; blocks.map == plan->view.map && n < blocks.count; n++) {
        const float (*p)[3] = blocks.list[n].p;
        const int i0 = clamp_int(cell_i(plan, fminf(p[0][0], fminf(p[1][0], p[2][0]))), 0, plan->view.width - 1);
        const int i1 = clamp_int(cell_i(plan, fmaxf(p[0][0], fmaxf(p[1][0], p[2][0]))), 0, plan->view.width - 1);
        const int j0 = clamp_int(cell_j(plan, fminf(p[0][2], fminf(p[1][2], p[2][2]))), 0, plan->view.height - 1);
        const int j1 = clamp_int(cell_j(plan, fmaxf(p[0][2], fmaxf(p[1][2], p[2][2]))), 0, plan->view.height - 1);

        for (int j = j0; j <= j1; j++) {
            for (int i = i0; i <= i1; i++) {
                blocks.cells[(size_t)j * (size_t)plan->view.width + (size_t)i] = 1;
            }
        }
    }
    return 1;
}

static int ray_see(Plan *plan, const float from[3], float dx, float dz) {
    float at[3] = {from[0], from[1], from[2]};
    int gap = 0, changed = 0;

    for (int step = 1; (float)step * RAY_STEP <= PORT_AUTOMAP_SIGHT; step++) {
        float next[3] = {from[0] + dx * (float)step, at[1], from[2] + dz * (float)step}, eye[3], eye_next[3];
        const int i = cell_i(plan, next[0]), j = cell_j(plan, next[2]);
        const int pi = cell_i(plan, at[0]), pj = cell_j(plan, at[2]);
        const PortAutomapLayer *layers = cell_layers(plan, i, j);
        int k = layers != NULL ? layer_near(layers, at[1], RAY_CLIMB) : -1;

        if (k >= 0) {
            next[1] = (float)layers[k].y;
        }
        eye[0] = at[0], eye[1] = at[1] - RAY_HEIGHT, eye[2] = at[2];
        eye_next[0] = next[0], eye_next[1] = next[1] - RAY_HEIGHT, eye_next[2] = next[2];
        if (wall_between(plan, i, j, eye, eye_next) || ((pi != i || pj != j) && wall_between(plan, pi, pj, eye, eye_next))) {
            if (k >= 0) {
                changed |= see_floor(plan, i, j, k);
            }
            break;
        }
        if (k >= 0) {
            gap = 0;
        } else {
            /* over an edge: the first floor under it, near enough */
            for (int n = 0; layers != NULL && n < PORT_AUTOMAP_LAYERS && layers[n].y != PORT_AUTOMAP_NO_Y; n++) {
                if ((float)layers[n].y > at[1] && (float)layers[n].y - at[1] <= PORT_AUTOMAP_SIGHT_UP) {
                    k = n;
                    break;
                }
            }
            if (++gap > RAY_GAP) {
                break;
            }
        }
        if (k >= 0) {
            changed |= see_floor(plan, i, j, k);
        }
        memcpy(at, next, sizeof(at));
    }
    return changed;
}

/* the floors the player sees from where it is, the layer it stands on walked: 1 if any of it is new */
static int plan_see(Plan *plan, const PortAutomapPlayer *player) {
    int pi = cell_i(plan, player->x), pj = cell_j(plan, player->z);
    float from[3] = {player->x, player->y, player->z};
    PortAutomapLayer *layers = cell_layers(plan, pi, pj);
    const int under = layers != NULL ? layer_near(layers, player->y, PORT_AUTOMAP_SIGHT_UP) : -1;
    int changed = 0;

    if (under >= 0) {
        from[1] = (float)layers[under].y;
    }
    looking_from[0] = from[0], looking_from[1] = from[1] - RAY_HEIGHT, looking_from[2] = from[2];
    if (!blocks_mark(plan)) {
        return 0;
    }
    /* about its feet, wall or not */
    for (int j = pj - 1; j <= pj + 1; j++) {
        for (int i = pi - 1; i <= pi + 1; i++) {
            const PortAutomapLayer *near = cell_layers(plan, i, j);
            const int k = near != NULL ? layer_near(near, from[1], 2 * RAY_CLIMB) : -1;

            if (k >= 0) {
                changed |= see_floor(plan, i, j, k);
            }
        }
    }
    for (int r = 0; r < RAYS; r++) {
        const float a = (float)r * (6.2831853f / (float)RAYS);

        changed |= ray_see(plan, from, cosf(a) * RAY_STEP, sinf(a) * RAY_STEP);
    }
    if (under >= 0 && player->y - (float)layers[under].y < PORT_AUTOMAP_SAME_FLOOR && (float)layers[under].y - player->y < STANDS &&
        !(layers[under].flags & PORT_AUTOMAP_WALKED)) {
        layers[under].flags |= PORT_AUTOMAP_WALKED;
        plan->walked[(size_t)pj * (size_t)plan->view.width + (size_t)pi] |= (uint8_t)(1u << under);
        changed = 1;
    }
    return changed;
}

/* ---- The player as the pictures show it ---- */
#define POSES 16
#define LOOK_AGAIN 20.0f /* the player looks about again this far from where it last did */

typedef struct {
    double vblank;      /* when the game's side handed it over */
    PortAutomapPlayer player;
    double mouse_yaw;   /* the mouse's turns in player.heading by then */
    int led;            /* the view was turned to the hand then (instant mouse look) */
} Pose;
static Pose poses[POSES];
static PortAutomapActor pose_actors[POSES][PORT_AUTOMAP_ACTORS]; /* who was there, with each pose */
static int pose_actor_count[POSES];
static PortAutomapActor actors_next[PORT_AUTOMAP_ACTORS]; /* ... with the next one */
static int actor_next_count;
static int pose_count; /* handed over in all: the newest is poses[(pose_count - 1) % POSES] */

static double wrapped(double a) { return remainder(a, 6.283185307179586); }

static void pose_add(const PortAutomapPlayer *player) {
    Pose *pose = &poses[pose_count % POSES];

    memcpy(pose_actors[pose_count % POSES], actors_next, (size_t)actor_next_count * sizeof(actors_next[0]));
    pose_actor_count[pose_count % POSES] = actor_next_count;
    pose->vblank = (double)port_vblank_count();
    pose->player = *player;
    pose->mouse_yaw = port_mouse_lead_spent_yaw();
    pose->led = port_mouse_lead_newest_frame().valid;
    pose_count++;
    if (pose_count >= 2 * POSES) {
        pose_count -= POSES;
    }
}

/* The player came into `map`: where it was before put in that area's frame, when the one it left tells where that lies
   (so that the map runs on over the border as the 3D does) */
static void poses_carry(int map) {
    const PortAutomapShape *shape;
    int from;

    if (pose_count == 0) {
        return;
    }
    from = poses[(pose_count - 1) % POSES].player.map;
    shape = from != map ? port_automap_shape(from) : NULL;
    for (int n = 0; shape != NULL && n < shape->link_count; n++) {
        const PortAutomapLink *link = &shape->links[n];

        if (link->to != map) {
            continue;
        }
        for (int k = 0; k < POSES; k++) {
            if (poses[k].player.map == from) {
                poses[k].player.map = map;
                poses[k].player.x -= link->x;
                poses[k].player.y -= link->y;
                poses[k].player.z -= link->z;
            }
        }
        return;
    }
}

/* The two poses about the picture shown at now_s and how far from the first to the second it is, 0 to 1; the newest
   twice when it is past that */
static double poses_about(double now_s, const Pose **before_out, const Pose **after_out) {
    const double due_s = port_vblank_due_s();
    double at = (double)port_vblank_count() - PORT_AUTOMAP_SHOWN_LATE, past, t = 1.0;
    const Pose *newest, *after, *before;
    const int kept = pose_count < POSES ? pose_count : POSES;

    past = (now_s - due_s) / port_vblank_wall_seconds();
    at += past < -1.0 ? -1.0 : past > 1.0 ? 1.0 : past;
    newest = &poses[(pose_count - 1) % POSES];
    after = before = newest;
    for (int k = 1; k < kept; k++) {
        before = &poses[(pose_count - 1 - k) % POSES];
        if (before->player.map != newest->player.map || before->vblank > after->vblank ||
            after->vblank - before->vblank > STALE_VBLANKS) {
            before = after;
            break;
        }
        if (before->vblank <= at) {
            break;
        }
        after = before;
    }
    if (after->vblank > before->vblank) {
        t = (at - before->vblank) / (after->vblank - before->vblank);
        t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    }
    *before_out = before;
    *after_out = after;
    return t;
}

void port_automap_player_shown(double now_s, PortAutomapPlayer *out) {
    double t, yaw, spent;
    const Pose *after, *before;

    port_automap_player(out);
    if (pose_count == 0 || !out->in_play) {
        return;
    }
    t = poses_about(now_s, &before, &after);
    if (fabsf(after->player.x - before->player.x) + fabsf(after->player.z - before->player.z) > 1000.0f) {
        t = 1.0; /* (a warp within the area) */
    }
    out->x = before->player.x + (after->player.x - before->player.x) * (float)t;
    out->y = before->player.y + (after->player.y - before->player.y) * (float)t;
    out->z = before->player.z + (after->player.z - before->player.z) * (float)t;
    yaw = before->player.heading + t * wrapped((double)after->player.heading - (double)before->player.heading);
    if (after->led && before->led && port_mouse_lead_newest_s() >= 0.0) {
        spent = before->mouse_yaw + t * wrapped(after->mouse_yaw - before->mouse_yaw);
        yaw += wrapped(port_mouse_lead_hand(now_s).yaw_rad - spent);
    }
    out->heading = (float)wrapped(yaw);
}

/* ---- Who is there ---- */
static void actors_forget(void) {
    actor_next_count = 0;
    memset(pose_actor_count, 0, sizeof(pose_actor_count));
}

void port_automap_set_actors(const PortAutomapActor *list, int count) {
    actor_next_count = 0;
    for (int i = 0; list != NULL && i < count && actor_next_count < PORT_AUTOMAP_ACTORS; i++) {
        if (isfinite(list[i].x) && isfinite(list[i].y) && isfinite(list[i].z)) {
            actors_next[actor_next_count++] = list[i];
        }
    }
}

int port_automap_actors_shown(double now_s, const PortAutomapActor **list) {
    static PortAutomapActor shown[PORT_AUTOMAP_ACTORS];
    const Pose *before, *after;
    PortAutomapPlayer player;
    double t = 1.0;
    int b, a;

    *list = shown;
    if (pose_count == 0) {
        return 0;
    }
    port_automap_player(&player);
    before = after = &poses[(pose_count - 1) % POSES];
    if (player.in_play) {
        t = poses_about(now_s, &before, &after);
    }
    b = (int)(before - poses), a = (int)(after - poses);
    memcpy(shown, pose_actors[a], (size_t)pose_actor_count[a] * sizeof(shown[0]));
    for (int i = 0; i < pose_actor_count[a]; i++) {
        PortAutomapActor *to = &shown[i];

        for (int k = 0; k < pose_actor_count[b]; k++) {
            const PortAutomapActor *from = &pose_actors[b][k];

            if (from->id != to->id) {
                continue;
            }
            if (fabsf(to->x - from->x) + fabsf(to->z - from->z) <= 1000.0f) { /* (else it was put there) */
                to->x = from->x + (to->x - from->x) * (float)t;
                to->y = from->y + (to->y - from->y) * (float)t;
                to->z = from->z + (to->z - from->z) * (float)t;
            }
            break;
        }
    }
    return pose_actor_count[a];
}

void port_automap_set_player(const PortAutomapPlayer *player) {
    Plan *plan;

    if (player == NULL) {
        return;
    }
    automap.player = *player;
    automap.polled_vblank = port_vblank_count();
    if (!player->in_play || !isfinite(player->x) || !isfinite(player->y) || !isfinite(player->z)) {
        return;
    }
    poses_carry(player->map);
    pose_add(player);
    if (automap.shown < 0 || automap.plans[automap.shown].view.map != player->map) {
        return;
    }
    if (!automap.look && fabsf(player->x - automap.saw.x) < LOOK_AGAIN && fabsf(player->z - automap.saw.z) < LOOK_AGAIN &&
        fabsf(player->y - automap.saw.y) < LOOK_AGAIN) {
        return;
    }
    automap.look = 0;
    automap.saw = *player;
    plan = &automap.plans[automap.shown];
    if (plan->layers != NULL && plan_see(plan, player)) {
        fog_changed(plan);
    }
}

void port_automap_player(PortAutomapPlayer *out) {
    if (out != NULL) {
        *out = automap.player;
        /* (a count before the poll's: a load put it back) */
        if (port_vblank_count() > automap.polled_vblank + STALE_VBLANKS ||
            port_vblank_count() < automap.polled_vblank) {
            out->in_play = 0;
        }
    }
}

/* ---- Places used ------------------------------------------------------------------------------------------------- */
int port_automap_places_of(int map, const PortAutomapPlace **list) {
    const int index = plan_find(map);

    *list = index >= 0 ? automap.plans[index].places : NULL;
    return index >= 0 ? automap.plans[index].place_count : 0;
}

/* one of the plan's places used is this one */
static int place_known(const Plan *plan, const PortAutomapPlace *place) {
    for (int i = 0; i < plan->place_count; i++) {
        const PortAutomapPlace *p = &plan->places[i];

        if (p->kind == place->kind && fabsf(p->y - place->y) < PORT_AUTOMAP_PLACE_NEAR &&
            hypotf(p->x - place->x, p->z - place->z) < PORT_AUTOMAP_PLACE_NEAR) {
            return 1;
        }
    }
    return 0;
}

void port_automap_place_used(int kind) {
    const PortAutomapPlayer *at = &automap.player;
    const int index = port_automap.enabled && at->in_play ? plan_find(at->map) : -1;
    Plan *plan;

    if (index < 0 || automap.plans[index].seen == NULL || kind < 0 || kind >= PORT_AUTOMAP_PLACE_KINDS) {
        return;
    }
    plan = &automap.plans[index];
    if (place_known(plan, &(PortAutomapPlace){kind, at->x, at->y, at->z})) {
        return;
    }
    if (plan->place_count < PORT_AUTOMAP_PLACES) {
        plan->places[plan->place_count++] = (PortAutomapPlace){kind, at->x, at->y, at->z};
        fog_changed(plan);
        port_log("[automap] a place used in area %d: kind %d", at->map, kind);
    }
}

void port_automap_set_found(int map, const PortAutomapPlace *list, int count) {
    const int index = plan_find(map);
    Plan *plan;

    if (index < 0) {
        return;
    }
    plan = &automap.plans[index];
    plan->found_count = 0;
    for (int i = 0; list != NULL && i < count && plan->found_count < PORT_AUTOMAP_PLACES; i++) {
        if (list[i].kind >= 0 && list[i].kind < PORT_AUTOMAP_PLACE_KINDS && isfinite(list[i].x) && isfinite(list[i].y) &&
            isfinite(list[i].z)) {
            plan->found[plan->found_count++] = list[i];
        }
    }
    plan_changed(plan);
}

int port_automap_found_of(int map, PortAutomapPlace *list) {
    const int index = plan_find(map);
    int count = 0;

    for (int i = 0; index >= 0 && i < automap.plans[index].found_count; i++) {
        if (!place_known(&automap.plans[index], &automap.plans[index].found[i])) {
            list[count++] = automap.plans[index].found[i];
        }
    }
    return count;
}

/* ---- The fog kept ------------------------------------------------------------------------------------------------
   "STAAMAP\0", u32 version 3, u32 areas; each area: s32 map, u32 width, u32 height, f32 x0, f32 z0 (their bits), then
   its seen bytes and its walked bytes, each as u32 length and runs (u8 count 1 to 255, u8 value), then its ways: u32
   count (at most PORT_AUTOMAP_WAYS), each s32 to, f32 x, y, z, then the places used:
   u32 count (at most PORT_AUTOMAP_PLACES), each s32 kind, f32 x, y, z. Little-endian. Version 1 had no ways, version 2
   no places. */
static const uint8_t fog_magic[8] = {'S', 'T', 'A', 'A', 'M', 'A', 'P', 0};
#define FOG_VERSION 4u /* (1: no ways, 2: no places, 3: seen through walls that break; still read) */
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
        areas += automap.plans[i].seen != NULL && !automap.plans[i].unvisited;
    }
    ok = bytes_put(&b, fog_magic, 8) && bytes_put32(&b, FOG_VERSION) && bytes_put32(&b, areas);
    for (int i = 0; ok && i < automap.count; i++) {
        const Plan *plan = &automap.plans[i];
        size_t cells = (size_t)plan->view.width * (size_t)plan->view.height;

        if (plan->seen == NULL || plan->unvisited) {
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
        ok = ok && bytes_put32(&b, (uint32_t)plan->place_count);
        for (int n = 0; ok && n < plan->place_count; n++) {
            const PortAutomapPlace *place = &plan->places[n];
            ok = bytes_put32(&b, (uint32_t)place->kind) && bytes_put32(&b, float_bits(place->x)) &&
                 bytes_put32(&b, float_bits(place->y)) && bytes_put32(&b, float_bits(place->z));
        }
        ok = ok && bytes_put32(&b, (uint32_t)plan->old);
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
    PortAutomapPlace places[PORT_AUTOMAP_PLACES];
    int place_count;
    int old;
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

/* its places likewise (version 3) */
static int read_places(const uint8_t *data, size_t size, size_t *at, FogRecord *r) {
    uint32_t count;

    if (size - *at < 4) {
        return 0;
    }
    count = get32(data + *at);
    *at += 4;
    if (count > PORT_AUTOMAP_PLACES || (size - *at) / 16 < count) {
        return 0;
    }
    for (uint32_t n = 0; n < count; n++, *at += 16) {
        PortAutomapPlace *place = &r->places[n];

        place->kind = (int)get32(data + *at);
        place->x = bits_float(get32(data + *at + 4));
        place->y = bits_float(get32(data + *at + 8));
        place->z = bits_float(get32(data + *at + 12));
        if (place->kind < 0 || place->kind >= PORT_AUTOMAP_PLACE_KINDS || !isfinite(place->x) ||
            !isfinite(place->y) || !isfinite(place->z)) {
            return 0;
        }
    }
    r->place_count = (int)count;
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
    if (version < 1u || version > FOG_VERSION) {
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
            !read_runs(data, size, &at, r->walked, cells) || (version >= 2u && !read_ways(data, size, &at, r)) ||
            (version >= 3u && !read_places(data, size, &at, r))) {
            records_free(records, count);
            return -1;
        }
        r->old = 1;
        if (version >= 4u) {
            if (size - at < 4) {
                records_free(records, count);
                return -1;
            }
            r->old = get32(data + at) != 0;
            at += 4;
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
    free(plan->seen);
    free(plan->walked);
    plan->seen = r->seen;
    plan->walked = r->walked;
    r->seen = r->walked = NULL;
    if (plan->layers == NULL) {
        plan->view = r->view;
    } else if (plan->view.width != r->view.width || plan->view.height != r->view.height ||
               plan->view.x0 != r->view.x0 || plan->view.z0 != r->view.z0) {
        /* (a part of its floor there then and not now, or the other way: onto the cells it has now) */
        const PortAutomapPlan now = plan->view;
        const PortAutomapLayer *layers = plan->view.layers;

        plan->view = r->view;
        if (!fog_move(plan, &now)) {
            plan_free(plan);
            return;
        }
        plan->view.layers = layers;
        cells = (size_t)now.width * (size_t)now.height;
    }
    memcpy(plan->places, r->places, sizeof(plan->places));
    plan->place_count = r->place_count;
    memcpy(plan->ways, r->ways, sizeof(plan->ways));
    plan->way_count = r->way_count;
    plan->old = r->old;
    plan->unvisited = 0;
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
    forget_behind(plan);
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
        plan->place_count = 0;
        plan->old = 0;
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
    automap.look = 1;
    automap.fog_version++;
    return 1;
}

/* ---- A shape kept ------------------------------------------------------------------------------------------------
   "STASHAP\0", u32 version 1, s32 map, u32 triangles, u32 links; each link: s32 to, f32 x, y, z; each triangle: nine
   f32 and u32 floor | type << 8. Little-endian. */
static const uint8_t shape_magic[8] = {'S', 'T', 'A', 'S', 'H', 'A', 'P', 0};
#define SHAPE_VERSION 2u /* 1 had no spawns */
#define SHAPE_HEADER 24
#define SHAPE_SPAWN 20
#define SHAPE_TRIANGLE 40u
#define SHAPE_TRIANGLES_MOST 200000u

size_t port_automap_shape_write(int map, uint8_t **out) {
    const PortAutomapShape *shape = port_automap_shape(map);
    const PortAutomapSpawn *spawns = NULL;
    int spawn_count;
    Bytes b = {NULL, 0, 0};
    int ok;

    *out = NULL;
    if (shape == NULL) {
        return 0;
    }
    ok = bytes_put(&b, shape_magic, 8) && bytes_put32(&b, SHAPE_VERSION) && bytes_put32(&b, (uint32_t)map) &&
         bytes_put32(&b, (uint32_t)shape->triangle_count) && bytes_put32(&b, (uint32_t)shape->link_count);
    spawn_count = port_automap_spawns_of(map, &spawns);
    ok = ok && bytes_put32(&b, (uint32_t)spawn_count);
    for (int i = 0; ok && i < spawn_count; i++) {
        ok = bytes_put32(&b, (uint32_t)spawns[i].id) &&
             bytes_put32(&b, (uint32_t)spawns[i].most | (uint32_t)(spawns[i].creature + 1) << 16) &&
             bytes_put32(&b, float_bits(spawns[i].x)) && bytes_put32(&b, float_bits(spawns[i].y)) &&
             bytes_put32(&b, float_bits(spawns[i].z));
    }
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
        ok = ok && bytes_put32(&b, t->floor | (uint32_t)t->type << 8 | (uint32_t)t->breakable << 16);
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
    PortAutomapSpawn spawns[PORT_AUTOMAP_SPAWNS] = {{0}};
    uint32_t count, links, version, spawn_count = 0;
    int map, any = 0;

    if (data == NULL || size < SHAPE_HEADER || memcmp(data, shape_magic, 8) != 0) {
        return 0;
    }
    version = get32(data + 8);
    if (version < 1u || version > SHAPE_VERSION) {
        return 0;
    }
    map = (int)get32(data + 12);
    count = get32(data + 16);
    links = get32(data + 20);
    if (version >= 2u) { /* (its spawns, which come before the rest: taken off its front, and read as the first) */
        const uint8_t *at = data + SHAPE_HEADER + 4;

        if (size < SHAPE_HEADER + 4 || (spawn_count = get32(data + SHAPE_HEADER)) > PORT_AUTOMAP_SPAWNS ||
            size < SHAPE_HEADER + 4 + (size_t)spawn_count * SHAPE_SPAWN) {
            return 0;
        }
        for (uint32_t i = 0; i < spawn_count; i++, at += SHAPE_SPAWN) {
            spawns[i].id = (int)get32(at);
            spawns[i].most = (int)(get32(at + 4) & 0xffffu);
            spawns[i].creature = (int)(get32(at + 4) >> 16) - 1; /* (0 in the first files that had spawns) */
            spawns[i].x = bits_float(get32(at + 8));
            spawns[i].y = bits_float(get32(at + 12));
            spawns[i].z = bits_float(get32(at + 16));
            if (spawns[i].id < 0 || spawns[i].id > 99 || !isfinite(spawns[i].x) || !isfinite(spawns[i].y) ||
                !isfinite(spawns[i].z)) {
                return 0;
            }
        }
        data += 4 + (size_t)spawn_count * SHAPE_SPAWN;
        size -= 4 + (size_t)spawn_count * SHAPE_SPAWN;
    }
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
            build_wall(p, (int)(kind >> 8 & 0xffu), (kind >> 16 & 1u) != 0);
        }
    }
    port_automap_build_end_aside();
    port_automap_set_spawns(map, spawns, (int)spawn_count);
    return port_automap_shape(map) != NULL;
}

/* ---- Where enemies may still come --------------------------------------------------------------------------------- */
void port_automap_set_spawns(int map, const PortAutomapSpawn *list, int count) {
    const int index = plan_find(map);
    Plan *plan;

    if (index < 0) {
        return;
    }
    plan = &automap.plans[index];
    plan->spawn_count = 0;
    for (int i = 0; list != NULL && i < count && plan->spawn_count < PORT_AUTOMAP_SPAWNS; i++) {
        PortAutomapSpawn *spawn = &plan->spawns[plan->spawn_count++];

        *spawn = list[i];
        spawn->left = spawn->out = 0;
    }
    plan_changed(plan);
}

int port_automap_spawns_of(int map, const PortAutomapSpawn **list) {
    const int index = plan_find(map);

    *list = index >= 0 ? automap.plans[index].spawns : NULL;
    return index >= 0 ? automap.plans[index].spawn_count : 0;
}

void port_automap_spawn_now(int map, int i, int left, int out) {
    const int index = plan_find(map);
    PortAutomapSpawn *spawn;

    if (index < 0 || i < 0 || i >= automap.plans[index].spawn_count) {
        return;
    }
    spawn = &automap.plans[index].spawns[i];
    if (spawn->left != left || spawn->out != out) {
        spawn->left = left;
        spawn->out = out;
        plan_changed(&automap.plans[index]);
    }
}

/* ---- Markers ----------------------------------------------------------------------------------------------------- */
void port_automap_set_markers(int map, const PortAutomapMarker *list, int count) {
    const int index = plan_find(map);
    PortAutomapMarker *kept = NULL;
    Plan *plan;

    if (index < 0) {
        return;
    }
    plan = &automap.plans[index];
    if (count < 0 || list == NULL) {
        count = 0;
    }
    if (count > PORT_AUTOMAP_MARKERS) {
        count = PORT_AUTOMAP_MARKERS;
    }
    if (plan->marker_count == count && (count == 0 || memcmp(plan->markers, list, (size_t)count * sizeof(*list)) == 0)) {
        return; /* (the same: the drawing is not made again) */
    }
    if (count > 0) {
        kept = malloc((size_t)count * sizeof(*list));
        if (kept == NULL) {
            return;
        }
        memcpy(kept, list, (size_t)count * sizeof(*list));
    }
    free(plan->markers);
    plan->markers = kept;
    plan->marker_count = count;
    plan_changed(plan);
}

int port_automap_markers_of(int map, const PortAutomapMarker **list) {
    const int index = plan_find(map);

    *list = index >= 0 ? automap.plans[index].markers : NULL;
    return index >= 0 ? automap.plans[index].marker_count : 0;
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

int port_automap_ways_of(int map, const PortAutomapWay **list) {
    const int index = plan_find(map);

    *list = index >= 0 ? automap.plans[index].ways : NULL;
    return index >= 0 ? automap.plans[index].way_count : 0;
}

int port_automap_ways(const PortAutomapWay **list) {
    if (automap.shown < 0) {
        *list = NULL;
        return 0;
    }
    return port_automap_ways_of(automap.plans[automap.shown].view.map, list);
}

/* ---- What is known, for a comparison ---------------------------------------------------------------------------- */
void port_automap_dump(void) {
    for (int n = 0; n < automap.count; n++) {
        const Plan *plan = &automap.plans[n];
        const int map = plan->view.map;
        uint32_t hash = 2166136261u;
        PortAutomapPlace found[PORT_AUTOMAP_PLACES];
        const PortAutomapSpawn *spawns = NULL;
        const int spawn_count = port_automap_spawns_of(map, &spawns);

        for (int i = 0; plan->triangles != NULL && i < plan->shape.triangle_count; i++) {
            const uint8_t *bytes = (const uint8_t *)plan->triangles[i].p;

            for (size_t k = 0; k < sizeof(plan->triangles[i].p); k++) {
                hash = (hash ^ bytes[k]) * 16777619u;
            }
        }
        fprintf(stderr, "map-dump %d shape %s %d %08x parts %08x\n", map, plan->from_game ? "game" : "aside",
                plan->shape.triangle_count, (unsigned)hash, (unsigned)plan->parts);
        for (int i = 0; i < plan->shape.link_count; i++) {
            const PortAutomapLink *l = &plan->shape.links[i];

            fprintf(stderr, "map-dump %d link %d %.0f %.0f %.0f\n", map, l->to, (double)l->x, (double)l->y, (double)l->z);
        }
        for (int i = 0; i < plan->marker_count; i++) {
            const PortAutomapMarker *m = &plan->markers[i];

            fprintf(stderr, "map-dump %d marker %d %d %d %.0f %.0f %.0f\n", map, m->kind, m->flags, m->item, (double)m->x,
                    (double)m->y, (double)m->z);
        }
        for (int i = 0; i < spawn_count; i++) {
            fprintf(stderr, "map-dump %d spawn %d %d %d %.0f %.0f %.0f left %d\n", map, spawns[i].id, spawns[i].most,
                    spawns[i].creature, (double)spawns[i].x, (double)spawns[i].y, (double)spawns[i].z, spawns[i].left);
        }
        for (int i = 0; i < plan->found_count; i++) {
            found[i] = plan->found[i];
            fprintf(stderr, "map-dump %d place %d %.0f %.0f %.0f\n", map, found[i].kind, (double)found[i].x,
                    (double)found[i].y, (double)found[i].z);
        }
    }
}
