/* The game's sound driver on the IOP (its own module, RPC server 0x101A), as a stand-in: each command is
   answered as a driver that did it at once would answer, so the game's sound code (src/game/sound) runs its
   state machines to the end. The streamed music plays (port/audio/music_stream.c), and so do the sound effects
   (port/audio/se_player.c), and the areas' music (port/audio/bgm_player.c). Requests are 8 words of arguments (SndDrv_CallArgs); the function number is
   the target in its top 4 bits and the command below (include/game/sound.h). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "port/host.h"
#include "port/bgm_player.h"
#include "port/iop.h"
#include "port/music_stream.h"
#include "port/platform.h"
#include "port/se_player.h"
#include "port/sound_driver.h"
#include "port/savestate.h"
#include "port/volume.h"

/* the targets and commands the answers depend on (include/game/sound.h) */
#define TARGET_DRV 0
#define TARGET_BGM 3
#define TARGET_SE 4
#define TARGET_STRM 5
#define DRV_ALLOC_BUFFER 0x30000
#define SE_SET_VOLUME 0x400 /* the master volume, 0 to 0x3FFF */
#define SE_DMA_WAIT 0x800
#define SE_TRANSFER 0x900   /* channel, 0, IOP source, SPU destination, bytes */
#define SE_ALLOC_HEAP 0xA00
#define SE_DMA_STEP 0xB00   /* IOP destination, bytes: a chunk the EE sent to the heap's buffer, moved there */
#define SE_QUEUE 0x1100
#define SE_SET_CHANNEL 0x10100 /* channel, .bd's SPU address, .hd's IOP address */
#define SE_STOP_GROUP 0x10300  /* channel */
#define SE_UNLOAD 0x10A00      /* channel */
#define SE_BIND_BANK 0x20000   /* channel, .sq's IOP address */
#define SE_UPDATE_STATUS 0x20700 /* replies a word per channel: its slots that play */
#define SE_PORT_VOLUME 0x20A00   /* channel, 0 to 0x7F */
#define SE_EFFECT 0x400800       /* SeEffectAttr: the area's room, a file's "SEEa" chunk */
#define SE_VOICES 0x411C00       /* SeVoiceBatch: each slot's volume and pitch */
#define STRM_INIT 0x30000
#define STRM_CLOSE 0x40000
#define STRM_OPEN 0x03020000 /* channel, first sector, buffer bytes */
#define STRM_GET_STATUS 0x03030000
#define STRM_CLOSE_FILE 0x03040000
#define STRM_SET_MODE 0x03060000 /* channel, loop */
#define STRM_STOP 0x03070000
#define STRM_SET_VOLUME 0x03090000 /* channel, left, right */

#define BGM_INIT 0x10000
#define BGM_RESUME 0x02010000         /* start the tracks set */
#define BGM_STOP 0x02060000
#define BGM_GET_STATUS 0x02070000
#define BGM_SET_VOLUME 0x02080000     /* left, right */
#define BGM_APPLY_VOLUME 0x020A0000   /* two buffer sizes, left, right: and load the tracks set */
#define BGM_SET_TRACK 0x020B0000      /* port, IOP buffer, bytes, rate, buffer size, right, left; PC: the data's EE address */
#define BGM_STOP_AFTER_FADE 0x020E0000
#define BGM_VOLUME_SIDE 0x3FFF        /* a volume's size; 0x4000 marks it inverted, played as it is loud */

/* SE_QUEUE's commands (Se_QueueCommand): a count, then each command's byte and its argument bytes */
#define QUEUE_KEY_ON 1 /* voice, port, set, sequence, repeat << 4 | channel (Se_SetVoiceParams) */
#define QUEUE_KEY_ON_ARGS 5
#define QUEUE_KEY_OFF 2 /* slot, channel (Se_StopVoice) */
#define QUEUE_KEY_OFF_ARGS 2
#define QUEUE_VOLUME 3 /* two bytes the driver gives the synthesizer's volume call; not played */
#define QUEUE_VOLUME_ARGS 2

/* SE_VOICES' batch (SeVoiceBatch): four rows of 63 halfwords, then the count. Row 0 and 1 are the left and right
   volumes (Se_CalcVoiceParam: the volume times the cosine and sine of the pan, 0x100 of 0x800 being the middle; past
   either side one goes negative, which the SPU plays inverted), row 2 the slot << 8 | channel, row 3 the pitch
   (0x100: the sample's rate). */
#define VOICES_ROW 63
#define VOICES_COUNT_AT 0x1F8 /* after the four rows */
#define VOICES_BYTES (VOICES_COUNT_AT + 4)

#define SPU_HEAP_IOP_BYTES 0x4000 /* Se_UploadBank's chunks (se_dma.c) */

int sceSifAllocIopHeap(int size);

static uint32_t heap_buffer; /* SE_ALLOC_HEAP's buffer, where SE_DMA_STEP's chunks are */

static int32_t arg(const void *send, int ssize, int i) {
    int32_t value = 0;

    if (send != NULL && (i + 1) * 4 <= ssize) {
        memcpy(&value, (const uint8_t *)send + i * 4, 4);
    }
    return value;
}

