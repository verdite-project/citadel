/* The game's sound driver on the IOP (its own module, RPC server 0x101A), as a SILENT stand-in: each
   command is answered as a driver that did it at once would answer, so the game's sound code (src/game/
   sound) runs its state machines to the end and boots. Nothing is played yet. Requests are 8 words of
   arguments (SndDrv_CallArgs); the function number is the target in its top 4 bits and the command below
   (include/game/sound.h). */
#include <stdint.h>
#include <string.h>

#include "port/host.h"
#include "port/iop.h"
#include "port/platform.h"
#include "port/sound_driver.h"

/* the targets and commands the answers depend on (include/game/sound.h) */
#define TARGET_DRV 0
#define TARGET_SE 4
#define DRV_ALLOC_BUFFER 0x30000
#define SE_DMA_WAIT 0x800
#define SE_TRANSFER 0x900
#define SE_ALLOC_HEAP 0xA00

#define SPU_HEAP_IOP_BYTES 0x4000 /* Se_UploadBank's chunks (se_dma.c) */

int sceSifAllocIopHeap(int size);

static int32_t arg(const void *send, int ssize, int i) {
    int32_t value = 0;

    if (send != NULL && (i + 1) * 4 <= ssize) {
        memcpy(&value, (const uint8_t *)send + i * 4, 4);
    }
    return value;
}

static int32_t answer(uint32_t target, uint32_t cmd, const void *send, int ssize) {
    if (target == TARGET_DRV && cmd == DRV_ALLOC_BUFFER) {
        return 0x100000; /* the IOP has room for any buffer */
    }
    if (target == TARGET_SE) {
        switch (cmd) {
        case SE_DMA_WAIT:
            return 1; /* the SPU's DMA is done */
        case SE_TRANSFER:
            /* the bytes sent to the SPU: the chunk, rounded up to 64 */
            return (arg(send, ssize, 4) + 0x3F) & ~0x3F;
        case SE_ALLOC_HEAP:
            return sceSifAllocIopHeap(SPU_HEAP_IOP_BYTES);
        }
    }
    return 0;
}

static void serve(uint32_t fno, const void *send, int ssize, void *recv, int rsize) {
    int32_t reply = answer(fno >> 28, fno & 0x0FFFFFFFu, send, ssize);

    if (recv != NULL && rsize >= 4) {
        memcpy(recv, &reply, 4);
    }
}

void port_sound_driver_init(void) {
    port_iop_register(0x101A, serve);
}
