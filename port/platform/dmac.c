/* The EE's DMA controller (port/include/port/platform.h).

   The game starts a channel by storing STR into its CHCR and then waits for the hardware to clear it.
   Here a channel runs whole, on the game's thread, at the next kernel call after its start
   (port_dmac_wake: FlushCache, the libdma and libgraph calls, the kernel's polls and the spins the
   game's waits were patched to). A transfer takes no EE time, so what the game sees never depends on
   the host's speed. Holyland runs its controller on a host thread of its own, because KF4 spins on
   CHCR with no call in between; Shadow Tower Abyss's spins are patched (PORTING notes), so the simpler
   synchronous controller is enough.

   Channels 1 (VIF1) and 2 (GIF) carry the graphics, in normal mode or as a source chain of DMA tags
   (the chain walker is Holyland's): channel 1 feeds VIF1 (port_vif1_feed), channel 2 is the GIF's PATH3
   (port_gs_gif). The other channels finish at once: the game moves scratchpad data with memmove
   (core/dma.c), and the disc, sound and SIF are done by their libraries. The movie's IPU channels
   (3, 4) are the IPU's (not yet). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "port/draw_layers.h"
#include "port/draw_record.h"
#include "port/screen_pass.h"
#include "port/shadow_pass.h"
#include "port/host.h"
#include "port/savestate.h"
#include "port/platform.h"
#include "port/window.h"
#include "port/zones.h"

#define CHCR_DIR 0x1 /* from memory */
#define CHCR_MOD_SHIFT 2
#define CHCR_ASP_SHIFT 4
#define CHCR_TTE 0x40
#define CHCR_TIE 0x80
#define CHCR_STR 0x100
/* a channel's registers, from its CHCR */
#define D_MADR 0x10
#define D_QWC 0x20
#define D_TADR 0x30
#define D_ASR0 0x40
#define D_ASR1 0x50
#define CHANNEL_REG(channel, reg) EE_HW(volatile uint32_t *, chcr_address[channel] + (reg))
/* the source chain's tag IDs */
#define TAG_REFE 0
#define TAG_CNT 1
#define TAG_NEXT 2
#define TAG_REF 3
#define TAG_REFS 4
#define TAG_CALL 5
#define TAG_RET 6
#define TAG_END 7
#define MAX_TAGS 1000000

static const uint32_t chcr_address[10] = {
    0x10008000, /* 0 VIF0 */
    0x10009000, /* 1 VIF1 */
    0x1000A000, /* 2 GIF */
    0x1000B000, /* 3 from IPU */
    0x1000B400, /* 4 to IPU */
    0x1000C000, /* 5 SIF0 */
    0x1000C400, /* 6 SIF1 */
    0x1000C800, /* 7 SIF2 */
    0x1000D000, /* 8 from scratchpad */
    0x1000D400, /* 9 to scratchpad */
};

static uint32_t ended; /* channels that finished since the kernel last asked (port_dmac_ends) */
static int running;    /* a transfer is in progress: a kernel call inside it does not start another */

/* What a MADR, TADR or tag address names. Bit 31 is the scratchpad (its low 14 bits); the game
   writes either the scratchpad's offset or its EE address, 0x70000000, under that bit. Otherwise it
   is an EE address in game RAM or the program (port/platform/ee_address.c). */
static const uint8_t *dma_ptr(uint32_t address) {
    if (address & 0x80000000u) {
        uint32_t rest = address & 0x7FFFFFFFu;

        if (rest < sizeof(ee_scratchpad) || rest - EE_SCRATCHPAD_ADDRESS < sizeof(ee_scratchpad)) {
            return ee_scratchpad + (rest & (sizeof(ee_scratchpad) - 16));
        }
        return ee_ptr_of(rest);
    }
    if (address < EE_RAM_SIZE) {
        return ee_ram + address;
    }
    return ee_ptr_of(address);
}

/* The memory side of a transfer of qwords. */
static void channel_send(int channel, uint32_t address, uint32_t qwords) {
    const uint8_t *data;

    if (qwords == 0) {
        return;
    }
    { /* instant mouse look's readings while a frame's chain runs (VU1 with it: milliseconds without a kernel call) */
        uint32_t mode = port_host_float_begin();

        port_window_read_motion();
        port_host_float_end(mode);
    }
    data = dma_ptr(address);
    if (channel == 1) {
        if (port_draw_skip_vertices(data, qwords)) {
            return; /* the native record has these vertices already, no VIF unpack */
        }
        if (port_draw_check_on()) {
            port_draw_check_sent(data, qwords); /* (a batch's vertices: port/include/port/draw_record.h) */
        }
        port_vif1_feed((const uint32_t *)data, (size_t)qwords * 4);
    } else {
        port_gs_gif(3, data, (size_t)qwords * 16);
    }
}

