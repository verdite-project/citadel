/* A quick save's PC block (port/platform/quick_info.c): packed byte for byte as the file's layout says
   (port/platform/quicksave.c), unpacked back the same, a longer block's rest skipped, a short one refused. */
#include <stdio.h>
#include <string.h>

#include "port/quick_info.h"

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int same(const PortQuickInfo *a, const PortQuickInfo *b) {
    return a->time == b->time && a->area == b->area && a->position[0] == b->position[0] &&
           a->position[1] == b->position[1] && a->position[2] == b->position[2] && a->rotation[0] == b->rotation[0] &&
           a->rotation[1] == b->rotation[1] && a->hp == b->hp && a->hp_max == b->hp_max && a->mp == b->mp &&
           a->mp_max == b->mp_max && a->cunes == b->cunes && a->play_seconds == b->play_seconds &&
           a->order == b->order && a->new_game_plus == b->new_game_plus && a->has_options == b->has_options &&
           memcmp(a->options, b->options, sizeof(a->options)) == 0;
}

int main(void) {
    PortQuickInfo info = {0}, back;
    uint8_t block[PORT_QUICK_INFO_SIZE + 8];

    info.time = 0x0102030405060708ll;
    info.area = 10;
    info.position[0] = -1234.0f;
    info.position[1] = 56.0f;
    info.position[2] = 7.5f;
    info.rotation[0] = -0.25f;
    info.rotation[1] = 3.0f;
    info.hp = 80;
    info.hp_max = 100;
    info.mp = 20;
    info.mp_max = 30;
    info.cunes = 999;
    info.play_seconds = 3723;
    info.order = 7;
    info.new_game_plus = 1;
    info.has_options = 1;
    memset(info.options, 5, sizeof(info.options));
    memset(block, 0xEE, sizeof(block));
    port_quick_info_pack(block, &info);
    /* little-endian whatever the build: time at 0, area at 8, x at 12 (-1234.0f is 0xC49A4000), play seconds at 52 */
    CHECK(block[0] == 0x08 && block[7] == 0x01);
    CHECK(block[8] == 10 && block[9] == 0 && block[10] == 0 && block[11] == 0);
    CHECK(block[12] == 0x00 && block[13] == 0x40 && block[14] == 0x9A && block[15] == 0xC4);
    CHECK(block[52] == (3723 & 0xFF) && block[53] == (3723 >> 8));
    CHECK(block[PORT_QUICK_INFO_SIZE] == 0xEE); /* nothing written past the block */

    port_quick_info_unpack(block, PORT_QUICK_INFO_SIZE, &back);
    CHECK(same(&back, &info));
    /* a later format's longer block: its rest skipped */
    port_quick_info_unpack(block, PORT_QUICK_INFO_SIZE + 8, &back);
    CHECK(same(&back, &info));
    /* a block shorter than any format's: nothing taken */
    port_quick_info_unpack(block, PORT_QUICK_INFO_SIZE_MIN - 1, &back);
    CHECK(back.area == 0 && back.hp == 0 && back.time == 0);

    if (failures != 0) {
        fprintf(stderr, "quick_info_test: %d failed\n", failures);
        return 1;
    }
    printf("quick_info_test: all passed\n");
    return 0;
}
