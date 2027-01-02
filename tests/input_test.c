/* --press's script (port/platform/input.c): what it takes and what it refuses, the pad it gives, and the report
   scePadRead gives for a pad (analog, and with each button's pressure), and the motors libpad's bytes ask for. */
#include <stdio.h>
#include <string.h>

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

static void test_report(void) {
    PortPadState state = {.buttons = PAD_UP | PAD_CIRCLE | PAD_R2, .rx = 0x10, .ry = 0x20, .lx = 0x30, .ly = 0x40};
    unsigned char report[PORT_PAD_REPORT_BYTES];

    memset(report, 0xAA, sizeof(report));
    port_pad_report(state, PORT_PAD_ANALOG, report);
    CHECK(report[0] == 0 && report[1] == 0x73);
    CHECK(report[2] == (unsigned char)~PAD_UP && report[3] == (unsigned char)(~(PAD_CIRCLE | PAD_R2) >> 8));
    CHECK(report[4] == 0x10 && report[5] == 0x20 && report[6] == 0x30 && report[7] == 0x40);
    for (int i = 8; i < PORT_PAD_REPORT_BYTES; i++) {
        CHECK(report[i] == 0);
    }

    memset(report, 0xAA, sizeof(report));
    port_pad_report(state, PORT_PAD_PRESSURE, report);
    CHECK(report[1] == 0x79);
    CHECK(report[4] == 0x10 && report[7] == 0x40);
    /* right left up down triangle circle cross square l1 r1 l2 r2 */
    CHECK(report[8] == 0 && report[9] == 0 && report[10] == 0xFF && report[11] == 0);
    CHECK(report[12] == 0 && report[13] == 0xFF && report[14] == 0 && report[15] == 0);
    CHECK(report[16] == 0 && report[17] == 0 && report[18] == 0 && report[19] == 0xFF);
    for (int i = 20; i < PORT_PAD_REPORT_BYTES; i++) {
        CHECK(report[i] == 0);
    }
}

/* libpad's motor bytes: as the game aligns them, before it has, and the other way around */
static void test_motors(void) {
    static const unsigned char game[PORT_PAD_ACT_BYTES] = {0, 1, 0xFF, 0xFF, 0xFF, 0xFF};
    static const unsigned char none[PORT_PAD_ACT_BYTES] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    static const unsigned char turned[PORT_PAD_ACT_BYTES] = {1, 0, 0xFF, 0xFF, 0xFF, 0xFF};
    static const unsigned char act[PORT_PAD_ACT_BYTES] = {5, 200, 9, 9, 9, 9};
    static const unsigned char still[PORT_PAD_ACT_BYTES] = {0};
    PortPadMotors motors = port_pad_motors(game, act);

    CHECK(motors.strong == 200 && motors.weak == 0xFF); /* (the weak one has no speeds: 5 is running) */
    motors = port_pad_motors(game, still);
    CHECK(motors.strong == 0 && motors.weak == 0);
    motors = port_pad_motors(none, act);
    CHECK(motors.strong == 0 && motors.weak == 0);
    motors = port_pad_motors(turned, act);
    CHECK(motors.strong == 5 && motors.weak == 0xFF);
}

int main(void) {
    test_report();
    test_motors();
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

    /* the sticks: pushed while held, with buttons; centred again after */
    CHECK(port_input_script_add("300:lup+rright+square:10"));
    CHECK(port_input_script_add("305:lleft"));
    CHECK(!port_input_script_add("300:lupp"));
    CHECK(port_input_state(300).ly == 0x00 && port_input_state(300).rx == 0xFF);
    CHECK(port_input_state(300).lx == 0x80 && port_input_state(300).ry == 0x80);
    CHECK(port_input_state(300).buttons == PAD_SQUARE);
    CHECK(port_input_state(305).lx == 0x00 && port_input_state(305).ly == 0x00);
    CHECK(port_input_state(311).lx == 0x80 && port_input_state(311).ly == 0x80 && port_input_state(311).buttons == 0);

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("input: ok");
    return 0;
}