/* Channel 1 or 2 in normal mode: QWC qwords from MADR (to memory, for VIF1: the GS's FIFO). */
static void run_normal(int channel, int value) {
    uint32_t madr = *CHANNEL_REG(channel, D_MADR);
    uint32_t qwc = *CHANNEL_REG(channel, D_QWC) & 0xFFFF;

    if (channel == 1 && !(value & CHCR_DIR)) {
        PORT_TODO("VIF1 DMA from the GS (a FIFO read)");
    } else {
        /* the GIF's channel only goes to the GS, whatever DIR says (ui/title.c leaves it 0) */
        channel_send(channel, madr, qwc);
    }
    *CHANNEL_REG(channel, D_MADR) = madr + qwc * 16;
    *CHANNEL_REG(channel, D_QWC) = 0;
}

/* Channel 1 or 2 in source chain mode; returns CHCR's TAG field, the last tag's upper 16 bits. */
static uint32_t run_chain(int channel, int value) {
    uint32_t tadr = *CHANNEL_REG(channel, D_TADR);
    uint32_t madr = *CHANNEL_REG(channel, D_MADR);
    uint32_t qwc = *CHANNEL_REG(channel, D_QWC) & 0xFFFF;
    uint32_t asr[2];
    int asp = (value >> CHCR_ASP_SHIFT) & 3;
    uint32_t tag_bits = (uint32_t)value >> 16;
    int tags;

    asr[0] = *CHANNEL_REG(channel, D_ASR0);
    asr[1] = *CHANNEL_REG(channel, D_ASR1);
    if (channel == 1) {
        port_draw_layers_chain_begins();
    }

    /* started with QWC set: those qwords at MADR go first, and the tag CHCR holds (the one they came
       from) says whether the chain goes on. The game starts some chains that way with TAG 0, a
       REFE: just the qwords. */
    if (qwc != 0) {
        uint32_t id = (tag_bits >> 12) & 7;

        channel_send(channel, madr, qwc);
        madr += qwc * 16;
        qwc = 0;
        if (id == TAG_REFE || id == TAG_END || ((tag_bits & 0x8000) && (value & CHCR_TIE))) {
            goto done;
        }
    }

    for (tags = 0; tags < MAX_TAGS; tags++) {
        const uint32_t *tag = (const uint32_t *)dma_ptr(tadr);
        uint32_t tag_qwc = tag[0] & 0xFFFF;
        uint32_t id = (tag[0] >> 28) & 7;
        int irq = (int)(tag[0] >> 31);
        /* all 32 bits: the program's sections have EE addresses from 0x40000000 (ee_address.c), and
           the menus' font (menu_heap_area) is one of them */
        uint32_t address = tag[1] & 0xFFFFFFF0u;
        int end = 0;
        int skip_upload = 0;

        if (channel == 1) {
            port_draw_layers_tag(tadr);
        }
        if (channel == 1 && (value & CHCR_TTE)) {
            /* The native texture plan may bypass a file bind (NEXT), a light map (CALL), or an
               animation (CNT with the end marker's address). A restored chain runs as originally built. */
            if (!tag_qwc && !tag[3] && ((id == TAG_NEXT && (tag[2] & 0xFFFF0000u) == PORT_TEXTURE_MARK) ||
                (id == TAG_CALL && tag[2] == PORT_LIGHT_MAP_MARK) ||
                (id == TAG_CNT && (tag[2] & 0xFFFF0000u) == PORT_ANIMATION_MARK))) {
                if (port_draw_skip_texture(tag[2])) {
                    tadr = id == TAG_CNT ? address : tadr + 16;
                    continue;
                }
            } else if (id == TAG_CNT && !tag_qwc && !tag[3] &&
                       (tag[2] & 0xFFFF0000u) == PORT_SCREEN_LAYER_MARK && port_screen_submit(tag)) {
                tadr = address;
                continue;
            } else if (id == TAG_CNT && (tag[2] & 0xFFFF0000u) == PORT_SCREEN_MARK &&
                tag[3] == (0x50000000u | tag_qwc)) {
                skip_upload = port_gs_screen_pass(tag[2], tag_qwc, tag[1]);
                if (!skip_upload) {
                    port_vif1_feed(tag + 3, 1);
                }
            } else if (id == TAG_CNT && (tag[2] & 0xFFFF0000u) == PORT_SHADOW_MARK &&
                       tag[3] == (0x50000000u | tag_qwc)) {
                skip_upload = port_shadow_pass_skip(tag[2], tag_qwc);
                if (!skip_upload) {
                    port_vif1_feed(tag + 3, 1);
                }
            } else if ((id == TAG_REF || id == TAG_CNT) && tag[3] >> 24 == 0x6C && port_draw_records_on()) {
                /* A model's tag can start with its MARK or the previous batch's MSCAL. */
                port_vif1_feed(tag + 2, 1);
                skip_upload = port_draw_skip_upload(tag[3], tag_qwc);
                if (!skip_upload) {
                    port_vif1_feed(tag + 3, 1);
                }
            } else {
                port_vif1_feed(tag + 2, 2);
            }
        }
        tag_bits = tag[0] >> 16;
        switch (id) {
        case TAG_REFE:
            channel_send(channel, address, tag_qwc);
            madr = address + tag_qwc * 16;
            tadr += 16;
            end = 1;
            break;
        case TAG_CNT:
            if (!skip_upload) {
                channel_send(channel, tadr + 16, tag_qwc);
            }
            madr = tadr + 16 + tag_qwc * 16;
            tadr = madr;
            break;
        case TAG_NEXT:
            channel_send(channel, tadr + 16, tag_qwc);
            madr = tadr + 16 + tag_qwc * 16;
            tadr = address;
            break;
        case TAG_REF:
        case TAG_REFS:
            if (!skip_upload) {
                channel_send(channel, address, tag_qwc);
            }
            madr = address + tag_qwc * 16;
            tadr += 16;
            break;
        case TAG_CALL:
            channel_send(channel, tadr + 16, tag_qwc);
            madr = tadr + 16 + tag_qwc * 16;
            if (asp >= 2) {
                PORT_FATAL("DMA channel %d: a CALL tag three deep", channel);
            }
            asr[asp++] = madr;
            tadr = address;
            break;
        case TAG_RET:
            channel_send(channel, tadr + 16, tag_qwc);
            madr = tadr + 16 + tag_qwc * 16;
            if (asp > 0) {
                tadr = asr[--asp];
            } else {
                end = 1;
            }
            break;
        case TAG_END:
            channel_send(channel, tadr + 16, tag_qwc);
            madr = tadr + 16 + tag_qwc * 16;
            end = 1;
            break;
        }
        if (end || (irq && (value & CHCR_TIE))) {
            goto done;
        }
    }
    PORT_FATAL("DMA channel %d: a chain of more than %d tags (it loops?)", channel, MAX_TAGS);

done:
    if (channel == 1) {
        port_draw_chain_end();
    }
    *CHANNEL_REG(channel, D_TADR) = tadr;
    *CHANNEL_REG(channel, D_MADR) = madr;
    *CHANNEL_REG(channel, D_QWC) = 0;
    *CHANNEL_REG(channel, D_ASR0) = asr[0];
    *CHANNEL_REG(channel, D_ASR1) = asr[1];
    return tag_bits;
}

