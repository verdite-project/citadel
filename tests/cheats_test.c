/* The cheats' requests (port/platform/cheats.c): the switches, --cheats' names, a gift asked for until it is given,
   and the message. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "port/cheats.h"

static int logged;

void port_log(const char *fmt, ...) {
    (void)fmt;
    logged++;
}

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void switches(void) {
    for (int i = 0; i < PORT_CHEAT_SWITCH_COUNT; i++) {
        CHECK(port_cheat_on((PortCheatSwitch)i) == 0);
    }
    port_cheat_set(PORT_CHEAT_ENEMIES_IGNORE, 5);
    CHECK(port_cheat_on(PORT_CHEAT_ENEMIES_IGNORE) == 1);
    CHECK(port_cheat_on(PORT_CHEAT_INVINCIBLE) == 0);
    port_cheat_set(PORT_CHEAT_ENEMIES_IGNORE, 0);
    CHECK(port_cheat_on(PORT_CHEAT_ENEMIES_IGNORE) == 0);
}

static void names(void) {
    const PortCheatGiven none = {0};

    CHECK(port_cheat_message()[0] == '\0');
    CHECK(!port_cheat_ask_names("spells") && !port_cheat_ask_names("") && !port_cheat_ask_names("items,") &&
          !port_cheat_ask_names("item") && !port_cheat_ask_names("items,no"));
    CHECK(port_cheat_asked() == 0); /* (a refused list asks for nothing) */
    CHECK(port_cheat_ask_names("items"));
    CHECK(port_cheat_asked() == PORT_CHEAT_GIVE_ITEMS);
    CHECK(port_cheat_ask_names("stats,equipment"));
    CHECK(port_cheat_asked() == PORT_CHEAT_GIVE_ALL); /* (with the one still waiting) */
    port_cheat_given(&none);
    CHECK(port_cheat_ask_names("all") && port_cheat_asked() == PORT_CHEAT_GIVE_ALL);
    port_cheat_given(&none);
}

static void gifts(void) {
    const PortCheatGiven given = {299, 41, 9999, 9999};

    port_cheat_ask(PORT_CHEAT_GIVE_ITEMS);
    logged = 0;
    port_cheat_wait("not in play");
    port_cheat_wait("not in play");
    CHECK(logged == 1); /* (each frame's wait, logged once) */
    CHECK(strcmp(port_cheat_message(), "Waiting: not in play.") == 0);
    CHECK(port_cheat_asked() == PORT_CHEAT_GIVE_ITEMS);
    port_cheat_given(&given);
    CHECK(port_cheat_asked() == 0);
    CHECK(strcmp(port_cheat_message(), "Given: 41 kinds of item filled.") == 0);

    port_cheat_ask(PORT_CHEAT_GIVE_ALL);
    port_cheat_given(&given);
    CHECK(strcmp(port_cheat_message(), "Given: 299 weapons and pieces of armour; 41 kinds of item filled; every stat "
                                       "999, HP 9999, MP 9999.") == 0);
}

int main(void) {
    switches();
    names();
    gifts();
    if (failures == 0) {
        puts("cheats: ok");
    }
    return failures != 0;
}
