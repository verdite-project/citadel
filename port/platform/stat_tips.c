/* Tooltips over the stats in the game's menus (port/include/port/stat_tips.h; docs/CONTROLS.md, "The mouse in the
   menus") */
#include "port/stat_tips.h"

#include <math.h>
#include <string.h>

#include "port/menu_mouse.h"

#define MAX_AREAS 32
#define REST_FRAMES 7 /* game frames (30 a second) the pointer rests on a stat before its tooltip comes */
#define FADE_IN 0.2f  /* a game frame's part of the fade */
#define FADE_OUT 0.25f
#define STILL 0.5f    /* a stat that moved more than this since the last picture is on a menu that slides */
#define GAP 6.0f      /* between a stat and its tooltip */
#define EDGE 8.0f     /* between a tooltip and the picture's edge */
#define NOT_BESIDE 1000.0f /* over or under a stat is as bad as beside it with so much of the others hidden */

typedef struct {
    PortStatTip stat;
    int section;
    float left, top, right, bottom; /* in the picture */
} Area;

typedef struct {
    Area of[MAX_AREAS];
    int count;
} Areas;

static int enabled;
static int shape_across = 4, shape_down = 3; /* the picture's */
static Areas drawing, drawn;                 /* this picture's, the last one's */
static int screen_now = -1, ready;           /* the menu takes input, with no message box up */
static int quiet;                            /* since a key: none until the pointer moves */
static float quiet_x, quiet_y;
static Area over; /* what the pointer rests on, for `rested` pictures (0: nothing) */
static int rested;
static Area shown; /* the tooltip's, `alpha` of it */
static float alpha;

/* ---- As the menu draws ---------------------------------------------------------------------------------------- */
void port_stat_tips_draw_begin(int across, int down) {
    drawn = drawing;
    drawing.count = 0;
    shape_across = across;
    shape_down = down;
}

void port_stat_tips_area(PortStatTip stat, int section, const float rect[4]) {
    Area *a;

    if (!enabled || drawing.count >= MAX_AREAS) {
        return;
    }
    a = &drawing.of[drawing.count++];
    a->stat = stat;
    a->section = section;
    a->left = port_menu_mouse_picture_x(shape_across, shape_down, section, rect[0]);
    a->right = port_menu_mouse_picture_x(shape_across, shape_down, section, rect[2]);
    a->top = rect[1];
    a->bottom = rect[3];
}

static int moved(const Area *a) {
    for (int i = 0; i < drawn.count; i++) {
        const Area *was = &drawn.of[i];

        if (was->stat == a->stat && was->section == a->section && fabsf(was->left - a->left) <= STILL &&
            fabsf(was->top - a->top) <= STILL) { /* (a stat can be in two places, one of them off the picture) */
            return 0;
        }
    }
    return 1;
}

/* The stat at the pointer: what was drawn last is on top */
static const Area *area_at(float x, float y) {
    for (int i = drawing.count - 1; i >= 0; i--) {
        const Area *a = &drawing.of[i];

        if (x >= a->left && x < a->right && y >= a->top && y < a->bottom) {
            return a;
        }
    }
    return NULL;
}

static const Area *pointed(void) {
    const Area *a;
    float x, y;

    if (!enabled || !ready || !port_menu_mouse_at(&x, &y)) {
        return NULL;
    }
    if (quiet && x == quiet_x && y == quiet_y) {
        return NULL;
    }
    quiet = 0;
    a = area_at(x, y);
    return a == NULL || moved(a) || port_menu_mouse_covers(x, y) ? NULL : a;
}

int port_stat_tips_show(PortStatTipShown *tip) {
    const Area *a = pointed();

    if (a == NULL) {
        rested = 0;
        alpha = alpha > FADE_OUT && enabled ? alpha - FADE_OUT : 0.0f;
    } else {
        rested = rested > 0 && over.stat == a->stat ? rested + 1 : 1;
        over = *a;
        if (alpha > 0.0f || rested > REST_FRAMES) { /* (from one stat to the next: at once) */
            shown = *a;
            alpha = alpha + FADE_IN < 1.0f ? alpha + FADE_IN : 1.0f;
        }
    }
    if (alpha <= 0.0f) {
        return 0;
    }
    tip->stat = shown.stat;
    tip->alpha = alpha;
    tip->section = shown.section;
    return 1;
}

static float shared(float from, float to, float other_from, float other_to) {
    float low = from > other_from ? from : other_from, high = to < other_to ? to : other_to;

    return high > low ? high - low : 0.0f;
}

/* How much of the picture's stats a tooltip there hides */
static float hides(float left, float top, float width, float height) {
    float sum = 0.0f;

    for (int i = 0; i < drawing.count; i++) {
        const Area *a = &drawing.of[i];

        sum += shared(left, left + width, a->left, a->right) * shared(top, top + height, a->top, a->bottom);
    }
    return sum;
}

static float within(float at, float size, float whole) {
    return at + size > whole - EDGE ? whole - EDGE - size : at < EDGE ? EDGE : at;
}

typedef struct {
    float x, y, cost; /* (cost below 0: none yet) */
} Place;

static void try_place(Place *best, float x, float y, float width, float height, float cost) {
    if (x < EDGE || x + width > MENU_MOUSE_WIDTH - EDGE || y < EDGE || y + height > MENU_MOUSE_HEIGHT - EDGE) {
        return;
    }
    cost += hides(x, y, width, height);
    if (best->cost < 0.0f || cost < best->cost) {
        best->x = x;
        best->y = y;
        best->cost = cost;
    }
}

