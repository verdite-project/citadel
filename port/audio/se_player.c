/* The sound effects (port/include/port/se_player.h). A slot plays its sequence's notes, each on a line of its own
   that starts at its time: the line decodes the sample's ADPCM blocks from the SPU's memory as it goes, follows the
   blocks' loop flags as the SPU does, and is resampled to 48 kHz by linear interpolation. A stopped slot fades out
   over a few milliseconds rather than cutting off. The effects line is fed every vblank, silence included, and held a
   margin ahead of the device (port/include/port/audio_feed.h); the menu's line is topped up to its margin at each
   call, on the device's clock. */
#include <string.h>

#include "port/game_speed.h"
#include "port/audio_feed.h"
#include "port/audio_out.h"
#include "port/iop.h"
#include "port/platform.h"
#include "port/se_bank.h"
#include "port/se_player.h"
#include "port/savestate.h"
#include "port/spu_adpcm.h"

#define FULL_VOLUME 0x3FFF
#define FULL_CHANNEL_VOLUME 0x7F
#define PITCH_ONE 0x100
#define VBLANK_HZ_X100 5994 /* NTSC: 59.94 vblanks a second */
#define FADE_FRAMES 128     /* the fade of a stopped slot, about 2.7 ms */
/* the menu's line, topped up to this at each call: a vblank's call in play, the window's every 60th of a second or
   so (with its picture) while a menu holds the game */
#define MENU_TARGET_FRAMES (AUDIO_OUT_RATE_HZ * 70 / 1000)
#define FRAC_ONE 65536u

typedef struct {
    SeNote note;
    uint32_t start_frame; /* frames into the slot's sound */
    int started, ended;
    SpuAdpcmReader reader;
    int16_t s0, s1; /* the samples either side of the play position */
    uint32_t frac;  /* how far from s0 to s1, in 65536ths */
} Line;

typedef struct {
    int active, repeat;
    uint32_t set, seq;
    Line lines[SE_BANK_MAX_NOTES];
    size_t line_count;
    uint32_t frame; /* frames played since the sequence (re)started */
    int volume_l, volume_r, pitch;
    int percent; /* the player's volume for this sound (se_player_set_percent) */
    int fading; /* frames of fade left, while stopping */
} Slot;

typedef struct {
    uint32_t bd_spu, hd_iop, sq_iop;
    int has_samples, has_sequences;
    int volume;
    Slot slots[SE_PLAYER_SLOTS];
} Channel;

static uint8_t spu_ram[SE_PLAYER_SPU_RAM_BYTES];
static Channel channels[SE_PLAYER_CHANNELS];
static int master_volume = FULL_VOLUME;
static int volumes_set; /* the channel volumes start full */
static uint32_t vblank_remainder; /* of AUDIO_OUT_RATE_HZ * 100 / VBLANK_HZ_X100 */
static AudioFeed effects_feed;

/* The player menu's sounds: slots of their own, each with its channel (whose bank and volume it plays at) */
typedef struct {
    Slot slot;
    int channel;
    uint32_t started; /* a count of starts: the oldest gives its slot up */
} MenuSlot;

static MenuSlot menu_slots[SE_PLAYER_MENU_SLOTS];
static uint32_t menu_starts;
static uint32_t menu_remainder; /* of AUDIO_OUT_RATE_HZ / 60, with no output */

static int valid_channel(int channel) {
    return channel >= 0 && channel < SE_PLAYER_CHANNELS;
}

static int valid_slot(int channel, int slot) {
    return valid_channel(channel) && slot >= 0 && slot < SE_PLAYER_SLOTS;
}

static void start_volumes(void) {
    if (!volumes_set) {
        for (int i = 0; i < SE_PLAYER_CHANNELS; i++) {
            channels[i].volume = FULL_CHANNEL_VOLUME;
        }
        volumes_set = 1;
    }
}

uint32_t se_player_load_samples(uint32_t iop_src, uint32_t spu_dst, uint32_t bytes) {
    if (iop_src > IOP_RAM_SIZE || bytes > IOP_RAM_SIZE - iop_src || spu_dst > SE_PLAYER_SPU_RAM_BYTES ||
        bytes > SE_PLAYER_SPU_RAM_BYTES - spu_dst) {
        port_log("sound effects: a sample transfer past memory's end (IOP 0x%x, SPU 0x%x, %u bytes)", iop_src,
                 spu_dst, bytes);
        return 0;
    }
    memcpy(spu_ram + spu_dst, port_iop_ram() + iop_src, bytes);
    return (bytes + 0x3F) & ~0x3Fu;
}

