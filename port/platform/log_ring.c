/* The last lines port_log wrote (port/include/port/log_ring.h): a ring of fixed-size lines. */
#include <string.h>

#include "port/log_ring.h"

static char lines[LOG_RING_LINES][LOG_RING_LINE_BYTES];
static size_t first; /* the oldest kept line's slot */
static size_t count;
static uint64_t total;

void log_ring_add(const char *line) {
    size_t slot = (first + count) % LOG_RING_LINES;
    size_t length = strlen(line);

    if (length > 0 && line[length - 1] == '\n') {
        length--;
    }
    if (length > LOG_RING_LINE_BYTES - 1) {
        length = LOG_RING_LINE_BYTES - 1;
    }
    memcpy(lines[slot], line, length);
    lines[slot][length] = '\0';
    if (count < LOG_RING_LINES) {
        count++;
    } else {
        first = (first + 1) % LOG_RING_LINES;
    }
    total++;
}

size_t log_ring_count(void) {
    return count;
}

const char *log_ring_line(size_t index) {
    if (index >= count) {
        return NULL;
    }
    return lines[(first + index) % LOG_RING_LINES];
}

uint64_t log_ring_total(void) {
    return total;
}

void log_ring_clear(void) {
    first = 0;
    count = 0;
}
