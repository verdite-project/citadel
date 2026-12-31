/* The widescreen picture's shapes (port_options.widescreen), Holyland's: the PS2's 4:3 (off), the common screens'
   shapes, and Fill, the window's own. By number and by name (settings.json's "widescreen", --widescreen=). A shape
   is one entry in the table below.

   The game draws its 3D world into the PS2's 640 x 448 frame with a field of view as wide as the shape
   (Camera_UpdateView, patched: port_widescreen_squeeze()), and the window shows the frame at the shape.
   Header only: the pure maths here are unit tested (tests/widescreen_test.c); the shape in use now, which for Fill
   follows the window, is port_picture_shape() (port/platform/window_sdl.c). */
#ifndef PORT_WIDESCREEN_H
#define PORT_WIDESCREEN_H

#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_SHAPE_4_3,   /* widescreen off: the PS2's (settings.json's false) */
    PORT_SHAPE_16_9,  /* --widescreen's, and settings.json's true from before the shapes */
    PORT_SHAPE_16_10,
    PORT_SHAPE_21_9,  /* 64:27, 2560 x 1080's (3440 x 1440 is 43:18, a hair wider: Fill fits it exactly) */
    PORT_SHAPE_32_9,
    PORT_SHAPE_FILL,  /* the window's own shape, kept between 4:3 and 32:9 */
    PORT_SHAPE_COUNT
};

/* A picture's shape, in lowest terms */
typedef struct {
    int across, down;
} PortShape;

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* the player menu's */
    PortShape shape;   /* (Fill's: the one used with no window, 16:9) */
} PortShapeChoice;

static inline const PortShapeChoice *port_shape_choice(int choice) {
    static const PortShapeChoice choices[PORT_SHAPE_COUNT] = {
        {"off", "Off", {4, 3}},          /* PORT_SHAPE_4_3 (in the enum's order) */
        {"16:9", "16:9", {16, 9}},       /* PORT_SHAPE_16_9 */
        {"16:10", "16:10", {8, 5}},      /* PORT_SHAPE_16_10 */
        {"21:9", "21:9", {64, 27}},      /* PORT_SHAPE_21_9 */
        {"32:9", "32:9", {32, 9}},       /* PORT_SHAPE_32_9 */
        {"fill", "Fill Screen", {16, 9}}, /* PORT_SHAPE_FILL */
    };
    return choice >= 0 && choice < PORT_SHAPE_COUNT ? &choices[choice] : NULL;
}

/* The choice named name, or -1 for none */
static inline int port_shape_from_name(const char *name) {
    for (int c = 0; name != NULL && c < PORT_SHAPE_COUNT; c++) {
        if (strcmp(port_shape_choice(c)->name, name) == 0) {
            return c;
        }
    }
    return -1;
}

static inline int port_shape_gcd(int a, int b) {
    while (b != 0) {
        int r = a % b;
        a = b;
        b = r;
    }
    return a;
}

/* The picture's shape for a choice, in a window of window_w x window_h pixels (0 x 0: none known). Fill's is the
   window's, kept between 4:3 (a narrower window shows 4:3 with bars above and below) and 32:9. */
static inline PortShape port_shape_of(int choice, int window_w, int window_h) {
    const PortShapeChoice *c = port_shape_choice(choice);
    PortShape s;

    if (c == NULL) {
        c = port_shape_choice(PORT_SHAPE_4_3);
    }
    if (choice != PORT_SHAPE_FILL || window_w <= 0 || window_h <= 0) {
        return c->shape;
    }
    if ((long long)window_w * 3 < (long long)window_h * 4) {
        return port_shape_choice(PORT_SHAPE_4_3)->shape;
    }
    if ((long long)window_w * 9 > (long long)window_h * 32) {
        return port_shape_choice(PORT_SHAPE_32_9)->shape;
    }
    int g = port_shape_gcd(window_w, window_h);
    s.across = window_w / g;
    s.down = window_h / g;
    return s;
}

/* A 4:3 width's in the shape's, as a fraction squeeze_num / squeeze_den (3/4 at 16:9, 1 at 4:3): the 2D's squeeze
   and the game's projection's across */
static inline long long port_shape_squeeze_num(PortShape s) {
    return 4LL * s.down;
}
static inline long long port_shape_squeeze_den(PortShape s) {
    return 3LL * s.across;
}

/* x (in any unit) squeezed about anchor, rounded toward anchor as the GS's 12.4 vertices are */
static inline int port_shape_squeeze_x(PortShape s, int x, int anchor) {
    return anchor + (int)((long long)(x - anchor) * port_shape_squeeze_num(s) / port_shape_squeeze_den(s));
}

