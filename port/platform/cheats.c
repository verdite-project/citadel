/* The cheats' switches, the gifts asked for and their message (port/include/port/cheats.h). The game's thread. */
#include "port/cheats.h"

#include <stdio.h>
#include <string.h>

#include "port/platform.h"

static struct {
    int on[PORT_CHEAT_SWITCH_COUNT];
    int asked; /* PORT_CHEAT_GIVE_ bits */
    char message[160];
} cheats;

int port_cheat_on(PortCheatSwitch cheat) { return cheats.on[cheat]; }

void port_cheat_set(PortCheatSwitch cheat, int on) { cheats.on[cheat] = on != 0; }

/* (the wait's message comes each frame until play: logged once) */
static void set_message(const char *text) {
    if (strcmp(text, cheats.message) == 0) {
        return;
    }
    snprintf(cheats.message, sizeof(cheats.message), "%s", text);
    port_log("cheat: %s", cheats.message);
}

const char *port_cheat_message(void) { return cheats.message; }

void port_cheat_ask(int gifts) {
    cheats.asked |= gifts & PORT_CHEAT_GIVE_ALL;
    set_message("Asked for: given once you are in play.");
}

int port_cheat_ask_names(const char *list) {
    static const struct {
        const char *name;
        int gifts;
    } names[] = {{"equipment", PORT_CHEAT_GIVE_EQUIPMENT},
                 {"items", PORT_CHEAT_GIVE_ITEMS},
                 {"stats", PORT_CHEAT_GIVE_STATS},
                 {"all", PORT_CHEAT_GIVE_ALL}};
    int gifts = 0;

    for (const char *at = list;;) {
        const size_t length = strcspn(at, ",");
        int found = 0;

        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
            if (strlen(names[i].name) == length && strncmp(at, names[i].name, length) == 0) {
                found = names[i].gifts;
            }
        }
        if (found == 0) {
            return 0;
        }
        gifts |= found;
        if (at[length] == '\0') {
            break;
        }
        at += length + 1;
    }
    port_cheat_ask(gifts);
    return 1;
}

int port_cheat_asked(void) { return cheats.asked; }

void port_cheat_wait(const char *why) {
    char text[sizeof(cheats.message)];

    snprintf(text, sizeof(text), "Waiting: %s.", why);
    set_message(text);
}

void port_cheat_given(const PortCheatGiven *given) {
    const int gifts = cheats.asked;
    char text[sizeof(cheats.message)] = "Given:";
    size_t used = strlen(text);

    cheats.asked = 0;
    if (gifts & PORT_CHEAT_GIVE_EQUIPMENT) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, " %d weapons and pieces of armour;",
                                 given->equipment);
    }
    if (gifts & PORT_CHEAT_GIVE_ITEMS) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, " %d kinds of item filled;", given->items);
    }
    if (gifts & PORT_CHEAT_GIVE_STATS) {
        used += (size_t)snprintf(text + used, sizeof(text) - used, " every stat 999, HP %d, MP %d;", given->hp_max,
                                 given->mp_max);
    }
    text[used - 1] = '.'; /* (the last ';', or the ':' with nothing asked; the longest text fits the message) */
    set_message(text);
}
