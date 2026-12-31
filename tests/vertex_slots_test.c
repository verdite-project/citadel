/* port/platform/vertex_slots.c: with SDL's vertex buffers as its Vulkan renderer keeps them (one list, begun again with
   each picture), pictures of changing sizes drawn by a GPU some pictures behind: each must be drawn with its own
   vertices. Without the slots they must not be, or the model shows nothing.

     vertex_slots_test */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/vertex_slots.h"

#define BUFFERS 256
#define MOST_VERTICES 200000
#define PICTURES 200
#define PARTS 64 /* flushes a picture */
#define UNSEEN 0xFFFFFFFFu

static int failed, checked;

static void check(const char *what, int ok) {
    checked++;
    failed += !ok;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

/* ---- SDL's renderer: queue, flush, present ---- */

static uint32_t (*buffers)[MOST_VERTICES];
static uint32_t queued[MOST_VERTICES], right[MOST_VERTICES];
static uint32_t queued_count, current;
static int begun;
static PortFlushKind kind;
static uint32_t pictures_drawn; /* those before this one, by the time a waiting flush returned */
static int flushes, flushes_a_picture_most;

typedef struct {
    uint32_t buffer, count, picture;
} Part;
static Part parts[PICTURES][PARTS];
static int part_count[PICTURES];
static uint32_t picture;
static int flushes_most;

static int drawn_right(uint32_t n);
static int drawn_wrong;

/* The GPU idle: every earlier picture drawn from the buffers as they are now, the list begun again */
static void wait_idle(void) {
    for (; pictures_drawn < picture; pictures_drawn++) {
        drawn_wrong += !drawn_right(pictures_drawn);
    }
    current = 0;
}

static void hand_over(void) {
    if (queued_count > 0) {
        memcpy(buffers[current], queued, queued_count * sizeof(uint32_t));
        parts[picture][part_count[picture]++] = (Part){current, queued_count, picture};
        current++; /* (before the command buffer begins: SDL's order) */
    }
    if (!begun) {
        begun = 1;
        current = 0;
    }
    queued_count = 0;
}

static void flush(void) {
    flushes++;
    hand_over();
    if (kind == PORT_FLUSH_WAITS) {
        wait_idle();
    }
}

static void unseen(uint32_t triangles) {
    for (uint32_t i = 0; i < triangles * 3; i++) {
        queued[queued_count++] = UNSEEN;
    }
}

/* a picture's vertices: a map whose size changes, then the text, each vertex known by its place in the text */
static uint32_t map_size(uint32_t n) { return 600 + (n * 7919u) % 301u * 3; }
static uint32_t vertex(uint32_t n, uint32_t i) { return i < map_size(n) ? i : 0x10000u + (i - map_size(n)); }
#define TEXT 60

/* the GPU draws picture n now: its vertices as they were queued? */
static int drawn_right(uint32_t n) {
    for (int p = 0; p < part_count[n]; p++) {
        const Part *part = &parts[n][p];
        const uint32_t *got = buffers[part->buffer];
        uint32_t at = 0;

        while (at < part->count && got[at] == UNSEEN) {
            at++;
        }
        if (at == part->count) {
            continue; /* (nothing seen) */
        }
        if (part->count - at != map_size(n) + TEXT) {
            return 0;
        }
        for (uint32_t i = 0; at + i < part->count; i++) {
            right[i] = vertex(n, i);
        }
        if (memcmp(got + at, right, (part->count - at) * sizeof(uint32_t)) != 0) {
            return 0;
        }
    }
    return part_count[n] > 0;
}

/* how many pictures are drawn wrong by a GPU `behind` pictures behind */
static int wrong(int with_slots, uint32_t behind) {
    static const PortVertexSlotCalls calls = {flush, unseen};
    PortVertexSlots slots = {kind, 0};
    int bad = 0;

    pictures_drawn = 0;
    drawn_wrong = 0;
    flushes_a_picture_most = 0;

    memset(part_count, 0, sizeof(part_count));
    current = queued_count = 0;
    flushes_most = 0;
    for (picture = 0; picture < PICTURES; picture++) {
        begun = 0;
        flushes = 0;
        if (with_slots) {
            port_vertex_slots_begin(&slots, &calls);
        }
        for (uint32_t i = 0; i < map_size(picture) + TEXT; i++) {
            queued[queued_count++] = vertex(picture, i);
        }
        hand_over(); /* (the present's: it never waits) */
        if (flushes > flushes_a_picture_most) {
            flushes_a_picture_most = flushes;
        }
        if (part_count[picture] > flushes_most) {
            flushes_most = part_count[picture];
        }
        if (picture >= behind && picture - behind >= pictures_drawn) {
            bad += !drawn_right(picture - behind);
            pictures_drawn = picture - behind + 1;
        }
    }
    return bad + drawn_wrong;
}

int main(void) {
    char what[96];

    buffers = calloc(BUFFERS, sizeof(*buffers));
    if (buffers == NULL) {
        printf("FAIL no memory\n");
        return 1;
    }
    check("the GPU not behind: right without the slots", wrong(0, 0) == 0);
    check("one picture behind: wrong without the slots", wrong(0, 1) > PICTURES / 2);
    for (uint32_t behind = 0; behind < PORT_VERTEX_SLOTS; behind++) {
        snprintf(what, sizeof(what), "%u behind: right with the slots", behind);
        check(what, wrong(1, behind) == 0);
    }
    check("at most three flushes for each picture under way", flushes_most <= 3 * PORT_VERTEX_SLOTS);
    kind = PORT_FLUSH_WAITS;
    check("one picture behind an SDL whose flush waits: wrong without the slots", wrong(0, 1) > PICTURES / 2);
    for (uint32_t behind = 0; behind < PORT_VERTEX_SLOTS; behind++) {
        snprintf(what, sizeof(what), "%u behind, a flush that waits: right", behind);
        check(what, wrong(1, behind) == 0);
    }
    check("one wait a picture", flushes_a_picture_most == 1);
    check("SDL 3.2.0, 3.4.0 and 3.4.12 hand over", port_vertex_slots_flush_kind(3002000) == PORT_FLUSH_HANDS_OVER &&
          port_vertex_slots_flush_kind(3004000) == PORT_FLUSH_HANDS_OVER &&
          port_vertex_slots_flush_kind(3004012) == PORT_FLUSH_HANDS_OVER);
    check("SDL 3.4.14 and 3.4.20 wait", port_vertex_slots_flush_kind(3004014) == PORT_FLUSH_WAITS &&
          port_vertex_slots_flush_kind(3004020) == PORT_FLUSH_WAITS);
    free(buffers);
    printf("%d checks, %d failed\n", checked, failed);
    return failed != 0;
}