/* The renderer's scale across for its scale down (--native-widescreen): the smallest whole number at least the
   shape's width over 4:3's times it, so that a GS pixel's width on the screen is never more than a target pixel's
   height; but no more than the renderer's frame holds (PORT_GS_FRAME_PIXELS: 24 = 6 across x 4 down), so the widest
   shapes at the highest scales draw a little softer across. */
static inline int port_shape_scale_x(PortShape s, int scale) {
    long long num = 3LL * s.across * scale, den = 4LL * s.down;
    int x = (int)((num + den - 1) / den);
    int most = scale > 0 ? 24 / scale : 1;

    if (x > most) {
        x = most;
    }
    return x < scale ? scale : x;
}

/* ---- The HUD's area (port_options.widescreen_hud) ----------------------------------------------------------------
   Where in a wide picture the HUD lays out: the game's gauges, the stats bar and the quick slots against its left and
   right edges (port/platform/gs.c), the minimap, its timers and the frame-rate counter in its corners (the overlay).
   An area at most so wide, centred: on a picture narrower than the area, the picture's edges. The values keep
   settings.json's and the menu's from before the areas (0 the edges, 1 centred). */
enum {
    PORT_HUD_EDGES,   /* the picture's edges ("corner") */
    PORT_HUD_CENTRED, /* the 4:3 middle ("centred"), where the menus are */
    PORT_HUD_16_9,
    PORT_HUD_21_9,
    PORT_HUD_COUNT
};

typedef struct {
    const char *name;  /* settings.json's "widescreen_hud" */
    const char *label; /* the player menu's */
    PortShape shape;   /* the widest the area is ({0, 0}: the whole picture) */
} PortHudArea;

static inline const PortHudArea *port_hud_area(int area) {
    static const PortHudArea areas[PORT_HUD_COUNT] = {
        {"corner", "Screen Edges", {0, 0}},  /* PORT_HUD_EDGES (in the enum's order) */
        {"centred", "4:3 (Centred)", {4, 3}}, /* PORT_HUD_CENTRED */
        {"16:9", "16:9", {16, 9}},           /* PORT_HUD_16_9 */
        {"21:9", "21:9", {64, 27}},          /* PORT_HUD_21_9 */
    };
    return area >= 0 && area < PORT_HUD_COUNT ? &areas[area] : NULL;
}

/* The area named name, or -1 for none */
static inline int port_hud_area_from_name(const char *name) {
    for (int a = 0; name != NULL && a < PORT_HUD_COUNT; a++) {
        if (strcmp(port_hud_area(a)->name, name) == 0) {
            return a;
        }
    }
    return -1;
}

/* The HUD area's width as a fraction of a picture of that shape: 1 for the edges or an area as wide as the picture
   or wider, 3/4 for 4:3 in 16:9 */
static inline double port_shape_hud_fraction(PortShape picture, int area) {
    const PortHudArea *a = port_hud_area(area);

    if (a == NULL || a->shape.across == 0) {
        return 1.0;
    }
    double fraction = ((double)a->shape.across * picture.down) / ((double)a->shape.down * picture.across);
    return fraction < 1.0 ? fraction : 1.0;
}

/* ---- The menus' (port_options.widescreen_menus, STA's) -------------------------------------------------------------
   Where the game's menus lay out in a wide picture: their parts spread over it (the stats against the left edge, the
   lists against the right, port_menu_place), or all in the 4:3 middle. */
enum {
    PORT_MENUS_SPREAD,  /* "spread" */
    PORT_MENUS_CENTRED, /* the 4:3 middle ("centred"), the PS2's layout */
    PORT_MENUS_COUNT
};

typedef struct {
    const char *name;  /* settings.json's "widescreen_menus" */
    const char *label; /* the player menu's */
} PortMenusChoice;

static inline const PortMenusChoice *port_menus_choice(int menus) {
    static const PortMenusChoice choices[PORT_MENUS_COUNT] = {
        {"spread", "Spread Out"},     /* PORT_MENUS_SPREAD (in the enum's order) */
        {"centred", "4:3 (Centred)"}, /* PORT_MENUS_CENTRED */
    };
    return menus >= 0 && menus < PORT_MENUS_COUNT ? &choices[menus] : NULL;
}

/* The choice named name, or -1 for none */
static inline int port_menus_from_name(const char *name) {
    for (int m = 0; name != NULL && m < PORT_MENUS_COUNT; m++) {
        if (strcmp(port_menus_choice(m)->name, name) == 0) {
            return m;
        }
    }
    return -1;
}

