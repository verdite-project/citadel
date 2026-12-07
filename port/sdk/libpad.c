/* libpad for the PC port (sdk/libpad.h): one DualShock 2 in port 0, connected, in analog mode and stable,
   reporting what port/platform/input.c says is held at each vblank. */
#include <string.h>

#include "port/host.h"
#include "port/input.h"
#include "port/platform.h"
#include "sdk/libpad.h"

#define PAD_STATE_STABLE 6
#define PAD_REQ_COMPLETE 0

static unsigned char held[32];

/* the next read's report: a DualShock 2 in analog mode (0x73), buttons active low, then the right stick
   and the left */
static void pad_report(unsigned char *data, PortPadState state) {
    uint16_t released = (uint16_t)~state.buttons;

    memset(data, 0, 32);
    data[1] = 0x73;
    data[2] = (unsigned char)released;
    data[3] = (unsigned char)(released >> 8);
    data[4] = state.rx;
    data[5] = state.ry;
    data[6] = state.lx;
    data[7] = state.ly;
}

void port_pad_poll(long long vblank) {
    pad_report(held, port_input_state(vblank));
}

int scePadInit(int mode) {
    (void)mode;
    port_pad_poll(0);
    return 1;
}

int scePadPortOpen(int port, int slot, void *addr) {
    (void)slot;
    (void)addr;
    return port == 0 ? 1 : 0;
}

int scePadGetState(int port, int slot) {
    (void)slot;
    return port == 0 ? PAD_STATE_STABLE : 0;
}

int scePadGetReqState(int port, int slot) {
    (void)port;
    (void)slot;
    return PAD_REQ_COMPLETE;
}

int scePadRead(int port, int slot, void *rdata) {
    (void)slot;
    if (port != 0) {
        return 0;
    }
    memcpy(rdata, held, sizeof(held));
    return (int)sizeof(held);
}

/* InfoMode: the current ID (term 1) is a DualShock's 7; the ID table (term 4) has the digital and analog
   modes; the extended ID (term 2) says DualShock 2 */
int scePadInfoMode(int port, int slot, int term, int offs) {
    (void)port;
    (void)slot;
    switch (term) {
    case 1: /* InfoModeCurID */
        return 7;
    case 2: /* InfoModeCurExID */
        return 7;
    case 3: /* InfoModeCurExOffs */
        return 1;
    case 4: /* InfoModeIdTable */
        if (offs == -1) {
            return 2;
        }
        return offs == 0 ? 4 : 7;
    }
    return 0;
}

int scePadSetMainMode(int port, int slot, int offs, int lock) {
    (void)port;
    (void)slot;
    (void)offs;
    (void)lock;
    return 1;
}

/* InfoAct: two actuators (the small motor and the large) */
int scePadInfoAct(int port, int slot, int actno, int term) {
    (void)port;
    (void)slot;
    (void)term;
    return actno == -1 ? 2 : 0;
}

int scePadSetActAlign(int port, int slot, char *data) {
    (void)port;
    (void)slot;
    (void)data;
    return 1;
}

int scePadSetActDirect(int port, int slot, unsigned char *data) {
    (void)port;
    (void)slot;
    (void)data;
    return 1;
}

int scePadInfoPressMode(int port, int slot) {
    (void)port;
    (void)slot;
    return 1;
}

int scePadEnterPressMode(int port, int slot) {
    (void)port;
    (void)slot;
    return 1;
}

int scePadExitPressMode(int port, int slot) {
    (void)port;
    (void)slot;
    return 1;
}
