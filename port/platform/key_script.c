/* --key's script (port/include/port/key_script.h) */
#include "port/key_script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/controls.h"
#include "port/menu_mouse.h"

#define MAX_KEYS 1024
#define DEFAULT_HOLD_VBLANKS 6

static struct {
    long long from_vblank, hold_vblanks;
    int binding;
} keys[MAX_KEYS];
static int key_count;
/* the pointer's moves and the wheel's turns */
static struct {
    long long vblank;
    float x, y;
    int notches; /* 0: a move */
} mouse_acts[MAX_KEYS];
static int mouse_act_count;
static long long now_vblank = -1;

/* a key's name, or an input's as settings.json has it with '.' for ':' */
int port_key_script_input(const char *name, int *binding) {
    static const char *const kinds[] = {"mouse.", "pad.", "trigger.", "joy.", "stick."};
    char text[64];

    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        if (strncmp(name, kinds[i], strlen(kinds[i])) == 0) {
            snprintf(text, sizeof(text), "%s", name);
            text[strlen(kinds[i]) - 1] = ':';
            return port_controls_binding_parse(text, binding);
        }
    }
    snprintf(text, sizeof(text), "key:%s", name);
    return port_controls_binding_parse(text, binding);
}

/* "move X Y", "wheel up [N]" or "wheel down [N]" */
static int add_mouse_act(long long vblank, const char *text) {
    char way[8] = "";
    float x = 0.0f, y = 0.0f;
    int notches = 1, end = 0;

    if (sscanf(text, "move %f %f%n", &x, &y, &end) == 2 && text[end] == '\0') {
        notches = 0;
    } else if (sscanf(text, "wheel %7s %d", way, &notches) < 1 || notches < 1 ||
               (strcmp(way, "up") != 0 && strcmp(way, "down") != 0)) {
        return 0;
    }
    if (mouse_act_count >= MAX_KEYS) {
        return 0;
    }
    mouse_acts[mouse_act_count].vblank = vblank;
    mouse_acts[mouse_act_count].x = x;
    mouse_acts[mouse_act_count].y = y;
    mouse_acts[mouse_act_count].notches = strcmp(way, "up") == 0 ? -notches : notches;
    mouse_act_count++;
    return 1;
}

int port_key_script_add(const char *spec) {
    char name[48];
    char *end;
    long long from = strtoll(spec, &end, 10), hold = DEFAULT_HOLD_VBLANKS;
    size_t length;
    int binding;

    if (key_count >= MAX_KEYS || *spec < '0' || *spec > '9' || *end != ':') {
        return 0;
    }
    spec = end + 1;
    if (add_mouse_act(from, spec)) {
        return 1;
    }
    length = strcspn(spec, ":");
    if (length == 0 || length >= sizeof(name)) {
        return 0;
    }
    memcpy(name, spec, length);
    name[length] = '\0';
    if (spec[length] == ':') {
        hold = strtoll(spec + length + 1, &end, 10);
        if (hold <= 0 || *end != '\0') {
            return 0;
        }
    }
    if (!port_key_script_input(strcmp(name, "click") == 0 ? "mouse.left" : name, &binding)) {
        return 0;
    }
    keys[key_count].from_vblank = from;
    keys[key_count].hold_vblanks = hold;
    keys[key_count].binding = binding;
    key_count++;
    return 1;
}

int port_key_script_any(void) {
    return key_count + mouse_act_count > 0;
}

void port_key_script_at(long long vblank) {
    now_vblank = vblank;
}

int port_key_script_down(int binding) {
    for (int i = 0; i < key_count; i++) {
        if (keys[i].binding == binding && now_vblank >= keys[i].from_vblank &&
            now_vblank - keys[i].from_vblank < keys[i].hold_vblanks) {
            return 1;
        }
    }
    return 0;
}

int port_key_script_device(void) {
    int device = 0;

    for (int i = 0; i < key_count; i++) {
        if (keys[i].from_vblank == now_vblank) {
            int kind = BINDING_KIND(keys[i].binding);

            device = kind == BINDING_KEY || kind == BINDING_MOUSE ? 1 : 2;
        }
    }
    for (int i = 0; i < mouse_act_count; i++) {
        if (mouse_acts[i].vblank == now_vblank) {
            device = 1;
        }
    }
    return device;
}

void port_key_script_mouse(int in_menus) {
    static float x = -1.0f, y = -1.0f;
    static int left;
    int down;

    for (int i = 0; i < mouse_act_count; i++) {
        if (mouse_acts[i].vblank != now_vblank) {
            continue;
        }
        if (mouse_acts[i].notches != 0) {
            port_menu_mouse_turned(mouse_acts[i].notches, (uint64_t)now_vblank * 1000 / 60 + 1, in_menus);
        } else {
            x = mouse_acts[i].x;
            y = mouse_acts[i].y;
            port_menu_mouse_moved(x, y);
        }
    }
    down = port_key_script_down(BINDING_MOUSE | 1);
    if (down != left) {
        left = down;
        port_menu_mouse_left(down, x, y);
    }
}
