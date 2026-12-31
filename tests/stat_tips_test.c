/* port/platform/stat_tips.c: when a tooltip shows and goes, where it is placed, and how its text is broken. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "port/menu_mouse.h"
#include "port/stat_tips.h"
#include "port/widescreen.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define SCREEN 9
#define REST 7 /* the pictures before a tooltip */

static const float stamina[4] = {17, 112, 143, 151}, vitality[4] = {17, 151, 143, 190}, slash[4] = {143, 130, 269, 169};

static int across = 4, down = 3, section = PORT_WIDESCREEN_2D;
static float slid; /* how far the menu is from its place */
static int row;    /* the attribute's row is an entry too (the Soul Pot's), 2: a button is on it */

static int picture(PortStatTipShown *tip) {
    float moved_slash[4] = {slash[0] + slid, slash[1], slash[2] + slid, slash[3]};

    port_menu_mouse_draw_begin(across, down);
    port_stat_tips_draw_begin(across, down);
    port_stat_tips_area(STAT_TIP_STAMINA, section, stamina);
    port_stat_tips_area(STAT_TIP_VITALITY, section, vitality);
    port_stat_tips_area(STAT_TIP_SLASH, section, moved_slash);
    if (row == 1) {
        port_menu_mouse_entry(MENU_MOUSE_POINTS, 0, section, stamina, 1);
    } else if (row == 2) {
        port_menu_mouse_button(0x2000u, 0, section, stamina);
    }
    port_menu_mouse_draw_end();
    return port_stat_tips_show(tip);
}

/* a game frame: the menu reads its input, then draws */
static int frame(PortStatTipShown *tip, int settled, int dialog, int keys) {
    port_menu_mouse_frame(SCREEN, settled, 1, keys);
    port_stat_tips_read(SCREEN, settled, dialog, keys);
    return picture(tip);
}

static int frames(PortStatTipShown *tip, int count) {
    int shows = 0;

    for (int i = 0; i < count; i++) {
        shows = frame(tip, 1, 0, 0);
    }
    return shows;
}

static void fresh(void) {
    PortStatTipShown tip;

    across = 4;
    down = 3;
    section = PORT_WIDESCREEN_2D;
    slid = 0;
    row = 0;
    port_menu_mouse_away();
    port_menu_mouse_enable(1);
    port_stat_tips_enable(0);
    port_stat_tips_enable(1);
    frames(&tip, 2);
}

static void test_dwell(void) {
    PortStatTipShown tip;
    float last = 0.0f;

    fresh();
    CHECK(!frames(&tip, 20)); /* (the pointer is away) */
    port_menu_mouse_moved(50, 130);
    CHECK(!frames(&tip, REST));
    for (int i = 0; i < 5; i++) { /* it fades in */
        CHECK(frames(&tip, 1) && tip.stat == STAT_TIP_STAMINA && tip.alpha > last);
        last = tip.alpha;
    }
    CHECK(tip.alpha == 1.0f);
    port_menu_mouse_moved(60, 170); /* the next one at once */
    CHECK(frames(&tip, 1) && tip.stat == STAT_TIP_VITALITY && tip.alpha == 1.0f);
    port_menu_mouse_moved(400, 170); /* off them: it fades */
    CHECK(frames(&tip, 1) && tip.stat == STAT_TIP_VITALITY && tip.alpha < 1.0f);
    CHECK(!frames(&tip, 4));
    /* passing over them shows none */
    port_menu_mouse_moved(60, 170);
    CHECK(!frames(&tip, REST - 1));
    port_menu_mouse_moved(60, 130);
    CHECK(!frames(&tip, REST));
    CHECK(frames(&tip, 1));
}

static void test_goes(void) {
    PortStatTipShown tip;

    fresh();
    port_menu_mouse_moved(200, 150);
    CHECK(frames(&tip, 20) && tip.stat == STAT_TIP_SLASH);
    frame(&tip, 1, 0, 1); /* a key: until the pointer moves */
    CHECK(!frames(&tip, 20));
    port_menu_mouse_moved(201, 150);
    CHECK(frames(&tip, 20));
    for (int i = 0; i < 5; i++) { /* a message box */
        frame(&tip, 1, 1, 0);
    }
    CHECK(!frame(&tip, 1, 1, 0));
    CHECK(frames(&tip, 20));
    for (int i = 0; i < 5; i++) { /* the menu opens or closes */
        frame(&tip, 0, 0, 0);
    }
    CHECK(!frame(&tip, 0, 0, 0));
    CHECK(frames(&tip, 20));
    for (int i = 0; i < 8; i++) { /* it slides under the pointer */
        slid += 2.0f;
        frames(&tip, 1);
    }
    CHECK(!frames(&tip, 1));
    CHECK(frames(&tip, 20));
    port_stat_tips_read(SCREEN + 1, 1, 0, 0); /* another menu */
    CHECK(!picture(&tip));
    CHECK(frames(&tip, 20));
    port_menu_mouse_away();
    CHECK(!frames(&tip, 5));
    port_menu_mouse_moved(200, 150);
    CHECK(frames(&tip, 20));
    port_stat_tips_enable(0);
    CHECK(!picture(&tip));
    CHECK(!frames(&tip, 20));
}

