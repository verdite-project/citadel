/* The movies on the PC (port/include/port/movie.h). The file is read from the disc a few sectors at a time and
   split into its streams (port/movie/pss.c): the video goes to the MPEG-2 decoder (port/movie/mpeg2.c) as it asks
   for it, the sound (an ADS stream, port/include/port/ads.h) waits in a ring until the output takes it. Pictures
   are shown in display order, as libmpeg gives them (a B picture at once, an I or P picture when the next
   reference comes, the last one at the end), each for two vblanks (30 a second), uploaded to the GS's frame
   buffer at 0 by an IMAGE transfer on PATH3. */
#include <stdlib.h>
#include <string.h>

#include "mpeg2.h"
#include "subtitles.h"
#include "port/language.h"
#include "port/ads.h"
#include "port/audio_out.h"
#include "port/host.h"
#include "port/movie.h"
#include "port/screen_pass.h"
#include "port/platform.h"
#include "port/pss.h"
#include "port/quicksave.h"
#include "port/savestate.h"

#define SECTOR_BYTES 2048
#define READ_SECTORS 16
#define INPUT_BYTES (READ_SECTORS * SECTOR_BYTES + 0x10000 + 16) /* a read, and a whole packet carried over */
#define VIDEO_RING_BYTES 0x40000
#define AUDIO_RING_BYTES 0x100000 /* about 5 s */
#define AUDIO_HEADER_BYTES 0x28
#define AUDIO_LEAD_FRAMES (AUDIO_OUT_RATE_HZ * 15 / 100)
#define AUDIO_AHEAD_BYTES ((size_t)AUDIO_LEAD_FRAMES * 4 * 2)
#define MAX_PACKET_BYTES 0x10006 /* a PES packet's length field is 16 bits */
#define VBLANKS_PER_PICTURE 2
#define VOLUME_FULL 0x3FFF

#define GS_BITBLTBUF 0x50
#define GS_TRXPOS 0x51
#define GS_TRXREG 0x52
#define GS_TRXDIR 0x53
#define GIF_PACKED_AD 0xEull
#define GIF_FLG_IMAGE 2ull
#define GIF_MAX_NLOOP 0x7FFF
#define GIF_PATH3 3

/* A byte ring. */
typedef struct {
    uint8_t *bytes;
    size_t capacity, read, count;
} Ring;

typedef struct {
    /* the file */
    uint32_t next_lsn, sectors_left;
    uint8_t input[INPUT_BYTES];
    size_t input_at, input_end;
    int input_done; /* the end code, the file's end, bad data or a failed read */

    /* the streams */
    Ring video, audio;
    uint8_t audio_header[AUDIO_HEADER_BYTES];
    size_t audio_header_bytes;
    int audio_ok;
    int audio_dropped; /* said once */
    uint32_t audio_interleave;
    int volume;

    Mpeg2Decoder decoder;
    MovieSubtitles *subtitles;
    unsigned picture;
    uint8_t *rgba;     /* a picture, row by row */
    uint8_t *transfer; /* the GIF packet that uploads it */
} Player;

static size_t ring_put(Ring *ring, const uint8_t *bytes, size_t size) {
    size_t room = ring->capacity - ring->count;

    if (size > room) {
        size = room;
    }
    for (size_t i = 0; i < size; i++) {
        ring->bytes[(ring->read + ring->count + i) % ring->capacity] = bytes[i];
    }
    ring->count += size;
    return size;
}

static void ring_take(Ring *ring, uint8_t *bytes, size_t size) {
    for (size_t i = 0; i < size; i++) {
        bytes[i] = ring->bytes[(ring->read + i) % ring->capacity];
    }
    ring->read = (ring->read + size) % ring->capacity;
    ring->count -= size;
}

