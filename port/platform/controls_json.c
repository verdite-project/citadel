/* settings.json's "controls" (port/include/port/controls.h): no state. */
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "port/controls.h"
#include "port/mouse_look.h"
#include "port/play_controls.h"

#define BINDING_TEXT 64

/* The DualShock 2's buttons and sticks were bound by name until 2026-12-30. Two were all the menus' and are the menus'
   own actions now; the rest are left out (the play actions give them: play_controls.h). */
static const struct {
    const char *old, *id;
} renamed[] = {{"triangle", "item_guide"}, {"square", "item_data"}};
static const char *const retired[] = {
    "up", "down", "left", "right", "cross", "circle", "l1", "r1", "l2", "r2", "l3", "r3", "start", "select",
    "left_stick_up", "left_stick_down", "left_stick_left", "left_stick_right",
    "right_stick_up", "right_stick_down", "right_stick_left", "right_stick_right",
};

/* the action an entry of `table` is for (-1: none), *skip set when it is an old name left out */
static int entry_action(const cJSON *table, const char *name, int *skip) {
    *skip = 0;
    if (name == NULL) {
        return -1;
    }
    for (size_t i = 0; i < sizeof(renamed) / sizeof(renamed[0]); i++) {
        if (strcmp(name, renamed[i].old) == 0) {
            *skip = cJSON_GetObjectItemCaseSensitive(table, renamed[i].id) != NULL; /* (the new name's wins) */
            return port_controls_action_from_id(renamed[i].id);
        }
    }
    for (size_t i = 0; i < sizeof(retired) / sizeof(retired[0]); i++) {
        *skip |= strcmp(name, retired[i]) == 0;
    }
    return port_controls_action_from_id(name);
}

static void read_bindings(const cJSON *table, PortControls *controls) {
    const cJSON *entry;

    cJSON_ArrayForEach(entry, table) {
        int skip;
        int action = entry_action(table, entry->string, &skip);
        int slot = 0;
        const cJSON *item;

        if (skip) {
            continue;
        }
        if (action < 0 || !cJSON_IsArray(entry)) {
            fprintf(stderr, "[port] settings: controls: no action called \"%s\"\n",
                    entry->string != NULL ? entry->string : "");
            continue;
        }
        cJSON_ArrayForEach(item, entry) {
            int binding;

            if (slot == BINDING_SLOTS) {
                break;
            }
            if (cJSON_IsString(item) && port_controls_binding_parse(item->valuestring, &binding)) {
                controls->bindings[action][slot] = binding;
            } else {
                fprintf(stderr, "[port] settings: controls: %s: slot %d is not a key or button\n", entry->string,
                        slot + 1);
            }
            slot++;
        }
        for (; slot < BINDING_SLOTS; slot++) { /* (fewer slots given: the rest are none) */
            controls->bindings[action][slot] = BINDING_NONE;
        }
    }
}

/* "play_preset": the play actions' slots its preset's (before "bindings" changes some of them) */
static void read_preset(const cJSON *object, PortControls *controls) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "play_preset");
    int preset = cJSON_IsString(item) ? play_preset_from_id(item->valuestring) : -1;

    if (item == NULL) {
        return;
    }
    if (preset < 0) {
        fprintf(stderr, "[port] settings: controls: no preset called \"%s\"\n",
                cJSON_IsString(item) ? item->valuestring : "");
        return;
    }
    port_controls_apply_preset(controls, preset);
}

/* "confirm_button": the face buttons as it has them (before "bindings" changes some) */
static const char *const confirm_names[PORT_CONFIRM_COUNT] = {
    [PORT_CONFIRM_CIRCLE] = "circle",
    [PORT_CONFIRM_CROSS] = "cross",
};

static void read_confirm_button(const cJSON *object, PortControls *controls) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, "confirm_button");

    if (item == NULL) {
        return;
    }
    for (int button = 0; cJSON_IsString(item) && button < PORT_CONFIRM_COUNT; button++) {
        if (strcmp(item->valuestring, confirm_names[button]) == 0) {
            port_controls_set_confirm(controls, button);
            return;
        }
    }
    fprintf(stderr, "[port] settings: controls: confirm_button is circle or cross\n");
}

static int read_flag(const cJSON *object, const char *key, int fallback) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsBool(item) ? cJSON_IsTrue(item) : fallback;
}

