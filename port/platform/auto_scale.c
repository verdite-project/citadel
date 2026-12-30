/* The automatic resolution (port/include/port/auto_scale.h) */
#include "port/auto_scale.h"

#define PICTURE_WIDTH 640 /* the GS picture's, whatever shape it is shown at */
#define PICTURE_HEIGHT 448

static int within(int value, int least, int most) {
    return value > most ? most : value < least ? least : value;
}

PortScale port_auto_scale(PortShape shape, int shown_w, int shown_h, int most_down, int most_across) {
    PortScale scale;

    scale.down = within((shown_h + PICTURE_HEIGHT / 2) / PICTURE_HEIGHT, 1, most_down);
    scale.across = within((shown_w + PICTURE_WIDTH - 1) / PICTURE_WIDTH, scale.down,
                          port_shape_scale_x(shape, scale.down));
    scale.across = within(scale.across, 1, most_across);
    return scale;
}

static int same(PortScale a, PortScale b) {
    return a.across == b.across && a.down == b.down;
}

int port_auto_scale_changes(PortAutoScale *state, PortScale drawn, PortScale wanted) {
    state->vblanks = same(state->wanted, wanted) ? state->vblanks + 1 : 1;
    state->wanted = wanted;
    if (same(drawn, wanted)) {
        state->chosen_before = 1;
        state->vblanks = 0;
        return 0;
    }
    if (state->chosen_before && state->vblanks < PORT_AUTO_SCALE_SETTLE_VBLANKS) {
        return 0;
    }
    state->chosen_before = 1;
    state->vblanks = 0;
    return 1;
}
