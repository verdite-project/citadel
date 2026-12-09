/* The log ring (port/platform/log_ring.c): order, the final newline, cutting long lines, dropping the oldest once
   full, and clearing. */
#include <stdio.h>
#include <string.h>

#include "port/log_ring.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

int main(void) {
    char text[LOG_RING_LINE_BYTES * 2];

    CHECK(log_ring_count() == 0);
    CHECK(log_ring_line(0) == NULL);

    log_ring_add("first\n");
    log_ring_add("second");
    CHECK(log_ring_count() == 2);
    CHECK(strcmp(log_ring_line(0), "first") == 0);
    CHECK(strcmp(log_ring_line(1), "second") == 0);
    CHECK(log_ring_line(2) == NULL);
    CHECK(log_ring_total() == 2);

    /* a long line is cut to LOG_RING_LINE_BYTES - 1 */
    memset(text, 'x', sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    log_ring_add(text);
    CHECK(strlen(log_ring_line(2)) == LOG_RING_LINE_BYTES - 1);

    /* full: each new line drops the oldest */
    log_ring_clear();
    CHECK(log_ring_count() == 0);
    CHECK(log_ring_total() == 3);
    for (int i = 0; i < LOG_RING_LINES + 5; i++) {
        snprintf(text, sizeof(text), "line %d", i);
        log_ring_add(text);
    }
    CHECK(log_ring_count() == LOG_RING_LINES);
    CHECK(strcmp(log_ring_line(0), "line 5") == 0);
    snprintf(text, sizeof(text), "line %d", LOG_RING_LINES + 4);
    CHECK(strcmp(log_ring_line(LOG_RING_LINES - 1), text) == 0);
    CHECK(log_ring_total() == 3 + LOG_RING_LINES + 5);

    /* the first lines ever added are kept through the clear and the ring's turning over */
    CHECK(log_ring_first_count() == LOG_RING_FIRST_LINES);
    CHECK(strcmp(log_ring_first_line(0), "first") == 0);
    CHECK(strlen(log_ring_first_line(2)) == LOG_RING_LINE_BYTES - 1);
    CHECK(strcmp(log_ring_first_line(3), "line 0") == 0);
    CHECK(log_ring_first_line(LOG_RING_FIRST_LINES) == NULL);

    if (failures == 0) {
        printf("log_ring: ok\n");
    }
    return failures != 0;
}
