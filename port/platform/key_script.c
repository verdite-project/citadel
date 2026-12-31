/* --key's script (port/include/port/key_script.h) */
#include "port/key_script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/controls.h"

#define MAX_KEYS 1024
#define DEFAULT_HOLD_VBLANKS 6

static struct {
    long long from_vblank, hold_vblanks;
    int binding;
} keys[MAX_KEYS];
static int key_count;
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
    if (!port_key_script_input(name, &binding)) {
        return 0;
    }
    keys[key_count].from_vblank = from;
    keys[key_count].hold_vblanks = hold;
    keys[key_count].binding = binding;
    key_count++;
    return 1;
}

int port_key_script_any(void) {
    return key_count > 0;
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
    return device;
}
