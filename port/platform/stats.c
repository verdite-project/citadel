/* Extended stats, the host's side (port/include/port/stats.h): the hits seen, kept in a ring for the log and the
   creature's bar, and the switch. The game's thread. */
#include <string.h>

#include "port/platform.h"
#include "port/stats.h"

static struct {
    PortStatsHit hits[PORT_STATS_HITS_KEPT];
    int next;  /* where the next goes */
    int count; /* how many are kept, up to PORT_STATS_HITS_KEPT */
} ring;

static int panel_open;

void port_stats_hit_add(const PortStatsHit *hit) {
    if (hit == NULL) {
        return;
    }
    ring.hits[ring.next] = *hit;
    ring.next = (ring.next + 1) % PORT_STATS_HITS_KEPT;
    if (ring.count < PORT_STATS_HITS_KEPT) {
        ring.count++;
    }
}

/* The i-th kept hit, oldest first */
static const PortStatsHit *kept(int i) {
    return &ring.hits[(ring.next - ring.count + i + PORT_STATS_HITS_KEPT) % PORT_STATS_HITS_KEPT];
}

int port_stats_hits(PortStatsHit *out, int most, uint64_t since) {
    int first = ring.count, copied = 0;

    if (out == NULL || most <= 0) {
        return 0;
    }
    while (first > 0 && kept(first - 1)->vblank >= since) {
        first--;
    }
    if (ring.count - first > most) {
        first = ring.count - most; /* (the newest `most`) */
    }
    for (int i = first; i < ring.count; i++) {
        out[copied++] = *kept(i);
    }
    return copied;
}

int port_stats_target(PortStatsHit *out, uint64_t now, uint64_t vblanks) {
    for (int i = ring.count - 1; i >= 0; i--) {
        const PortStatsHit *hit = kept(i);

        if (now > hit->vblank && now - hit->vblank > vblanks) {
            return 0; /* (older still, all of them) */
        }
        if (hit->kind == PORT_STATS_HIT_DEALT) {
            if (out != NULL) {
                *out = *hit;
            }
            return 1;
        }
    }
    return 0;
}

void port_stats_hits_clear(void) {
    memset(&ring, 0, sizeof(ring));
}

void port_stats_set_on(int on) {
    port_options.extended_stats = on != 0;
    if (!on) {
        panel_open = 0;
    }
}

void port_stats_toggle_panel(void) {
    panel_open = port_options.extended_stats && !panel_open;
}

int port_stats_panel_open(void) {
    return panel_open && port_options.extended_stats;
}