/* the entries and buttons go first; the rows points are given to are stats all the same; no area is an entry */
static void test_targets(void) {
    PortStatTipShown tip;
    int confirm;

    fresh();
    port_menu_mouse_moved(50, 130);
    row = 2;
    CHECK(!frames(&tip, 20));
    row = 1;
    CHECK(frames(&tip, 20));
    fresh();
    port_menu_mouse_left(1, 50, 130);
    CHECK(port_menu_mouse_frame(SCREEN, 1, 1, 0) == 0);
    port_menu_mouse_left(0, 50, 130);
    CHECK(port_menu_mouse_frame(SCREEN, 1, 1, 0) == 0);
    for (int group = 0; group < MENU_MOUSE_GROUPS; group++) {
        CHECK(port_menu_mouse_pick(group, 5, &confirm) == -1 && !confirm);
    }
}

static void place_all(float width, float height) {
    static const float at[3][2] = {{50, 130}, {50, 170}, {200, 150}};
    static const float *const areas[3] = {stamina, vitality, slash};
    PortStatTipShown tip;

    for (int i = 0; i < 3; i++) {
        float left, top, x0, x1, own0, own1, x;

        x = port_menu_mouse_picture_x(across, down, section, at[i][0]);
        port_menu_mouse_moved(x, at[i][1]);
        CHECK(frames(&tip, 20) && tip.section == section);
        port_stat_tips_place(width, height, &left, &top);
        x0 = port_menu_mouse_picture_x(across, down, section, left);
        x1 = port_menu_mouse_picture_x(across, down, section, left + width);
        own0 = port_menu_mouse_picture_x(across, down, section, areas[i][0]);
        own1 = port_menu_mouse_picture_x(across, down, section, areas[i][2]);
        CHECK(x0 >= 7.9f && x1 <= 632.1f && top >= 7.9f && top + height <= 440.1f);
        CHECK(x0 >= own1 || x1 <= own0 || top >= areas[i][3] || top + height <= areas[i][1]); /* never on its stat */
        if (x1 - x0 < 300) { /* the room past the other stats is taken: none is hidden */
            CHECK(x0 >= port_menu_mouse_picture_x(across, down, section, slash[2]) ||
                  x1 <= port_menu_mouse_picture_x(across, down, section, stamina[0]));
        }
    }
}

static void test_place(void) {
    static const int shapes[4][2] = {{4, 3}, {16, 9}, {21, 9}, {32, 9}};

    for (int i = 0; i < 4; i++) {
        for (int left = 0; left < 2; left++) {
            fresh();
            across = shapes[i][0];
            down = shapes[i][1];
            section = left ? PORT_WIDESCREEN_MENU_LEFT : PORT_WIDESCREEN_2D;
            place_all(280, 90);
            place_all(280, 300);
            place_all(480, 90); /* (as wide as the 4:3 picture's sides have no room for: under or over it) */
        }
    }
}

static float ten_each(const uint16_t *line) {
    int count = 0;

    while (line[count] != 0 && line[count] != '\n') {
        count++;
    }
    return 10.0f * (float)count;
}

static int wraps(const char *utf8, float room, const char *wanted, int lines, float widest) {
    uint16_t text[64], want[64], out[64];
    float width;
    int count, i = 0;

    port_stat_tips_wide(text, 64, utf8);
    port_stat_tips_wide(want, 64, wanted);
    count = port_stat_tips_wrap(out, 64, text, room, ten_each, &width);
    while (want[i] != 0 && out[i] == want[i]) {
        i++;
    }
    return out[i] == want[i] && count == lines && width == widest;
}

static void test_wrap(void) {
    uint16_t text[16], out[8];
    float width;

    CHECK(wraps("one two three", 1000, "one two three", 1, 130));
    CHECK(wraps("one two three", 70, "one two\nthree", 2, 70));
    CHECK(wraps("one two three", 69, "one\ntwo\nthree", 3, 50));
    CHECK(wraps("a toolongword b", 50, "a\ntoolongword\nb", 3, 110)); /* (a word is not broken) */
    CHECK(wraps("one\ntwo three", 90, "one\ntwo three", 2, 90));
    CHECK(wraps("", 50, "", 1, 0));
    /* Japanese: anywhere, but a stop does not begin a line, and a number stays whole */
    CHECK(wraps("身地甲閃", 20, "身地\n甲閃", 2, 20));
    CHECK(wraps("身地。甲", 20, "身\n地。\n甲", 3, 20));
    CHECK(wraps("身地HP+4", 40, "身地\nHP+4", 2, 40));
    CHECK(port_stat_tips_wide(text, 16, "+2身") == 3 && text[0] == '+' && text[2] == 0x8EAB && text[3] == 0);
    CHECK(port_stat_tips_wide(out, 3, "abcdef") == 2 && out[2] == 0);
    /* no more than there is room for in `out` */
    port_stat_tips_wide(text, 16, "one two three");
    port_stat_tips_wrap(out, 8, text, 1000, ten_each, &width);
    CHECK(out[0] == 'o' && out[7] == 0 && width <= 70);
}

int main(void) {
    test_dwell();
    test_goes();
    test_targets();
    test_place();
    test_wrap();
    return failures != 0;
}