/* ---- The file and its streams ---------------------------------------------------------------- */
static void take_audio(Player *p, const uint8_t *bytes, size_t size) {
    AdsHeader ads;

    if (p->audio_header_bytes < AUDIO_HEADER_BYTES) {
        size_t n = AUDIO_HEADER_BYTES - p->audio_header_bytes;

        n = n < size ? n : size;
        memcpy(p->audio_header + p->audio_header_bytes, bytes, n);
        p->audio_header_bytes += n;
        bytes += n;
        size -= n;
        if (p->audio_header_bytes < AUDIO_HEADER_BYTES) {
            return;
        }
        p->audio_ok = ads_parse_header(p->audio_header, AUDIO_HEADER_BYTES, &ads) && ads.rate_hz == AUDIO_OUT_RATE_HZ;
        if (!p->audio_ok) {
            port_log("movie: its sound is not a 48 kHz 16-bit stereo ADS stream: played without it");
            return;
        }
        p->audio_interleave = ads.interleave_bytes;
    }
    if (!p->audio_ok || !port_audio_out_is_open()) {
        return; /* a headless run: no output to take it */
    }
    if (ring_put(&p->audio, bytes, size) < size && !p->audio_dropped) {
        p->audio_dropped = 1;
        port_log("movie: the sound ran too far ahead of the picture (--fast?); some is dropped");
    }
}

static int read_more(Player *p) {
    uint32_t sectors = p->sectors_left < READ_SECTORS ? p->sectors_left : READ_SECTORS;

    if (sectors == 0) {
        return 0;
    }
    memmove(p->input, p->input + p->input_at, p->input_end - p->input_at);
    p->input_end -= p->input_at;
    p->input_at = 0;
    if (p->input_end + (size_t)sectors * SECTOR_BYTES > sizeof(p->input)) {
        port_log("movie: a packet larger than the program stream allows");
        return 0;
    }
    if (!port_disc_read(p->next_lsn, sectors, p->input + p->input_end)) {
        port_log("movie: the disc could not be read at sector %u", p->next_lsn);
        return 0;
    }
    p->next_lsn += sectors;
    p->sectors_left -= sectors;
    p->input_end += (size_t)sectors * SECTOR_BYTES;
    return 1;
}

/* Moves one packet to its stream; 0 when there are no more. */
static int demux_packet(Player *p) {
    PssPacket packet;

    while (!p->input_done) {
        switch (pss_next_packet(p->input, p->input_end, &p->input_at, &packet)) {
        case PSS_PACKET:
            if (packet.stream_id == PSS_VIDEO_STREAM) {
                if (ring_put(&p->video, packet.payload, packet.size) < packet.size) {
                    PORT_FATAL("movie: the video ring is full"); /* only filled when the decoder needs more */
                }
            } else if (packet.sub_id == PSS_AUDIO_SUB_ID) {
                take_audio(p, packet.payload, packet.size);
            }
            return 1;
        case PSS_NEED_MORE:
            if (!read_more(p)) {
                p->input_done = 1;
            }
            break;
        case PSS_BAD:
            port_log("movie: not a program stream at byte %zu of a read; the movie ends there", p->input_at);
            p->input_done = 1;
            break;
        case PSS_END:
            p->input_done = 1;
            break;
        }
    }
    return 0;
}

/* The decoder's input (Mpeg2ReadQword). After the stream it reads sequence end codes, so the decoder ends. */
static void read_video(void *ctx, uint8_t qword[16]) {
    static const uint8_t sequence_end[4] = {0, 0, 1, 0xB7};
    Player *p = ctx;

    while (p->video.count < 16 && demux_packet(p)) {
    }
    if (p->video.count >= 16) {
        ring_take(&p->video, qword, 16);
        return;
    }
    memset(qword, 0, 16);
    ring_take(&p->video, qword, p->video.count);
    for (int i = 0; i < 4; i++) {
        memcpy(qword + (size_t)i * 4, sequence_end, 4);
    }
}

/* ---- Sound ----------------------------------------------------------------------------------- */
static void pump_audio(Player *p) {
    static uint8_t pair[ADS_MAX_INTERLEAVE * 2];
    static int16_t frames[ADS_MAX_INTERLEAVE];
    size_t pair_bytes = (size_t)p->audio_interleave * 2;

    if (!p->audio_ok || !port_audio_out_is_open()) {
        return;
    }
    /* the sound may come later in the file than the pictures shown with it: read ahead for it, while the video
       ring has room for another packet */
    while (p->audio.count < AUDIO_AHEAD_BYTES && p->video.capacity - p->video.count >= MAX_PACKET_BYTES &&
           demux_packet(p)) {
    }
    while (p->audio.count >= pair_bytes && port_audio_out_queued_frames(AUDIO_LINE_MUSIC) < AUDIO_LEAD_FRAMES) {
        size_t count;

        ring_take(&p->audio, pair, pair_bytes);
        count = ads_deinterleave(pair, p->audio_interleave, frames);
        for (size_t i = 0; i < count * 2; i++) {
            frames[i] = (int16_t)(frames[i] * p->volume / VOLUME_FULL);
        }
        port_audio_out_put(AUDIO_LINE_MUSIC, frames, count);
    }
}