void se_player_set_samples(int channel, uint32_t bd_spu_addr, uint32_t hd_iop_addr) {
    if (valid_channel(channel)) {
        channels[channel].bd_spu = bd_spu_addr;
        channels[channel].hd_iop = hd_iop_addr;
        channels[channel].has_samples = 1;
    }
}

void se_player_set_sequences(int channel, uint32_t sq_iop_addr) {
    if (valid_channel(channel)) {
        channels[channel].sq_iop = sq_iop_addr;
        channels[channel].has_sequences = 1;
    }
}

static SeBankFile iop_file(uint32_t address) {
    SeBankFile file = {NULL, 0};

    if (address < IOP_RAM_SIZE) {
        file.bytes = port_iop_ram() + address;
        file.size = IOP_RAM_SIZE - address;
    }
    return file;
}

static void line_start(Line *line, uint32_t bd_spu) {
    uint64_t address = (uint64_t)bd_spu + line->note.bd_offset;

    line->started = 1;
    line->frac = 0;
    line->s0 = line->s1 = 0;
    spu_adpcm_reader_start(&line->reader, spu_ram, sizeof(spu_ram),
                           address > SE_PLAYER_SPU_RAM_BYTES ? SE_PLAYER_SPU_RAM_BYTES : (size_t)address);
    line->ended =
        !spu_adpcm_reader_take(&line->reader, &line->s0) || !spu_adpcm_reader_take(&line->reader, &line->s1);
}

static void slot_restart(Slot *slot) {
    slot->frame = 0;
    for (size_t i = 0; i < slot->line_count; i++) {
        slot->lines[i].started = slot->lines[i].ended = 0;
    }
}

/* The notes of a sound of the channel's bank: how many (0: no such sound, or the bank is not there) */
static size_t channel_notes(int channel, uint32_t set, uint32_t seq, SeNote *notes) {
    const Channel *ch;

    if (!valid_channel(channel) || !channels[channel].has_samples || !channels[channel].has_sequences) {
        return 0;
    }
    ch = &channels[channel];
    return se_bank_notes(iop_file(ch->sq_iop), iop_file(ch->hd_iop), set, seq, notes, SE_BANK_MAX_NOTES);
}

/* A slot set to play the notes from their start */
static void slot_fill(Slot *slot, uint32_t set, uint32_t seq, int repeat, const SeNote *notes, size_t count) {
    memset(slot, 0, sizeof(*slot));
    slot->active = 1;
    slot->repeat = repeat;
    slot->set = set;
    slot->seq = seq;
    slot->volume_l = slot->volume_r = FULL_VOLUME;
    slot->pitch = PITCH_ONE;
    slot->percent = 100;
    slot->line_count = count;
    for (size_t n = 0; n < count; n++) {
        slot->lines[n].note = notes[n];
        slot->lines[n].start_frame = (uint32_t)((uint64_t)notes[n].start_ms * AUDIO_OUT_RATE_HZ / 1000);
    }
}

int se_player_start(int channel, uint32_t set, uint32_t seq, int repeat) {
    SeNote notes[SE_BANK_MAX_NOTES];
    size_t count = channel_notes(channel, set, seq, notes);

    if (count == 0) {
        return SE_PLAYER_NO_SLOT;
    }
    for (int i = 0; i < SE_PLAYER_SLOTS; i++) {
        Slot *slot = &channels[channel].slots[i];

        if (!slot->active) {
            slot_fill(slot, set, seq, repeat, notes, count);
            return i;
        }
    }
    return SE_PLAYER_NO_SLOT;
}

void se_player_stop(int channel, int slot) {
    if (valid_slot(channel, slot) && channels[channel].slots[slot].active && !channels[channel].slots[slot].fading) {
        channels[channel].slots[slot].fading = FADE_FRAMES;
    }
}

void se_player_stop_channel(int channel) {
    for (int i = 0; i < SE_PLAYER_SLOTS; i++) {
        se_player_stop(channel, i);
    }
}

void se_player_stop_all(void) {
    for (int i = 0; i < SE_PLAYER_CHANNELS; i++) {
        se_player_stop_channel(i);
    }
}

static int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