/* The player's volume for the sound a voice's next key-on starts, in percent less 100 (0: as the game makes it) */
static int voice_cut[VOICES_ROW];

void port_sound_scale(int voice, int volume) {
    if (voice >= 0 && voice < VOICES_ROW && volume >= 0 && volume < PORT_VOLUME_COUNT) {
        voice_cut[voice] = port_volumes.percent[volume] - PORT_VOLUME_MOST;
    }
}

/* SE_QUEUE: plays and stops the sounds, and replies the voice map Se_ParseVoiceMap reads: a count and then voice,
   port and slot for each key-on (slot 0xFF: nothing plays, and the game sees the sound end at once). */
static void run_queue(const uint8_t *queue, int ssize, uint8_t *reply, int rsize) {
    int at = 1, written = 1, count = 0;
    int commands = ssize > 0 ? queue[0] : 0;

    for (int i = 0; i < commands && at < ssize; i++) {
        uint8_t command = queue[at++];
        int args = command == QUEUE_KEY_ON    ? QUEUE_KEY_ON_ARGS
                   : command == QUEUE_KEY_OFF ? QUEUE_KEY_OFF_ARGS
                   : command == QUEUE_VOLUME  ? QUEUE_VOLUME_ARGS
                                              : -1;

        if (args < 0 || at + args > ssize) {
            PORT_TODO("the sound driver: an SE queue command it does not know");
            break;
        }
        if (command == QUEUE_KEY_ON && written + 3 <= rsize) {
            const uint8_t *on = &queue[at];

            reply[written++] = on[0]; /* voice */
            reply[written++] = on[1]; /* port */
            const int slot = se_player_start(on[4] & 0x0F, on[2], on[3], on[4] >> 4);

            if (on[0] < VOICES_ROW) {
                se_player_set_percent(on[4] & 0x0F, slot, PORT_VOLUME_MOST + voice_cut[on[0]]);
                voice_cut[on[0]] = 0;
            }
            reply[written++] = (uint8_t)slot;
            count++;
        } else if (command == QUEUE_KEY_OFF) {
            se_player_stop(queue[at + 1], queue[at]);
        }
        at += args;
    }
    if (rsize > 0) {
        reply[0] = (uint8_t)count;
    }
}

/* SE_DMA_STEP: the chunk in the heap's buffer, moved to where the game asked */
static void move_chunk(uint32_t dst, uint32_t bytes) {
    uint8_t *ram = port_iop_ram();

    if (heap_buffer == 0 || bytes > SPU_HEAP_IOP_BYTES || heap_buffer > IOP_RAM_SIZE - SPU_HEAP_IOP_BYTES ||
        dst > IOP_RAM_SIZE || bytes > IOP_RAM_SIZE - dst) {
        port_log("sound effects: a bank chunk the IOP has no room for (0x%x, %u bytes)", dst, bytes);
        return;
    }
    memmove(ram + dst, ram + heap_buffer, bytes);
}

static int16_t halfword(const uint8_t *bytes, int index) {
    int16_t value;

    memcpy(&value, bytes + (size_t)index * 2, 2);
    return value;
}

/* SE_VOICES: each slot's volume and pitch. An inverted side is played as it is loud, not inverted. */
static void set_voices(const uint8_t *batch, int ssize) {
    int32_t count;

    if (ssize < VOICES_BYTES) {
        return;
    }
    memcpy(&count, batch + VOICES_COUNT_AT, 4);
    count = count < 0 ? 0 : count > VOICES_ROW ? VOICES_ROW : count;
    for (int i = 0; i < count; i++) {
        int left = abs(halfword(batch, i)), right = abs(halfword(batch, VOICES_ROW + i));
        int id = (uint16_t)halfword(batch, 2 * VOICES_ROW + i), pitch = halfword(batch, 3 * VOICES_ROW + i);

        se_player_set_voice(id & 0xFF, id >> 8, left, right, pitch);
    }
}

/* SE_EFFECT: the room the effects ring in (libsd's modes; its 0x100 asks for the last tail cut, which is done always) and
   its level on each side, 0 to 0x7FFF. Every map's is the large studio. */
#define EFFECT_MODE 0xFF
#define EFFECT_OFF 0
#define EFFECT_STUDIO_LARGE 4
#define EFFECT_FULL 32767.0f

static void set_effect(const void *send, int ssize) {
    const int mode = arg(send, ssize, 1) & EFFECT_MODE;
    const uint32_t levels = (uint32_t)arg(send, ssize, 2);
    const int left = (int16_t)(levels & 0xFFFF), right = (int16_t)(levels >> 16);

    if (mode != EFFECT_OFF && mode != EFFECT_STUDIO_LARGE) {
        PORT_TODO("the sound driver: a reverb no map of the game has");
    }
    se_player_set_reverb(mode == EFFECT_STUDIO_LARGE ? REVERB_STUDIO_LARGE : REVERB_OFF, (float)left / EFFECT_FULL,
                         (float)right / EFFECT_FULL);
    port_log("sound effects: reverb mode %d, level %d %d", mode, left, right);
}

