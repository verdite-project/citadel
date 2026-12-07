/* --press's script (port/platform/input.c): what it takes and what it refuses, and the pad it gives. */
#include <stdio.h>

#include "port/input.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

/* no window here: the host gives nothing */
PortPadState port_input_host_state(void) {
    PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};
    return none;
}

int main(void) {
    CHECK(port_input_script_add("100:circle"));
    CHECK(port_input_script_add("200:up+cross:30"));
    CHECK(port_input_script_add("205:start"));
    CHECK(!port_input_script_add(""));
    CHECK(!port_input_script_add("circle"));
    CHECK(!port_input_script_add("100"));
    CHECK(!port_input_script_add("100:"));
    CHECK(!port_input_script_add("100:circl"));
    CHECK(!port_input_script_add("100:circle+"));
    CHECK(!port_input_script_add("100:circle:0"));
    CHECK(!port_input_script_add("100:circle:5x"));
    CHECK(!port_input_script_add("-5:circle"));
    CHECK(!port_input_script_add("1x:circle"));

    CHECK(port_input_state(99).buttons == 0);
    CHECK(port_input_state(100).buttons == PAD_CIRCLE);
    CHECK(port_input_state(105).buttons == PAD_CIRCLE);
    CHECK(port_input_state(106).buttons == 0);
    CHECK(port_input_state(200).buttons == (PAD_UP | PAD_CROSS));
    CHECK(port_input_state(205).buttons == (PAD_UP | PAD_CROSS | PAD_START));
    CHECK(port_input_state(229).buttons == (PAD_UP | PAD_CROSS));
    CHECK(port_input_state(230).buttons == 0);
    CHECK(port_input_state(100).lx == 0x80 && port_input_state(100).ry == 0x80);

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("input: ok");
    return 0;
}
