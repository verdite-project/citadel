/* libpad for the PC port (sdk/libpad.h): one DualShock 2 in port 0, connected, in analog mode and stable,
   reporting what port/platform/input.c says is held at each vblank, with each button's pressure once the game
   asks for it, and its two motors on the player's controller. */
#include <string.h>

#include "port/controls.h"
#include "port/host.h"
#include "port/input.h"
#include "port/key_hints.h"
#include "port/key_script.h"
#include "port/menu_mouse.h"
#include "port/platform.h"
#include "port/play_controls.h"
#include "port/savestate.h"
#include "port/stat_tips.h"
#include "sdk/libpad.h"

#define PAD_STATE_STABLE 6
#define PAD_REQ_COMPLETE 0

static unsigned char held[PORT_PAD_REPORT_BYTES];
static PortPadMode pad_mode = PORT_PAD_ANALOG; /* pressure once the game enters it */
static unsigned char act_align[PORT_PAD_ACT_BYTES] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

void port_pad_poll(long long vblank) {
    port_key_script_at(vblank);
    if (port_key_script_any() && !port_input_scripted()) { /* (--key's inputs are the player's: the hints name them) */
        port_key_hints_live();
        if (port_key_script_device() != 0) {
            port_key_hints_used(port_key_script_device() == 1 ? KEY_HINTS_KEYS : KEY_HINTS_XBOX);
        }
        port_key_script_mouse(port_play_in_menus());
    }
    port_menu_mouse_enable(port_controls()->menu_mouse && !port_input_scripted());
    port_stat_tips_enable(port_controls()->stat_tips && port_controls()->menu_mouse && !port_input_scripted());
    port_pad_report(port_input_state(vblank), pad_mode, held);
    port_play_capture(); /* (the play actions with the pad: port/include/port/play_controls.h) */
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
    port_play_latch(); /* (the game's frame of the play actions, read as the pad is) */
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

/* which motor each byte of scePadSetActDirect is for: none until the game says */
int scePadSetActAlign(int port, int slot, char *data) {
    (void)slot;
    if (port != 0) {
        return 0;
    }
    memcpy(act_align, data, sizeof(act_align));
    return 1;
}

/* the motors, at each of the game's frames (a scripted run's stay still: nobody holds the controller) */
int scePadSetActDirect(int port, int slot, unsigned char *data) {
    (void)slot;
    if (port != 0) {
        return 0;
    }
    if (!port_input_scripted()) {
        port_input_host_rumble(port_pad_motors(act_align, data));
    }
    return 1;
}

int scePadInfoPressMode(int port, int slot) {
    (void)port;
    (void)slot;
    return 1;
}

int scePadEnterPressMode(int port, int slot) {
    (void)slot;
    if (port != 0) {
        return 0;
    }
    pad_mode = PORT_PAD_PRESSURE;
    return 1;
}

int scePadExitPressMode(int port, int slot) {
    (void)slot;
    if (port != 0) {
        return 0;
    }
    pad_mode = PORT_PAD_ANALOG;
    return 1;
}

/* (a save state) the report the game last read, the pad's mode and which motor is which */
void port_pad_state(PortStateIo *io) {
    PORT_STATE(io, held);
    PORT_STATE(io, pad_mode);
    PORT_STATE(io, act_align);
}
