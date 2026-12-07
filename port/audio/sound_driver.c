/* The game's sound driver on the IOP (its own module, RPC server 0x101A), as a stand-in: each command is
   answered as a driver that did it at once would answer, so the game's sound code (src/game/sound) runs its
   state machines to the end. The streamed music plays (port/audio/music_stream.c); sound effects and the
   sequenced music are silent yet. Requests are 8 words of arguments (SndDrv_CallArgs); the function number is
   the target in its top 4 bits and the command below (include/game/sound.h). */
#include <stdint.h>
#include <string.h>

#include "port/host.h"
#include "port/iop.h"
#include "port/music_stream.h"
#include "port/platform.h"
#include "port/sound_driver.h"

/* the targets and commands the answers depend on (include/game/sound.h) */
#define TARGET_DRV 0
#define TARGET_SE 4
#define TARGET_STRM 5
#define DRV_ALLOC_BUFFER 0x30000
#define SE_DMA_WAIT 0x800
#define SE_TRANSFER 0x900
#define SE_ALLOC_HEAP 0xA00
#define SE_QUEUE 0x1100
#define STRM_INIT 0x30000
#define STRM_CLOSE 0x40000
#define STRM_OPEN 0x03020000 /* channel, first sector, buffer bytes */
#define STRM_GET_STATUS 0x03030000
#define STRM_CLOSE_FILE 0x03040000
#define STRM_SET_MODE 0x03060000 /* channel, loop */
#define STRM_STOP 0x03070000
#define STRM_SET_VOLUME 0x03090000 /* channel, left, right */

/* SE_QUEUE's commands (Se_QueueCommand): a count, then each command's byte and its argument bytes */
#define QUEUE_KEY_ON 1 /* voice, port, two parameters, loop and channel (Se_PlayVoice) */
#define QUEUE_KEY_ON_ARGS 5
#define QUEUE_KEY_OFF 2
#define QUEUE_KEY_OFF_ARGS 2

#define SPU_HEAP_IOP_BYTES 0x4000 /* Se_UploadBank's chunks (se_dma.c) */

int sceSifAllocIopHeap(int size);

static int32_t arg(const void *send, int ssize, int i) {
    int32_t value = 0;

    if (send != NULL && (i + 1) * 4 <= ssize) {
        memcpy(&value, (const uint8_t *)send + i * 4, 4);
    }
    return value;
}

/* SE_QUEUE: the voice map Se_ParseVoiceMap reads, a count and then voice, port, SPU bit for each key-on. Each
   sound is given no SPU voice (bit -1), so the game sees it end at once. */
static void voice_map(const uint8_t *queue, int ssize, uint8_t *reply, int rsize) {
    int at = 1, written = 1, count = 0;
    int commands = ssize > 0 ? queue[0] : 0;

    for (int i = 0; i < commands && at < ssize; i++) {
        uint8_t command = queue[at++];
        int args = command == QUEUE_KEY_ON ? QUEUE_KEY_ON_ARGS : command == QUEUE_KEY_OFF ? QUEUE_KEY_OFF_ARGS : -1;

        if (args < 0 || at + args > ssize) {
            PORT_TODO("the sound driver: an SE queue command it does not know");
            break;
        }
        if (command == QUEUE_KEY_ON && written + 3 <= rsize) {
            reply[written++] = queue[at];     /* voice */
            reply[written++] = queue[at + 1]; /* port */
            reply[written++] = 0xFF;          /* no SPU voice */
            count++;
        }
        at += args;
    }
    if (rsize > 0) {
        reply[0] = (uint8_t)count;
    }
}

/* The stream channel's commands: the music stream plays them. */
static int32_t answer_stream(uint32_t cmd, const void *send, int ssize) {
    switch (cmd) {
    case STRM_GET_STATUS:
        return 1; /* the stream is ready (and Strm_Update applies its fades) */
    case STRM_OPEN:
        return music_stream_open((uint32_t)arg(send, ssize, 1));
    case STRM_SET_MODE:
        music_stream_set_loop(arg(send, ssize, 1) != 0);
        return 1;
    case STRM_SET_VOLUME:
        music_stream_set_volume(arg(send, ssize, 1), arg(send, ssize, 2));
        return 1;
    case STRM_STOP:
    case STRM_CLOSE_FILE:
    case STRM_CLOSE:
    case STRM_INIT:
        music_stream_close();
        return 1;
    }
    return 0;
}

static int32_t answer(uint32_t target, uint32_t cmd, const void *send, int ssize) {
    if (target == TARGET_STRM) {
        return answer_stream(cmd, send, ssize);
    }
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
    uint32_t target = fno >> 28, cmd = fno & 0x0FFFFFFFu;
    int32_t reply;

    if (target == TARGET_SE && cmd == SE_QUEUE) {
        if (recv != NULL) {
            voice_map(send, ssize, recv, rsize);
        }
        return;
    }
    reply = answer(target, cmd, send, ssize);
    if (recv != NULL && rsize >= 4) {
        memcpy(recv, &reply, 4);
    }
}

void port_sound_driver_init(void) {
    port_iop_register(0x101A, serve);
}