void port_controls_from_json(const cJSON *object, PortControls *controls) {
    const cJSON *press = cJSON_GetObjectItemCaseSensitive(object, "trigger_press");
    const cJSON *bindings = cJSON_GetObjectItemCaseSensitive(object, "bindings");

    if (!cJSON_IsObject(object)) {
        return;
    }
    read_preset(object, controls);
    read_confirm_button(object, controls);
    if (cJSON_IsNumber(press) && press->valuedouble >= PORT_TRIGGER_PRESS_MIN &&
        press->valuedouble <= PORT_TRIGGER_PRESS_MAX) {
        controls->trigger_press = (int)press->valuedouble;
    }
    {
        const cJSON *speed = cJSON_GetObjectItemCaseSensitive(object, "stick_turn_speed");

        if (cJSON_IsNumber(speed) && speed->valuedouble >= PORT_STICK_TURN_SPEED_MIN &&
            speed->valuedouble <= PORT_STICK_TURN_SPEED_MAX) {
            controls->stick_turn_speed = (int)speed->valuedouble;
        }
    }
    controls->invert_stick_x = read_flag(object, "invert_stick_x", controls->invert_stick_x);
    controls->invert_stick_y = read_flag(object, "invert_stick_y", controls->invert_stick_y);
    controls->mouse_look = read_flag(object, "mouse_look", controls->mouse_look);
    /* ("invert_y" until 2026-12-30, left out: up looked down then, so it was turned on to put that right) */
    controls->invert_y = read_flag(object, "mouse_invert_y", controls->invert_y);
    controls->mouse_lead = read_flag(object, "mouse_lead", controls->mouse_lead);
    controls->menu_mouse = read_flag(object, "menu_mouse", controls->menu_mouse);
    controls->stat_tips = read_flag(object, "stat_tooltips", controls->stat_tips);
    {
        const cJSON *sensitivity = cJSON_GetObjectItemCaseSensitive(object, "mouse_sensitivity");

        if (cJSON_IsNumber(sensitivity) && sensitivity->valuedouble >= PORT_MOUSE_SENSITIVITY_MIN &&
            sensitivity->valuedouble <= PORT_MOUSE_SENSITIVITY_MAX) {
            controls->mouse_sensitivity = sensitivity->valuedouble;
        }
    }
    if (cJSON_IsObject(bindings)) {
        read_bindings(bindings, controls);
    }
}

/* the action's four slots as an array: 1, or 0 when out of memory */
static int add_action(cJSON *bindings, const PortControls *controls, int action) {
    cJSON *slots = cJSON_AddArrayToObject(bindings, port_controls_action_id(action));
    char text[BINDING_TEXT];

    if (slots == NULL) {
        return 0;
    }
    for (int slot = 0; slot < BINDING_SLOTS; slot++) {
        cJSON *item;

        port_controls_binding_text(controls->bindings[action][slot], text, sizeof(text));
        item = cJSON_CreateString(text);
        if (item == NULL || !cJSON_AddItemToArray(slots, item)) {
            cJSON_Delete(item);
            return 0;
        }
    }
    return 1;
}

cJSON *port_controls_to_json(const PortControls *controls) {
    const PortControls defaults = port_controls_unchanged(controls); /* (a play action written when not its preset's) */
    cJSON *object = cJSON_CreateObject();
    cJSON *bindings;
    int ok;

    if (object == NULL) {
        return NULL;
    }
    ok = cJSON_AddNumberToObject(object, "trigger_press", controls->trigger_press) != NULL &&
         cJSON_AddNumberToObject(object, "stick_turn_speed", controls->stick_turn_speed) != NULL &&
         cJSON_AddBoolToObject(object, "invert_stick_x", controls->invert_stick_x) != NULL &&
         cJSON_AddBoolToObject(object, "invert_stick_y", controls->invert_stick_y) != NULL &&
         cJSON_AddBoolToObject(object, "mouse_look", controls->mouse_look) != NULL &&
         cJSON_AddNumberToObject(object, "mouse_sensitivity", controls->mouse_sensitivity) != NULL &&
         cJSON_AddBoolToObject(object, "mouse_invert_y", controls->invert_y) != NULL &&
         cJSON_AddBoolToObject(object, "mouse_lead", controls->mouse_lead) != NULL &&
         cJSON_AddBoolToObject(object, "menu_mouse", controls->menu_mouse) != NULL &&
         cJSON_AddBoolToObject(object, "stat_tooltips", controls->stat_tips) != NULL &&
         cJSON_AddStringToObject(object, "play_preset", play_preset_id(controls->play_preset)) != NULL &&
         cJSON_AddStringToObject(object, "confirm_button", confirm_names[controls->confirm_button]) != NULL;
    bindings = ok ? cJSON_AddObjectToObject(object, "bindings") : NULL;
    ok = bindings != NULL;
    for (int action = 0; ok && action < ACTION_COUNT; action++) {
        if (memcmp(controls->bindings[action], defaults.bindings[action], sizeof(defaults.bindings[action])) != 0) {
            ok = add_action(bindings, controls, action);
        }
    }
    if (!ok) {
        cJSON_Delete(object);
        return NULL;
    }
    return object;
}

int port_controls_same(const PortControls *a, const PortControls *b) {
    return memcmp(a->bindings, b->bindings, sizeof(a->bindings)) == 0 && a->trigger_press == b->trigger_press &&
           a->stick_turn_speed == b->stick_turn_speed && a->invert_stick_x == b->invert_stick_x && a->invert_stick_y == b->invert_stick_y &&
           a->mouse_look == b->mouse_look && a->mouse_sensitivity == b->mouse_sensitivity &&
           a->invert_y == b->invert_y && a->mouse_lead == b->mouse_lead && a->menu_mouse == b->menu_mouse &&
           a->stat_tips == b->stat_tips && a->play_preset == b->play_preset && a->confirm_button == b->confirm_button;
}