/* BGM_SET_TRACK: the port's track, copied from EE memory now (the game reuses its buffer for the next port's) */
static int32_t set_bgm_track(const void *send, int ssize) {
    uint32_t bytes = (uint32_t)arg(send, ssize, 2), ee_data = (uint32_t)arg(send, ssize, 7);

    if (ee_data == 0 || bytes > ee_bytes_from(ee_data)) {
        port_log("music: a track outside EE memory (0x%x, %u bytes)", ee_data, bytes);
        return 0;
    }
    port_log("area music: port %d, %u bytes at %u Hz", (int)arg(send, ssize, 0), bytes,
             (unsigned)(arg(send, ssize, 3) & 0xFFFF));
    return bgm_player_set_track(arg(send, ssize, 0), EE_PTR(const uint8_t *, ee_data), bytes, (uint32_t)arg(send, ssize, 3) & 0xFFFF,
                                arg(send, ssize, 6) & BGM_VOLUME_SIDE, arg(send, ssize, 5) & BGM_VOLUME_SIDE);
}

/* The areas' music: the BGM player plays it. */
static int32_t answer_bgm(uint32_t cmd, const void *send, int ssize) {
    switch (cmd) {
    case BGM_INIT:
        return 1;
    case BGM_GET_STATUS:
        return (int32_t)bgm_player_status();
    case BGM_SET_TRACK:
        return set_bgm_track(send, ssize);
    case BGM_APPLY_VOLUME:
        bgm_player_set_volume(arg(send, ssize, 2), arg(send, ssize, 3));
        bgm_player_prepare();
        return 1;
    case BGM_SET_VOLUME:
        bgm_player_set_volume(arg(send, ssize, 0), arg(send, ssize, 1));
        return 1;
    case BGM_RESUME:
        bgm_player_start();
        port_log("area music: %s", bgm_player_status() == BGM_STATUS_PLAYING ? "playing" : "nothing to play");
        return 1;
    case BGM_STOP:
        port_log("area music: stopped");
        bgm_player_stop();
        return 1;
    case BGM_STOP_AFTER_FADE:
        port_log("area music: fading out");
        bgm_player_fade_out();
        return 1;
    default:
        return 0; /* the reverb, the DMA's end */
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
    default:
        return 0;
    }
}

static int32_t answer(uint32_t target, uint32_t cmd, const void *send, int ssize) {
    if (target == TARGET_STRM) {
        return answer_stream(cmd, send, ssize);
    }
    if (target == TARGET_BGM) {
        return answer_bgm(cmd, send, ssize);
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
            return (int32_t)se_player_load_samples((uint32_t)arg(send, ssize, 2), (uint32_t)arg(send, ssize, 3),
                                                   (uint32_t)arg(send, ssize, 4));
        case SE_ALLOC_HEAP:
            heap_buffer = (uint32_t)sceSifAllocIopHeap(SPU_HEAP_IOP_BYTES);
            return (int32_t)heap_buffer;
        case SE_DMA_STEP:
            move_chunk((uint32_t)arg(send, ssize, 0), (uint32_t)arg(send, ssize, 1));
            return 0;
        case SE_SET_CHANNEL:
            se_player_set_samples(arg(send, ssize, 0), (uint32_t)arg(send, ssize, 1), (uint32_t)arg(send, ssize, 2));
            return 0;
        case SE_BIND_BANK:
            se_player_set_sequences(arg(send, ssize, 0), (uint32_t)arg(send, ssize, 1));
            return 0;
        case SE_STOP_GROUP:
        case SE_UNLOAD:
            se_player_stop_channel(arg(send, ssize, 0));
            return 0;
        case SE_SET_VOLUME:
            se_player_set_master_volume(arg(send, ssize, 0));
            return 0;
        case SE_PORT_VOLUME:
            se_player_set_channel_volume(arg(send, ssize, 0), arg(send, ssize, 1));
            return 0;
        case SE_EFFECT:
            set_effect(send, ssize);
            return 1; /* (the game asks each frame until the driver says so) */
        case SE_VOICES:
            set_voices(send, ssize);
            return 0;
        default:
            break;
        }
    }
    return 0;
}

static void serve(uint32_t fno, const void *send, int ssize, void *recv, int rsize) {
    uint32_t target = fno >> 28, cmd = fno & 0x0FFFFFFFu;
    int32_t reply;

    if (target == TARGET_SE && cmd == SE_QUEUE) {
        if (recv != NULL) {
            run_queue(send, ssize, recv, rsize);
        }
        return;
    }
    if (target == TARGET_SE && cmd == SE_UPDATE_STATUS) {
        for (int i = 0; recv != NULL && i < SE_PLAYER_CHANNELS && (i + 1) * 4 <= rsize; i++) {
            uint32_t bits = se_player_playing(i);

            memcpy((uint8_t *)recv + (size_t)i * 4, &bits, 4);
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

/* (a save state) the driver's buffer, the effects, the music and its stream */
void port_sound_state(PortStateIo *io) {
    PORT_STATE(io, heap_buffer);
    se_player_state(io);
    bgm_player_state(io);
    music_stream_state(io);
}
