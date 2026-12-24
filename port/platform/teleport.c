/* Teleport's requests (port/include/port/teleport.h): the maps, the one asked for, the command line's */
#include "port/teleport.h"

#include "port/platform.h"

/* The map files a session can start in: those on the disc (tried 0 to 159, 2026-12-08: tools/sta_runs.py's AREAS) */
static const int maps[] = {10, 11, 12, 13, 22, 33, 40, 41, 42, 43, 50, 51, 52, 53,
                           60, 61, 62, 63, 64, 70, 71, 80, 81, 82, 83, 90, 91, 92};
#define MAP_COUNT ((int)(sizeof(maps) / sizeof(maps[0])))

static int asked = -1;                /* the map asked for, -1: none */
static long long command_vblank = -1; /* --teleport's vblank, -1: none (or asked already) */
static int command_map = -1;

int port_teleport_map_count(void) { return MAP_COUNT; }

int port_teleport_map(int n) { return n >= 0 && n < MAP_COUNT ? maps[n] : -1; }

int port_teleport_is_map(int map) {
    for (int i = 0; i < MAP_COUNT; i++) {
        if (maps[i] == map) {
            return 1;
        }
    }
    return 0;
}

int port_teleport_request(int map) {
    if (!port_teleport_is_map(map)) {
        port_log("teleport: no map %d on the disc", map);
        return 0;
    }
    asked = map;
    port_log("teleport: to map %d's start, asked (taken in play)", map);
    return 1;
}

/* a number of at most `digits` decimal digits from s, *end past it: 1, or 0 when none */
static int read_number(const char *s, const char **end, int digits, long long *out) {
    long long value = 0;
    int n = 0;

    while (s[n] >= '0' && s[n] <= '9' && n < digits) {
        value = value * 10 + (s[n] - '0');
        n++;
    }
    *end = s + n;
    *out = value;
    return n > 0 && !(s[n] >= '0' && s[n] <= '9');
}

int port_teleport_init(const char *spec) {
    const char *at = spec, *end;
    long long first, second = -1;

    command_vblank = -1; /* (a spec refused leaves none waiting) */
    if (spec == NULL || !read_number(at, &end, 12, &first)) {
        return 0;
    }
    if (*end == ':') {
        if (!read_number(end + 1, &end, 3, &second)) {
            return 0;
        }
    }
    if (*end != '\0' || (second < 0 && first > 999)) {
        return 0;
    }
    command_vblank = second >= 0 ? first : 0;
    command_map = (int)(second >= 0 ? second : first);
    if (!port_teleport_is_map(command_map)) {
        command_vblank = -1;
        return 0;
    }
    return 1;
}

void port_teleport_vblank(void) {
    if (command_vblank >= 0 && (long long)port_script_vblank() >= command_vblank) {
        command_vblank = -1;
        port_teleport_request(command_map);
    }
}

int port_teleport_take(void) {
    const int map = asked;

    asked = -1;
    return map;
}

void port_teleport_arrived(int map, const float position[3]) {
    port_log("teleport: in map %d at its start (%.0f, %.0f, %.0f)", map, (double)position[0], (double)position[1],
             (double)position[2]);
}