/* ---- The game's marks (Holyland's PORT_GS_REG_WIDESCREEN) ---------------------------------------------------------
   With widescreen on, the game's patches say what 2D follows with an A+D write to PORT_GS_REG_WIDESCREEN, a GS
   register address the GS does not have (the renderers ignore it; with widescreen off it is never sent), in its
   packet chain where it draws (Hud_DrawMain, work/src/game/ui/hud_draw.c). The squeeze
   (port/include/port/gs_squeeze.h) places what follows by it: */
#define PORT_GS_REG_WIDESCREEN 0x7E
#define PORT_WIDESCREEN_2D 1        /* 2D at 4:3, squeezed into the middle of the picture (as unmarked) */
#define PORT_WIDESCREEN_HUD_SIDES 4 /* (STA's) the HUD: each piece against the HUD area's edge on its own side of the
                                       frame's middle (STA draws its gauges and its stance figure in one batch;
                                       Holyland marks each side, _HUD_LEFT 2 and _HUD_RIGHT 3) */
/* (STA's) a menu's part, with the menus spread (the game's Ui_SetSection). Unlike the 2D's, its art is not cut at the
   4:3 frame's edge: it goes on as far as it is drawn, to the picture's edge. */
#define PORT_WIDESCREEN_MENU_CENTRE 5     /* in the middle */
#define PORT_WIDESCREEN_MENU_LEFT 6       /* against the menus' area's left edge */
#define PORT_WIDESCREEN_MENU_RIGHT 7      /* against its right edge */
#define PORT_WIDESCREEN_MENU_LEFT_EDGE 8  /* against the picture's own left edge: the vines, whose ends are off it */
#define PORT_WIDESCREEN_MENU_RIGHT_EDGE 9 /* against its right edge */

/* Where a menu's part is squeezed about: -1 the frame's left edge, 0 its middle, 1 its right edge; and how far it is
   moved to the right after, in 12.4 (*moved). The menus' area is at most 21:9 wide, centred (the HUD's area of that
   name): on a wider picture the parts would be too far apart to read together. 0 (*side, *moved kept) for a mark that
   is no menu part's. */
static inline int port_menu_place(PortShape picture, int mark, int *side, int *moved) {
    int inset = (int)(0x1400 * (1.0 - port_shape_hud_fraction(picture, PORT_HUD_21_9)) + 0.5);

    if (mark < PORT_WIDESCREEN_MENU_CENTRE || mark > PORT_WIDESCREEN_MENU_RIGHT_EDGE) {
        return 0;
    }
    *side = mark == PORT_WIDESCREEN_MENU_CENTRE                                          ? 0
            : mark == PORT_WIDESCREEN_MENU_LEFT || mark == PORT_WIDESCREEN_MENU_LEFT_EDGE ? -1
                                                                                          : 1;
    *moved = mark == PORT_WIDESCREEN_MENU_LEFT ? inset : mark == PORT_WIDESCREEN_MENU_RIGHT ? -inset : 0;
    return 1;
}

/* ---- The shape in use (port/platform/widescreen.c) ------------------------------------------------------------- */
/* (the window's thread) The window's size in pixels, as it shows the picture: Fill follows it */
void port_widescreen_window_size(int width, int height);
/* (any thread) The picture's shape now: port_options.widescreen's, Fill's the window's */
PortShape port_picture_shape(void);
/* (the game's thread) 1 when the picture is wider than 4:3 */
int port_widescreen(void);
/* (the game's thread) A 4:3 width's in the picture's: the projection's across (0.75 at 16:9, 1 when off) */
float port_widescreen_squeeze(void);
/* (the game's thread) How far the HUD area's edges are in from the picture's, in the frame's 12.4 units as the
   squeezed 2D is laid out (0 for the screen edges; 16:9's 4:3 middle: 0x500): port_options.widescreen_hud's */
int port_widescreen_hud_inset(void);
/* (the game's thread) 1 when the game's menus are spread over a wide picture (port_options.widescreen_menus) */
int port_widescreen_menus_spread(void);
/* (the game's, ui_draw.c) What the menus draw next is this part's, a PORT_WIDESCREEN_MENU_* or _2D: nothing unless this
   picture's menu is spread (Ui_BeginSections, Menu_Draw; Ui_SectionsOn) */
void Ui_BeginSections(int on);
int Ui_SectionsOn(void);
void Ui_SetSection(int section);
int Ui_GetSection(void);

#ifdef __cplusplus
}
#endif

#endif