void se_player_set_voice(int channel, int slot, int volume_l, int volume_r, int pitch) {
    if (valid_slot(channel, slot)) {
        Slot *s = &channels[channel].slots[slot];

        s->volume_l = clamp(volume_l, 0, FULL_VOLUME);
        s->volume_r = clamp(volume_r, 0, FULL_VOLUME);
        s->pitch = clamp(pitch, 0, 16 * PITCH_ONE); /* 0: the sound stands still, as on the SPU */
    }
}

void se_player_set_percent(int channel, int slot, int percent) {
    if (valid_slot(channel, slot)) {
        channels[channel].slots[slot].percent = clamp(percent, 0, 100);
    }
}

void se_player_set_master_volume(int volume) {
    master_volume = clamp(volume, 0, FULL_VOLUME);
}

void se_player_set_channel_volume(int channel, int volume) {
    start_volumes();
    if (valid_channel(channel)) {
        channels[channel].volume = clamp(volume, 0, FULL_CHANNEL_VOLUME);
    }
}

uint32_t se_player_playing(int channel) {
    uint32_t bits = 0;

    if (!valid_channel(channel)) {
        return 0;
    }
    for (int i = 0; i < SE_PLAYER_SLOTS; i++) {
        bits |= (uint32_t)(channels[channel].slots[i].active != 0) << i;
    }
    return bits;
}

/* Mixes `frames` frames of a line into mix (left and right in turn) at the given gains (in 2^-28ths), from the slot's
   frame `from`. */
static void mix_line(Line *line, uint32_t from, size_t frames, uint32_t step, int64_t gain_l, int64_t gain_r,
                     int32_t *mix) {
    for (size_t i = 0; i < frames && !line->ended; i++) {
        int32_t sample;

        if (from + (uint64_t)i < line->start_frame) {
            continue;
        }
        sample = line->s0 + (int32_t)(((int64_t)(line->s1 - line->s0) * line->frac) >> 16);
        mix[2 * i] += (int32_t)(sample * gain_l >> 28);
        mix[2 * i + 1] += (int32_t)(sample * gain_r >> 28);
        line->frac += step;
        while (line->frac >= FRAC_ONE && !line->ended) {
            line->frac -= FRAC_ONE;
            line->s0 = line->s1;
            line->ended = !spu_adpcm_reader_take(&line->reader, &line->s1);
        }
    }
}

/* Plays `frames` frames of a slot into mix; ends the slot when its sound has. */
static void mix_slot(const Channel *ch, Slot *slot, size_t frames, int32_t *mix) {
    int all_ended = 1;
    /* each gain: note volume x slot volume x channel volume x master volume, as a fraction in 2^-28ths */
    int64_t common = (int64_t)ch->volume * master_volume * (1 << 14) / FULL_CHANNEL_VOLUME / FULL_VOLUME *
                     slot->percent / 100;

    for (size_t i = 0; i < slot->line_count; i++) {
        Line *line = &slot->lines[i];
        uint32_t step = (uint32_t)((uint64_t)line->note.rate_hz * (uint32_t)slot->pitch * FRAC_ONE / PITCH_ONE /
                                   AUDIO_OUT_RATE_HZ);
        int64_t gain_l = common * line->note.volume_l / FULL_VOLUME * slot->volume_l * (1 << 14) / FULL_VOLUME;
        int64_t gain_r = common * line->note.volume_r / FULL_VOLUME * slot->volume_r * (1 << 14) / FULL_VOLUME;

        if (!line->started && slot->frame + frames > line->start_frame) {
            line_start(line, ch->bd_spu);
        }
        if (line->started) {
            mix_line(line, slot->frame, frames, step, gain_l, gain_r, mix);
        }
        all_ended &= line->started && line->ended;
    }
    slot->frame += (uint32_t)frames;
    if (all_ended) {
        if (slot->repeat) {
            slot_restart(slot);
        } else {
            slot->active = 0;
        }
    }
}

/* A stopping slot's fade over the frames just mixed for it (in its own buffer). */
static void fade(Slot *slot, int32_t *own, size_t frames) {
    for (size_t i = 0; i < frames; i++) {
        int left = slot->fading > 0 ? slot->fading - 1 : 0;

        own[2 * i] = own[2 * i] * left / FADE_FRAMES;
        own[2 * i + 1] = own[2 * i + 1] * left / FADE_FRAMES;
        slot->fading = left;
    }
    if (slot->fading == 0) {
        slot->active = 0;
    }
}

