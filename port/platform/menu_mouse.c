/* The mouse in the game's menus (port/include/port/menu_mouse.h; docs/CONTROLS.md, "The mouse in the menus") */
#include "port/menu_mouse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/widescreen.h"

#define MAX_TARGETS 96
#define MAX_EDGES 8
#define REPEAT_AFTER 20 /* game frames an arrow is held before it presses again */
#define REPEAT_EVERY 4
#define PICK_FRAMES 30 /* a click, a hover or a notch the menu does not take in so long is dropped */
#define SPIN_MS 200u   /* notches no further apart than this are one spin */

typedef enum { TARGET_NONE, TARGET_ENTRY, TARGET_BUTTON, TARGET_ARROW, TARGET_SLIDER } TargetKind;

typedef struct {
    TargetKind kind;
    int group; /* an entry's */
    int index; /* an entry's or a slider's; a button's bits */
    int live;
    float left, top, right, bottom; /* in the picture */
} Target;

typedef struct {
    Target of[MAX_TARGETS];
    int count;
} Targets;

typedef struct {
    int down;
    float x, y;
} Edge;

typedef struct {
    int on, from, row, centre;
} Hold;

static int enabled, picking, screen_now = -1;
static Targets drawing, drawn;
static int shape_across = 4, shape_down = 3; /* the picture's */
static float at_x = -1.0f, at_y = -1.0f;
static int moved;
static Edge edges[MAX_EDGES];
static int edge_count;
static Target pressed; /* what the button went down on */
static int pressed_frames;
static Target want, clicked; /* the entry the cursor is to go to; the one to confirm */
static int want_frames, clicked_frames;
static int wheel_waiting, wheel_frames;
static uint64_t wheel_last_ms;
static int wheel_owner; /* whose the spin is: 1 the menus' */
static Hold holds[MENU_MOUSE_GROUPS];

/* ---- As the menu draws ---------------------------------------------------------------------------------------- */
float port_menu_mouse_picture_x(int across, int down, int section, float x) {
    PortShape shape = {across, down};
    float scale = (float)port_shape_squeeze_num(shape) / (float)port_shape_squeeze_den(shape);
    int side = 0, inset = 0;
    float anchor;

    port_menu_place(shape, section, &side, &inset); /* (the 2D's: the middle) */
    anchor = MENU_MOUSE_WIDTH * 0.5f * (float)(1 + side);
    return anchor + (x - anchor) * scale + (float)inset / 16.0f;
}

void port_menu_mouse_draw_begin(int across, int down) {
    drawing.count = 0;
    shape_across = across;
    shape_down = down;
}

static void add(TargetKind kind, int group, int index, int section, const float rect[4], int live) {
    Target *t;

    if (drawing.count >= MAX_TARGETS) {
        return;
    }
    t = &drawing.of[drawing.count++];
    t->kind = kind;
    t->group = group;
    t->index = index;
    t->live = live;
    t->left = port_menu_mouse_picture_x(shape_across, shape_down, section, rect[0]);
    t->right = port_menu_mouse_picture_x(shape_across, shape_down, section, rect[2]);
    t->top = rect[1];
    t->bottom = rect[3];
}

void port_menu_mouse_entry(int group, int index, int section, const float rect[4], int live) {
    add(TARGET_ENTRY, group, index, section, rect, live);
}

void port_menu_mouse_button(unsigned bits, int repeats, int section, const float rect[4]) {
    add(repeats ? TARGET_ARROW : TARGET_BUTTON, 0, (int)bits, section, rect, 1);
}

void port_menu_mouse_slider(int index, int section, const float rect[4]) {
    add(TARGET_SLIDER, 0, index, section, rect, 1);
}

/* STA_MENU_MOUSE_LOG=1 (developers): the targets, each time they change */
static void log_targets(void) {
    static const char *const kinds[] = {"-", "entry", "button", "arrow", "slider"};
    static int on = -1;

    if (on < 0) {
        on = getenv("STA_MENU_MOUSE_LOG") != NULL;
    }
    if (!on || (drawing.count == drawn.count &&
                memcmp(drawing.of, drawn.of, sizeof(Target) * (size_t)drawn.count) == 0)) {
        return;
    }
    fprintf(stderr, "menu mouse: screen %#x, %d targets\n", (unsigned)screen_now, drawing.count);
    for (int i = 0; i < drawing.count; i++) {
        const Target *t = &drawing.of[i];

        fprintf(stderr, "  %s %d:%#x%s %.0f,%.0f %.0f,%.0f\n", kinds[t->kind], t->group, (unsigned)t->index,
                t->live ? "" : " moving", t->left, t->top, t->right, t->bottom);
    }
}

