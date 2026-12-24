/* Teleport's requests (port/platform/teleport.c): the maps, a request taken once, --teleport's forms and its vblank,
   numbers that are not maps refused. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include "port/teleport.h"

static uint64_t vblank;

uint64_t port_script_vblank(void) { return vblank; }

void port_log(const char *fmt, ...) { (void)fmt; }

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static void maps(void) {
    CHECK(port_teleport_map_count() == 28);
    CHECK(port_teleport_map(0) == 10 && port_teleport_map(27) == 92);
    CHECK(port_teleport_map(-1) == -1 && port_teleport_map(28) == -1);
    CHECK(port_teleport_is_map(41) && !port_teleport_is_map(14) && !port_teleport_is_map(-1));
}

static void requests(void) {
    CHECK(port_teleport_take() == -1);
    CHECK(port_teleport_request(22) == 1);
    CHECK(port_teleport_take() == 22);
    CHECK(port_teleport_take() == -1);     /* (taken once) */
    CHECK(port_teleport_request(15) == 0); /* (no such map: nothing asked) */
    CHECK(port_teleport_take() == -1);
    CHECK(port_teleport_request(11) == 1 && port_teleport_request(12) == 1); /* (the last asked wins) */
    CHECK(port_teleport_take() == 12);
}

static void command_line(void) {
    /* a vblank and a map: asked when the vblank comes, once */
    CHECK(port_teleport_init("5000:22") == 1);
    vblank = 4999;
    port_teleport_vblank();
    CHECK(port_teleport_take() == -1);
    vblank = 5000;
    port_teleport_vblank();
    CHECK(port_teleport_take() == 22);
    vblank = 6000;
    port_teleport_vblank();
    CHECK(port_teleport_take() == -1);
    /* a map alone: at once */
    CHECK(port_teleport_init("41") == 1);
    port_teleport_vblank();
    CHECK(port_teleport_take() == 41);
    /* not the form, or not a map: refused, nothing asked */
    const char *bad[] = {"", "x", "22:", ":22", "5000:15", "14", "5000:22x", "-1", "1:2:3", "100000", "5000:1000"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(port_teleport_init(bad[i]) == 0);
        port_teleport_vblank();
        CHECK(port_teleport_take() == -1);
    }
    CHECK(port_teleport_init(NULL) == 0);
}

int main(void) {
    maps();
    requests();
    command_line();
    if (failures != 0) {
        printf("teleport: %d failed\n", failures);
        return 1;
    }
    printf("teleport: all passed\n");
    return 0;
}