/* Beside the stat, level with it: to its right or left, there or past the stats beside it, whichever hides the fewest
   of them and is then the nearest; over or under it when each of those hides more */
void port_stat_tips_place(float width, float height, float *left, float *top) {
    float origin = port_menu_mouse_picture_x(shape_across, shape_down, shown.section, 0.0f);
    float scale = port_menu_mouse_picture_x(shape_across, shape_down, shown.section, 1.0f) - origin;
    float wide = width * scale;
    float x = within(0.5f * (shown.left + shown.right - wide), wide, MENU_MOUSE_WIDTH);
    float y = within(0.5f * (shown.top + shown.bottom - height), height, MENU_MOUSE_HEIGHT);
    Place best = {x, shown.bottom + GAP, -1.0f};

    for (int i = -1; i < drawing.count; i++) {
        const Area *beside = i < 0 ? &shown : &drawing.of[i];
        float right_of = beside->right + GAP, left_of = beside->left - GAP - wide;

        if (beside->right >= shown.right) {
            try_place(&best, right_of, y, wide, height, right_of - shown.right);
        }
        if (beside->left <= shown.left) {
            try_place(&best, left_of, y, wide, height, shown.left - left_of - wide);
        }
    }
    try_place(&best, x, shown.top - GAP - height, wide, height, NOT_BESIDE);
    try_place(&best, x, shown.bottom + GAP, wide, height, NOT_BESIDE);
    *left = (best.x - origin) / scale;
    *top = best.y;
}

/* ---- As the menu reads its input ------------------------------------------------------------------------------ */
void port_stat_tips_read(int screen, int settled, int dialog, int keys) {
    ready = settled && !dialog;
    if (screen != screen_now) { /* (another menu: not even faded) */
        screen_now = screen;
        alpha = 0.0f;
        rested = 0;
    }
    if (keys && port_menu_mouse_at(&quiet_x, &quiet_y)) {
        quiet = 1;
    }
}

/* ---- Text ----------------------------------------------------------------------------------------------------- */
int port_stat_tips_wide(uint16_t *out, int size, const char *text) {
    const unsigned char *s = (const unsigned char *)text;
    int count = 0;

    while (*s != 0 && count < size - 1) {
        unsigned code = *s++;
        int more = code >= 0xE0 ? 2 : code >= 0xC0 ? 1 : 0;

        code &= more == 2 ? 0x0F : more == 1 ? 0x1F : 0x7F;
        for (; more > 0 && *s != 0; more--) {
            code = code << 6 | (*s++ & 0x3F);
        }
        out[count++] = (uint16_t)code;
    }
    out[count] = 0;
    return count;
}

static int is_japanese(uint16_t c) {
    return c > 0x3000;
}

/* A Japanese line cannot begin with these: the stops, a closing bracket, the long vowel, the small kana */
static int begins_no_line(uint16_t c) {
    static const uint16_t never[] = {0x3001, 0x3002, 0x300D, 0x300F, 0x30FB, 0xFF01, 0xFF09, 0xFF0C, 0xFF0E, 0xFF1F,
                                     0x30FC, 0x3063, 0x3083, 0x3085, 0x3087, 0x30C3, 0x30E3, 0x30E5, 0x30E7, 0x30A1,
                                     0x30A3, 0x30A5, 0x30A7, 0x30A9, 0};

    for (int i = 0; never[i] != 0; i++) {
        if (never[i] == c) {
            return 1;
        }
    }
    return 0;
}

int port_stat_tips_wrap(uint16_t *out, int size, const uint16_t *text, float room, PortTipMeasure *measure,
                        float *widest) {
    int line = 0, count = 0, lines = 1; /* where the line begins in out; how much is in out */

    while (*text != 0) {
        int from = count, at = 0, spaces;

        /* the next piece that is not broken: the spaces before it, and a word or a Japanese character */
        while (text[at] == ' ') {
            at++;
        }
        spaces = at;
        if (is_japanese(text[at])) {
            at++;
        } else {
            while (text[at] != 0 && text[at] != ' ' && text[at] != '\n' && !is_japanese(text[at])) {
                at++;
            }
        }
        while (at > spaces && begins_no_line(text[at])) {
            at++;
        }
        if (at == 0) { /* its own newline */
            at = 1;
        }
        if (count + at + 2 > size) {
            break;
        }
        memcpy(out + count, text, (size_t)at * sizeof(*out));
        out[count + at] = 0;
        if (text[0] == '\n') {
            line = count + 1;
            lines++;
        } else if (from > line && measure(out + line) > room) { /* it goes on the next line */
            out[from] = '\n';
            memcpy(out + from + 1, text + spaces, (size_t)(at - spaces) * sizeof(*out));
            count += 1 - spaces;
            line = from + 1;
            lines++;
        }
        count += at;
        text += at;
    }
    out[count] = 0;
    *widest = 0.0f;
    for (int i = 0; i <= count; i++) {
        if (i == 0 || out[i - 1] == '\n') {
            float width = measure(out + i);

            *widest = width > *widest ? width : *widest;
        }
    }
    return lines;
}

/* ---- The host's side ------------------------------------------------------------------------------------------ */
void port_stat_tips_enable(int on) {
    if (enabled && !on) {
        drawing.count = 0;
        rested = 0;
        alpha = 0.0f;
    }
    enabled = on;
}