void port_menu_mouse_draw_end(void) {
    log_targets();
    drawn = drawing;
}

/* ---- As the menu reads its input ------------------------------------------------------------------------------ */
/* What is at a point of the picture: what was drawn last is on top, and an entry under anything else on it. With
   `entries` 1, the entry there whatever is on it. */
static Target target_at(float x, float y, int entries) {
    Target found = {TARGET_NONE, 0, 0, 0, 0, 0, 0, 0};

    for (int i = drawn.count - 1; i >= 0; i--) {
        const Target *t = &drawn.of[i];

        if (!t->live || x < t->left || x >= t->right || y < t->top || y >= t->bottom) {
            continue;
        }
        if (t->kind != TARGET_ENTRY) {
            if (!entries) {
                return *t;
            }
        } else if (found.kind == TARGET_NONE) {
            found = *t;
        }
    }
    return found;
}

static int same_target(const Target *a, const Target *b) {
    return a->kind == b->kind && a->group == b->group && a->index == b->index;
}

static int any_live_entry(void) {
    for (int i = 0; i < drawn.count; i++) {
        if (drawn.of[i].kind == TARGET_ENTRY && drawn.of[i].live) {
            return 1;
        }
    }
    return 0;
}

static void want_entry(const Target *entry) {
    if (entry->kind == TARGET_ENTRY) {
        want = *entry;
        want_frames = 0;
    }
}

static void drop_all(void) {
    pressed.kind = want.kind = clicked.kind = TARGET_NONE;
    edge_count = 0;
    moved = 0;
    wheel_waiting = 0;
}

static unsigned take_edge(const Edge *edge) {
    Target at = target_at(edge->x, edge->y, 0);
    Target entry;
    unsigned bits = 0;

    if (edge->down) {
        pressed = at;
        pressed_frames = 0;
        entry = target_at(edge->x, edge->y, 1);
        want_entry(&entry);
        return at.kind == TARGET_ARROW ? (unsigned)at.index : 0;
    }
    if (pressed.kind != TARGET_NONE && same_target(&pressed, &at)) {
        if (at.kind == TARGET_ENTRY) {
            want_entry(&at);
            clicked = at;
            clicked_frames = 0;
        } else if (at.kind == TARGET_BUTTON) {
            bits = (unsigned)at.index;
        }
    }
    pressed.kind = TARGET_NONE;
    return bits;
}

unsigned port_menu_mouse_frame(int screen, int settled, int picks, int keys) {
    unsigned bits = 0;

    picking = picks;
    if (!enabled || !settled || screen != screen_now) {
        screen_now = screen;
        drop_all();
        return 0;
    }
    if (keys) { /* (a hover not taken yet gives way) */
        want.kind = clicked.kind = TARGET_NONE;
        moved = 0;
        wheel_waiting = 0;
    }
    if (want.kind != TARGET_NONE && ++want_frames > PICK_FRAMES) {
        want.kind = TARGET_NONE;
    }
    if (clicked.kind != TARGET_NONE && ++clicked_frames > PICK_FRAMES) {
        clicked.kind = TARGET_NONE;
    }
    if (wheel_waiting != 0 && ++wheel_frames > PICK_FRAMES) {
        wheel_waiting = 0;
    }
    if (moved && pressed.kind != TARGET_SLIDER && any_live_entry()) { /* (a list that rolls is waited for) */
        Target entry = target_at(at_x, at_y, 1);

        want_entry(&entry);
        moved = 0;
    }
    for (int i = 0; i < edge_count; i++) {
        bits |= take_edge(&edges[i]);
    }
    edge_count = 0;
    if (pressed.kind == TARGET_ARROW) {
        Target at = target_at(at_x, at_y, 0);

        pressed_frames++;
        if (pressed_frames > REPEAT_AFTER && pressed_frames % REPEAT_EVERY == 0 && same_target(&pressed, &at)) {
            bits |= (unsigned)pressed.index;
        }
    }
    return bits;
}

