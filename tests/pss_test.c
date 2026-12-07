/* PSS movie files (port/movie/pss.c): packets found through pack headers and padding, partial input, bad input. */
#include <stdio.h>
#include <string.h>

#include "port/pss.h"

static int failures;

#define CHECK(cond)                                                                                                \
    do {                                                                                                           \
        if (!(cond)) {                                                                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                             \
            failures++;                                                                                            \
        }                                                                                                          \
    } while (0)

/* a pack header with 2 stuffing bytes, a system header, a video packet, padding, the sound, the end code */
static const uint8_t stream[] = {
    0, 0, 1, 0xBA, 0x44, 0, 4, 0, 4, 1, 1, 0x89, 0xC3, 0xFA, 0xFF, 0xFF,    /* pack (stuffing 2) */
    0, 0, 1, 0xBB, 0, 3, 1, 2, 3,                                           /* system header */
    0, 0, 1, 0xE0, 0, 8, 0x81, 0x80, 2, 0xAA, 0xBB, 0x10, 0x20, 0x30,       /* video: 3 payload bytes */
    0, 0, 1, 0xBE, 0, 2, 0xFF, 0xFF,                                        /* padding */
    0, 0, 1, 0xBD, 0, 10, 0x81, 0x00, 0, 0xFF, 0xA0, 0, 0, 0x53, 0x53, 0x68, /* sound: sub id, "SSh" */
    0, 0, 1, 0xB9};

int main(void) {
    PssPacket packet;
    size_t at = 0;

    CHECK(pss_next_packet(stream, sizeof(stream), &at, &packet) == PSS_PACKET);
    CHECK(packet.stream_id == PSS_VIDEO_STREAM && packet.sub_id == 0 && packet.size == 3);
    CHECK(packet.payload[0] == 0x10 && packet.payload[2] == 0x30);
    CHECK(pss_next_packet(stream, sizeof(stream), &at, &packet) == PSS_PACKET);
    CHECK(packet.stream_id == PSS_PRIVATE_STREAM && packet.sub_id == PSS_AUDIO_SUB_ID && packet.size == 3);
    CHECK(memcmp(packet.payload, "SSh", 3) == 0);
    CHECK(pss_next_packet(stream, sizeof(stream), &at, &packet) == PSS_END);
    CHECK(at == sizeof(stream));

    /* cut anywhere inside the video packet: more is needed, and *at stays */
    for (size_t cut = 0; cut < 39; cut++) {
        at = 0;
        CHECK(pss_next_packet(stream, cut, &at, &packet) == PSS_NEED_MORE);
        CHECK(at == 0);
    }

    static const uint8_t not_pss[] = {0, 0, 1, 0xB3, 0, 0, 0, 0};
    at = 0;
    CHECK(pss_next_packet(not_pss, sizeof(not_pss), &at, &packet) == PSS_BAD);
    static const uint8_t garbage[] = {1, 2, 3, 4, 5, 6};
    CHECK(pss_next_packet(garbage, sizeof(garbage), &at, &packet) == PSS_BAD);
    /* a PES header longer than its packet */
    static const uint8_t short_pes[] = {0, 0, 1, 0xE0, 0, 3, 0x81, 0x80, 9};
    at = 0;
    CHECK(pss_next_packet(short_pes, sizeof(short_pes), &at, &packet) == PSS_BAD);
    /* a private packet too short for its sub-stream id */
    static const uint8_t short_private[] = {0, 0, 1, 0xBD, 0, 5, 0x81, 0x80, 0, 0xFF, 0xA0};
    at = 0;
    CHECK(pss_next_packet(short_private, sizeof(short_private), &at, &packet) == PSS_BAD);

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("pss: ok");
    return 0;
}
