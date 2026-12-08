/* port/include/port/vblank_list.h */
#include "port/vblank_list.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>

/* One entry at *p (a number or A-B), *p moved past it and its comma: 1, or 0 when it is not one */
static int next_entry(const char **p, long long *first, long long *last) {
    char *end;

    if (!isdigit((unsigned char)**p)) {
        return 0;
    }
    errno = 0;
    *first = strtoll(*p, &end, 10);
    *last = *first;
    if (errno != 0) {
        return 0;
    }
    if (*end == '-') {
        const char *second = end + 1;
        if (!isdigit((unsigned char)*second)) {
            return 0;
        }
        *last = strtoll(second, &end, 10);
        if (errno != 0 || *last < *first) {
            return 0;
        }
    }
    if (*end == ',') {
        end++;
        if (*end == '\0') {
            return 0; /* (a comma with nothing after it) */
        }
    } else if (*end != '\0') {
        return 0;
    }
    *p = end;
    return 1;
}

int vblank_list_valid(const char *list) {
    const char *p = list;
    long long first, last;

    if (list == NULL || *list == '\0') {
        return 0;
    }
    while (*p != '\0') {
        if (!next_entry(&p, &first, &last)) {
            return 0;
        }
    }
    return 1;
}

int vblank_list_has(const char *list, long long v) {
    const char *p = list;
    long long first, last;

    if (!vblank_list_valid(list)) {
        return 0;
    }
    while (*p != '\0' && next_entry(&p, &first, &last)) {
        if (v >= first && v <= last) {
            return 1;
        }
    }
    return 0;
}