int port_menu_mouse_pick(int group, int cursor, int *confirm) {
    int row = -1;

    *confirm = 0;
    if (want.kind != TARGET_NONE && want.group == group) {
        if (want.index == cursor) {
            want.kind = TARGET_NONE;
        } else {
            row = want.index;
        }
    }
    if (clicked.kind != TARGET_NONE && clicked.group == group) {
        if (clicked.index == cursor) {
            clicked.kind = TARGET_NONE;
            *confirm = 1;
        } else {
            row = clicked.index;
        }
    }
    return row;
}

int port_menu_mouse_click(int group) {
    if (clicked.kind == TARGET_NONE || clicked.group != group) {
        return -1;
    }
    clicked.kind = want.kind = TARGET_NONE;
    return clicked.index;
}

int port_menu_mouse_at(float *x, float *y) {
    *x = at_x;
    *y = at_y;
    return enabled && at_x >= 0.0f;
}

int port_menu_mouse_covers(float x, float y) {
    Target at = target_at(x, y, 0);

    return at.kind != TARGET_NONE && !(at.kind == TARGET_ENTRY && at.group == MENU_MOUSE_POINTS);
}

int port_menu_mouse_drag(float *along) {
    float part;

    if (pressed.kind != TARGET_SLIDER) {
        return -1;
    }
    part = (at_x - pressed.left) / (pressed.right - pressed.left);
    *along = part < 0.0f ? 0.0f : part > 1.0f ? 1.0f : part;
    return pressed.index;
}

int port_menu_mouse_wheel(void) {
    int step = wheel_waiting > 0 ? 1 : wheel_waiting < 0 ? -1 : 0;

    wheel_waiting -= step;
    wheel_frames = 0;
    return step;
}

void port_menu_mouse_hold(int group, int from, int row, int centre) {
    Hold hold = {1, from, row, centre};

    holds[group] = hold;
}

int port_menu_mouse_centre(int group, int cursor) {
    Hold *hold = &holds[group];

    if (!hold->on) {
        return cursor;
    }
    if (cursor == hold->row) {
        hold->from = hold->row; /* (it has moved: back on `from` would be a key's doing) */
        return hold->centre;
    }
    if (cursor == hold->from) {
        return hold->centre;
    }
    hold->on = 0;
    return cursor;
}

int port_menu_mouse_held(int group) {
    return holds[group].on ? holds[group].row : -1;
}

void port_menu_mouse_let_go(int group) {
    holds[group].on = 0;
}

/* ---- The host's side ------------------------------------------------------------------------------------------ */
void port_menu_mouse_enable(int on) {
    if (enabled && !on) {
        drop_all();
        memset(holds, 0, sizeof(holds));
    }
    enabled = on;
}

void port_menu_mouse_moved(float x, float y) {
    if (x != at_x || y != at_y) {
        at_x = x;
        at_y = y;
        moved = 1;
    }
}

void port_menu_mouse_left(int down, float x, float y) {
    Edge edge = {down, x, y};

    at_x = x;
    at_y = y;
    if (enabled && edge_count < MAX_EDGES) {
        edges[edge_count++] = edge;
    }
}

void port_menu_mouse_away(void) {
    at_x = at_y = -1.0f;
    drop_all();
}

int port_menu_mouse_turned(int notches, uint64_t now_ms, int in_menus) {
    if (!enabled) {
        return 0;
    }
    if (wheel_last_ms == 0 || now_ms - wheel_last_ms > SPIN_MS) {
        wheel_owner = in_menus;
    }
    wheel_last_ms = now_ms;
    if (wheel_owner != in_menus) {
        return 1;
    }
    if (!in_menus) {
        return 0;
    }
    if (wheel_waiting * notches < 0) { /* (turned back) */
        wheel_waiting = 0;
    }
    wheel_waiting += notches;
    wheel_frames = 0;
    return 1;
}

int port_menu_mouse_takes_left(void) {
    return enabled && picking;
}
