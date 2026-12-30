/* port/platform/auto_scale.c: the scale for the usual screens, its limits, and a window dragged larger changing it once */
#include <stdio.h>

#include "port/auto_scale.h"

static int failures;

static void expect(const char *what, PortScale got, int across, int down) {
    if (got.across != across || got.down != down) {
        fprintf(stderr, "auto_scale_test: %s: %d x %d, not %d x %d\n", what, got.across, got.down, across, down);
        failures++;
    }
}

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "auto_scale_test: %s\n", what);
        failures++;
    }
}

static void screens(void) {
    const PortShape wide = port_shape_of(PORT_SHAPE_16_9, 0, 0), old = port_shape_of(PORT_SHAPE_4_3, 0, 0);

    expect("1920x1080", port_auto_scale(wide, 1920, 1080, 6, 6), 3, 2);
    expect("2560x1440", port_auto_scale(wide, 2560, 1440, 6, 6), 4, 3);
    expect("3840x2160 (as 5x chosen by hand)", port_auto_scale(wide, 3840, 2160, 6, 6), 5, 5);
    expect("1280x720 (not 3 across)", port_auto_scale(wide, 1280, 720, 6, 6), 2, 2);
    expect("4:3 at 1440 lines", port_auto_scale(old, 1920, 1440, 6, 6), 3, 3);
    expect("an integrated GPU at 2160 lines", port_auto_scale(wide, 3840, 2160, 2, 6), 3, 2);
    expect("a software renderer", port_auto_scale(old, 1920, 1440, 1, 6), 1, 1);
    expect("a tiny window", port_auto_scale(wide, 160, 90, 6, 6), 1, 1);
    expect("past the most", port_auto_scale(wide, 15360, 8640, 6, 6), 6, 6);
}

static void dragged(void) {
    PortAutoScale state = {0};
    PortScale drawn = {1, 1};
    const PortScale two = {2, 2}, three = {3, 3};
    int changes = 0;

    check(port_auto_scale_changes(&state, drawn, two), "the first choice not taken at once");
    drawn = two;
    check(!port_auto_scale_changes(&state, drawn, two), "a change to the scale it draws at");
    for (int i = 0; i < 100; i++) { /* back and forth faster than it settles */
        changes += port_auto_scale_changes(&state, drawn, i / 5 % 2 ? three : two);
    }
    check(changes == 0, "changed while the window was dragged");
    for (int i = 0; i < 3 * PORT_AUTO_SCALE_SETTLE_VBLANKS && !changes; i++) {
        changes = port_auto_scale_changes(&state, drawn, three);
        check(!changes || i + 1 >= PORT_AUTO_SCALE_SETTLE_VBLANKS - 5, "changed too soon");
    }
    check(changes == 1, "never changed once let go");
}

int main(void) {
    screens();
    dragged();
    if (failures == 0) {
        printf("auto_scale_test: ok\n");
    }
    return failures != 0;
}