/* Runs a started channel to its end and clears STR, as the hardware does. */
static void run_transfer(int channel) {
    volatile uint32_t *chcr = CHANNEL_REG(channel, 0);
    uint32_t value = *chcr;
    int mode = (int)(value >> CHCR_MOD_SHIFT) & 3;

    if (channel == 1 || channel == 2) {
        if (mode == 1) {
            uint32_t tag_bits = run_chain(channel, (int)value);

            value = (value & 0xFFFF) | (tag_bits << 16);
        } else {
            run_normal(channel, (int)value);
        }
    } else if (channel == 3 || channel == 4) {
        PORT_TODO("the IPU's DMA channels");
    }
    *chcr = value & ~CHCR_STR;
    ended |= 1u << channel;
}

void port_dmac_wake(void) {
    static ZoneId zone;
    int channel;
    int again = 1;
    int zoned;

    if (running) {
        return;
    }
    running = 1;
    zoned = port_zone_begin(port_zone_named(&zone, "dma: transfers", ZONE_WORK));
    /* a transfer's consumer (VU1's XGKICK, a GS signal) can start no channel, but the loop keeps the
       order right if one ever does */
    while (again) {
        again = 0;
        for (channel = 0; channel < 10; channel++) {
            if (*CHANNEL_REG(channel, 0) & CHCR_STR) {
                run_transfer(channel);
                again = 1;
            }
        }
    }
    if (zoned) {
        port_zone_end(zone);
    }
    running = 0;
}

uint32_t port_dmac_ends(uint32_t wanted) {
    uint32_t ends;

    port_dmac_wake();
    ends = ended & wanted;
    ended &= ~wanted;
    return ends;
}

/* (a save state) the channels' ends not yet told; the registers are in the register pages (port_memory_state). A
   state is taken at a vblank, never inside a transfer (running is 0 there). */
void port_dmac_state(PortStateIo *io) {
    PORT_STATE(io, ended);
    if (io->loading) {
        running = 0;
    }
}