void se_player_vblank(void) {
    enum { MAX_FRAMES = AUDIO_OUT_RATE_HZ / 50 + 1 };
    static int32_t mix[2 * MAX_FRAMES], own[2 * MAX_FRAMES];
    static int16_t out[2 * MAX_FRAMES];
    /* (the host's share of a vblank: at a game speed the sound keeps its own, port/include/port/game_speed.h) */
    size_t frames = port_game_speed_audio_frames(AUDIO_OUT_RATE_HZ, VBLANK_HZ_X100, port_game_speed_now_q(),
                                                 &vblank_remainder);

    start_volumes();
    memset(mix, 0, frames * 2 * sizeof(mix[0]));
    for (int c = 0; c < SE_PLAYER_CHANNELS; c++) {
        for (int s = 0; s < SE_PLAYER_SLOTS; s++) {
            Slot *slot = &channels[c].slots[s];

            if (!slot->active) {
                continue;
            }
            memset(own, 0, frames * 2 * sizeof(own[0]));
            mix_slot(&channels[c], slot, frames, own);
            if (slot->fading > 0) {
                fade(slot, own, frames);
            }
            for (size_t i = 0; i < frames * 2; i++) {
                mix[i] += own[i];
            }
        }
    }
    se_player_menu_mix();
    for (size_t i = 0; i < frames * 2; i++) {
        out[i] = (int16_t)clamp(mix[i], -32768, 32767);
    }
    /* (silence too: the line never runs dry while the game runs, so its margin holds) */
    audio_feed_put(&effects_feed, AUDIO_LINE_EFFECTS, out, frames);
}

/* ---- The player menu's sounds ------------------------------------------------------------------------------------ */
int se_player_start_menu(int channel, uint32_t set, uint32_t seq, int volume_l, int volume_r) {
    SeNote notes[SE_BANK_MAX_NOTES];
    size_t count = channel_notes(channel, set, seq, notes);
    MenuSlot *chosen = &menu_slots[0];

    if (count == 0) {
        return 0;
    }
    for (int i = 0; i < SE_PLAYER_MENU_SLOTS; i++) {
        MenuSlot *m = &menu_slots[i];

        if (!m->slot.active) {
            chosen = m;
            break;
        }
        if (m->started < chosen->started) {
            chosen = m; /* (all busy: the oldest) */
        }
    }
    slot_fill(&chosen->slot, set, seq, 0, notes, count);
    chosen->slot.volume_l = clamp(volume_l, 0, FULL_VOLUME);
    chosen->slot.volume_r = clamp(volume_r, 0, FULL_VOLUME);
    chosen->channel = channel;
    chosen->started = ++menu_starts;
    return 1;
}

void se_player_menu_mix(void) {
    enum { MAX_FRAMES = MENU_TARGET_FRAMES };
    static int32_t mix[2 * MAX_FRAMES];
    static int16_t out[2 * MAX_FRAMES];
    size_t frames, queued;
    int any = 0;

    start_volumes(); /* (as the vblank's mix: a menu may sound before the game's first) */
    if (port_audio_out_is_open()) {
        /* what the device played since the last call, and the margin back whole if it ran dry: however often this is
           called (each vblank in play, the window's loop while a menu holds the game), the line plays on unbroken */
        queued = port_audio_out_queued_frames(AUDIO_LINE_MENU);
        frames = queued < MENU_TARGET_FRAMES ? MENU_TARGET_FRAMES - queued : 0;
    } else {
        menu_remainder += AUDIO_OUT_RATE_HZ;
        frames = menu_remainder / 60;
        menu_remainder %= 60;
    }
    memset(mix, 0, frames * 2 * sizeof(mix[0]));
    for (int i = 0; i < SE_PLAYER_MENU_SLOTS; i++) {
        MenuSlot *m = &menu_slots[i];

        if (m->slot.active && valid_channel(m->channel)) {
            any = 1;
            mix_slot(&channels[m->channel], &m->slot, frames, mix);
        }
    }
    if (!any || !port_audio_out_is_open()) {
        return; /* (nothing to play: the line runs dry, and the next sound starts it again with its margin) */
    }
    for (size_t i = 0; i < frames * 2; i++) {
        out[i] = (int16_t)clamp(mix[i], -32768, 32767);
    }
    port_audio_out_put(AUDIO_LINE_MENU, out, frames);
}

/* (a save state, port_sound_state) the sound RAM, the channels and where each plays */
void se_player_state(PortStateIo *io) {
    PORT_STATE(io, spu_ram);
    PORT_STATE(io, channels);
    PORT_STATE(io, master_volume);
    PORT_STATE(io, volumes_set);
    PORT_STATE(io, vblank_remainder);
}