/* ---- Pictures -------------------------------------------------------------------------------- */
static uint8_t clamp_color(int value) {
    return (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
}

/* The IPU's CSC (from Holyland's port/sdk/libmpeg.c): ITU-R BT.601 with its 8-bit coefficients (in 128ths:
   1.164 0x95, 1.596 0xCC, 0.813 0x68, 0.391 0x32, 2.016 0x102), alpha 0x80. Two adjacent pixels share chroma. */
static void convert_line(uint8_t *out, const uint8_t *luma, const uint8_t *cb, const uint8_t *cr, int width) {
    for (int x = 0; x < width; x += 2) {
        int blue = cb[x / 2] - 128;
        int red = cr[x / 2] - 128;
        int r = 0xCC * red + 64;
        int g = -0x68 * red - 0x32 * blue + 64;
        int b = 0x102 * blue + 64;

        for (int i = 0; i < 2; i++) {
            int y = luma[x + i];
            int lum = 0x95 * (y > 16 ? y - 16 : 0);

            out[0] = clamp_color((lum + r) >> 7);
            out[1] = clamp_color((lum + g) >> 7);
            out[2] = clamp_color((lum + b) >> 7);
            out[3] = 0x80;
            out += 4;
        }
    }
}

static uint8_t *put_ad(uint8_t *out, uint64_t value, uint64_t reg) {
    memcpy(out, &value, 8);
    memcpy(out + 8, &reg, 8);
    return out + 16;
}

static uint8_t *put_tag(uint8_t *out, uint64_t nloop, int eop, uint64_t flg, uint64_t nreg, uint64_t regs) {
    uint64_t tag = nloop | ((uint64_t)eop << 15) | (flg << 58) | (nreg << 60);

    return put_ad(out, tag, regs);
}

/* Shows a picture: converts it and uploads it to the frame buffer at 0, as wide as it is. */
static void show(Player *p, int index) {
    const Mpeg2Decoder *d = &p->decoder;
    const Mpeg2Frame *frame = d->frames[index];
    int stride = d->mb_width * 16;
    size_t qwords = (size_t)d->width * (size_t)d->height * 4 / 16;
    uint8_t *out = p->transfer;
    const uint8_t *pixels = p->rgba;

    for (int y = 0; y < d->height; y++) {
        size_t chroma = (size_t)(y / 2) * (size_t)(stride / 2);

        convert_line(p->rgba + (size_t)y * (size_t)d->width * 4, frame->y + (size_t)y * (size_t)stride,
                     frame->cb + chroma, frame->cr + chroma, d->width);
    }
    if (port_english()) {
        movie_subtitles_draw(p->subtitles, p->picture, p->rgba, d->width, d->height);
    }
    p->picture++;
    if (port_screen_movie(pixels, d->width, d->height)) {
        return;
    }
    out = put_tag(out, 4, 0, 0, 1, GIF_PACKED_AD);
    out = put_ad(out, (uint64_t)((d->width + 63) / 64) << 48, GS_BITBLTBUF); /* DBP 0, PSMCT32 */
    out = put_ad(out, 0, GS_TRXPOS);
    out = put_ad(out, (uint64_t)d->width | ((uint64_t)d->height << 32), GS_TRXREG);
    out = put_ad(out, 0, GS_TRXDIR); /* host to local */
    while (qwords != 0) {
        size_t n = qwords < GIF_MAX_NLOOP ? qwords : GIF_MAX_NLOOP;

        out = put_tag(out, n, n == qwords, GIF_FLG_IMAGE, 0, 0);
        memcpy(out, pixels, n * 16);
        out += n * 16;
        pixels += n * 16;
        qwords -= n;
    }
    port_gs_gif(GIF_PATH3, p->transfer, (size_t)(out - p->transfer));
}

/* Shows a picture for its two vblanks, feeding the sound; 1 when the player asks to stop, or when a quick load waits
   for the movie's end (only where the game has no start point to load from: port/platform/quicksave.c). */
static int present(Player *p, int index, int (*cancel)(void)) {
    show(p, index);
    for (int i = 0; i < VBLANKS_PER_PICTURE; i++) {
        port_vsync();
        pump_audio(p);
    }
    return (cancel != NULL && cancel()) || port_quick_load_waits();
}

/* ---- The player ------------------------------------------------------------------------------ */
static PortMovieResult play(Player *p, int (*cancel)(void)) {
    Mpeg2Decoder *d = &p->decoder;

    for (;;) {
        int type = mpeg2_next_picture(d);
        int shown;

        if (type == 0) {
            /* the sequence end: the reference held is the last picture */
            if (d->backward >= 0 && present(p, d->backward, cancel)) {
                return PORT_MOVIE_CANCELLED;
            }
            return PORT_MOVIE_ENDED;
        }
        shown = type == MPEG2_B ? -1 : d->backward;
        mpeg2_decode_picture(d);
        if (type == MPEG2_B) {
            shown = d->current;
        }
        if (shown >= 0 && present(p, shown, cancel)) {
            return PORT_MOVIE_CANCELLED;
        }
    }
}

static int open_file(Player *p, const char *path) {
    uint32_t lsn, size;

    if (!port_disc_find(path, &lsn, &size)) {
        port_log("movie: %s is not on the disc", path);
        return 0;
    }
    p->next_lsn = lsn;
    p->sectors_left = (size + SECTOR_BYTES - 1) / SECTOR_BYTES;
    return 1;
}

static void free_player(Player *p) {
    movie_subtitles_close(p->subtitles);
    mpeg2_free(&p->decoder);
    free(p->video.bytes);
    free(p->audio.bytes);
    free(p->rgba);
    free(p->transfer);
    free(p);
}

/* the movie playing, or NULL (port_movie_state_busy): its decoder and its buffers are the host's, not in a state */
static Player *playing;

const char *port_movie_state_busy(void) {
    return playing != NULL ? "a movie is playing" : NULL;
}

int port_movie_playing(void) {
    return playing != NULL;
}

/* what a movie leaves behind, at its end or in the middle */
static void end_movie(Player *p) {
    playing = NULL;
    port_audio_out_clear(AUDIO_LINE_MUSIC);
    free_player(p);
}

void port_movie_let_go(void) {
    if (playing != NULL) {
        port_log("movie: ended by a load");
        end_movie(playing);
    }
}

PortMovieResult port_movie_play(const char *path, int (*cancel)(void), int volume) {
    size_t picture_bytes = (size_t)MPEG2_MAX_WIDTH * MPEG2_MAX_HEIGHT * 4;
    size_t transfer_bytes = (size_t)5 * 16 + picture_bytes + (picture_bytes / 16 / GIF_MAX_NLOOP + 1) * 16;
    Player *p = calloc(1, sizeof(*p));
    PortMovieResult result;

    if (p == NULL) {
        port_log("movie: no memory for the player");
        return PORT_MOVIE_FAILED;
    }
    p->video.capacity = VIDEO_RING_BYTES;
    p->video.bytes = malloc(VIDEO_RING_BYTES);
    p->audio.capacity = AUDIO_RING_BYTES;
    p->audio.bytes = malloc(AUDIO_RING_BYTES);
    p->rgba = malloc(picture_bytes);
    p->transfer = malloc(transfer_bytes);
    p->volume = volume < 0 ? 0 : volume > VOLUME_FULL ? VOLUME_FULL : volume;
    if (p->video.bytes == NULL || p->audio.bytes == NULL || p->rgba == NULL || p->transfer == NULL) {
        port_log("movie: no memory for the player");
        free_player(p);
        return PORT_MOVIE_FAILED;
    }
    if (!open_file(p, path)) {
        free_player(p);
        return PORT_MOVIE_FAILED;
    }
    if (!port_options.english_disc) {
        p->subtitles = movie_subtitles_open(path);
    }
    mpeg2_init(&p->decoder, read_video, p);
    port_log("movie: %s", path);
    playing = p;
    result = play(p, cancel);
    end_movie(p);
    return result;
}
