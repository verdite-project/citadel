/* The save slots (port/platform/save_file.c, save_slots.c, save_import.c, save_picture.c): the files' format, the ring
   of three, the save points' numbers, the order of a list, and the saves of before the slots brought in, all in a
   folder of its own under the working one. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <sys/utime.h>
#define utimbuf _utimbuf
#define utime _utime
#else
#include <utime.h>
#endif

#include "port/data_dir.h"
#include "port/platform.h"
#include "port/quick_info.h"
#include "port/save_file.h"
#include "port/save_import.h"
#include "port/save_picture.h"
#include "port/save_slots.h"
#include "port/settings.h"
#include "port/widescreen.h"

#define DATA "save_slots_test_data"
#define CARD DATA "/saves/mc0/BISLPS-25217"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* ---- The host's, for the test ---- */
PortOptions port_options;

void port_log(const char *fmt, ...) {
    (void)fmt;
}
const char *port_data_dir(void) {
    return DATA;
}
const char *port_saves_dir(void) {
    return DATA "/saves";
}
PortShape port_picture_shape(void) {
    return (PortShape){16, 9};
}

/* ---- Helpers ---- */
static uint8_t image[SAVE_FILE_CARD_IMAGE];

static void make_image(int hp, int area) {
    memset(image, 0, sizeof(image));
    memcpy(image, "PCSa", 4);
    image[0x20] = 200;       /* hp_max */
    image[0x24] = (uint8_t)hp;
    image[0x2F] = (uint8_t)area;
    image[0x30] = 0xFE;      /* x -2 */
    image[0x31] = 0xFF;
    image[0xB9] = 5;         /* 1:02:05 played */
    image[0xBA] = 2;
    image[0xBB] = 1;
    for (size_t i = 0x200; i < sizeof(image); i++) {
        image[i] = (uint8_t)(i * 7 + (size_t)hp);
    }
}

static PortQuickInfo info_at(int64_t time, uint32_t order, int hp) {
    PortQuickInfo info;

    memset(&info, 0, sizeof(info));
    info.time = time;
    info.order = order;
    info.hp = hp;
    return info;
}

static void put_save(int slot, int kind, int number, int64_t time, uint32_t order) {
    PortQuickInfo info = info_at(time, order, number + 1);
    char path[512];

    make_image(number + 1, 33);
    CHECK(port_save_path(path, sizeof(path), slot, kind, number, 1));
    CHECK(save_file_write(path, image, sizeof(image), &info));
}

static void write_text(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");

    CHECK(file != NULL);
    if (file != NULL) {
        fputs(text, file);
        fclose(file);
    }
}

static int there(const char *path) {
    struct stat info;

    return stat(path, &info) == 0;
}

static long long size_of(const char *path) {
    struct stat info;

    return stat(path, &info) == 0 ? (long long)info.st_size : -1;
}

static void clean(void) {
    char folder[256];

    for (int slot = 1; slot < 6; slot++) {
        port_save_slot_delete(slot);
    }
    snprintf(folder, sizeof(folder), "%s", CARD);
    port_folder_remove(folder);
    port_folder_remove(DATA "/saves/mc0");
    port_folder_remove(DATA "/saves");
    port_folder_remove(DATA "/quicksaves");
    port_folder_remove(DATA "/automap");
    port_folder_remove(DATA);
}

/* A memory card's file, as Mc_StepWriteChecked's: the size, then blocks of 1024 with a checksum each */
static void write_card(const char *path, const uint8_t *data, size_t size, long long when) {
    FILE *file = fopen(path, "wb");
    uint8_t head[4] = {(uint8_t)size, (uint8_t)(size >> 8), 0, 0};
    size_t at = 0;

    CHECK(file != NULL);
    if (file == NULL) {
        return;
    }
    fwrite(head, 4, 1, file);
    while (at < size) {
        size_t most = at == 0 ? 0x3FB : 0x3FF, part = size - at < most ? size - at : most;
        uint8_t sum = 0;

        for (size_t i = 0; i < part; i++) {
            sum = (uint8_t)(sum + (uint8_t)~data[at + i]);
        }
        fwrite(data + at, 1, part, file);
        fputc(sum, file);
        at += part;
    }
    fputc(1, file);
    while (ftell(file) % 32 != 0) {
        fputc(0, file);
    }
    fclose(file);
    if (when != 0) {
        struct utimbuf times = {(time_t)when, (time_t)when};
        utime(path, &times);
    }
}

/* ---- Checks ---- */
static void check_file(void) {
    static uint8_t back[SAVE_FILE_CARD_IMAGE];
    PortQuickInfo info = info_at(1234567890123ll, 9, 77), read;
    const char *path = DATA "/one.staquick";
    size_t size = 0;
    char beside[128];
    FILE *file;

    CHECK(data_dir_make_folders(DATA));
    make_image(77, 41);
    info.has_options = 1;
    info.options[4] = 0x40;
    info.new_game_plus = 2;
    CHECK(save_file_write(path, image, sizeof(image), &info));
    CHECK(!there(DATA "/one.staquick.part"));
    CHECK(save_file_image_size(path, &size) == NULL && size == sizeof(image));
    CHECK(save_file_read(path, back, sizeof(back), &read) == NULL);
    CHECK(memcmp(back, image, sizeof(image)) == 0);
    CHECK(read.time == info.time && read.order == 9 && read.hp == 77 && read.has_options == 1 &&
          read.options[4] == 0x40 && read.new_game_plus == 2);
    CHECK(save_file_read(path, back, sizeof(back) - 4, &read) != NULL); /* another size than asked */
    /* a byte changed, a file cut short, one that is something else, none: said, never taken */
    file = fopen(path, "r+b");
    fseek(file, 5000, SEEK_SET);
    fputc(image[5000 - 40 - PORT_QUICK_INFO_SIZE] ^ 1, file);
    fclose(file);
    CHECK(save_file_read(path, NULL, 0, &read) != NULL);
    write_text(path, "STAQUICK");
    CHECK(save_file_read(path, NULL, 0, &read) != NULL);
    write_text(path, "a text of no kind that is longer than a header is, and still no save at all");
    CHECK(save_file_read(path, NULL, 0, &read) != NULL);
    remove(path);
    CHECK(save_file_read(path, NULL, 0, &read) != NULL);

    CHECK(save_file_beside(beside, sizeof(beside), "a/q1.staquick", ".stastate") &&
          strcmp(beside, "a/q1.stastate") == 0);
    CHECK(save_file_beside(beside, sizeof(beside), "a/s0001.stasave", ".stathumb") &&
          strcmp(beside, "a/s0001.stathumb") == 0);

    CHECK(save_file_image_info(image, sizeof(image), &read));
    CHECK(read.hp == 77 && read.hp_max == 200 && read.area == 41 && read.position[0] == -2.0f &&
          read.play_seconds == 3725);
}

static void check_ring(void) {
    PortSave *list;
    PortSave of;
    char path[512];
    int count;

    CHECK(port_save_slot_list((int[4]){0}, 4) == 0);
    CHECK(port_save_slot_unused() == 1 && !port_save_slot_has_saves(1));
    for (int i = 0; i < 3; i++) {
        CHECK(port_save_ring_next(1) == i); /* the empty places first */
        put_save(1, PORT_SAVE_QUICK, i, 1000 + i, (uint32_t)i + 1);
    }
    CHECK(port_save_next_order(1) == 4);
    CHECK(port_save_ring_next(1) == 0); /* then the oldest's */
    put_save(1, PORT_SAVE_QUICK, 0, 1002, 4); /* (the same second as q2: the order tells) */
    CHECK(port_save_ring_next(1) == 1);
    count = port_save_list(1, PORT_SAVE_ANY, &list);
    CHECK(count == 3 && list[0].number == 0 && list[1].number == 2 && list[2].number == 1);
    free(list);
    /* a damaged one is written over first, and is never the newest */
    CHECK(port_save_path(path, sizeof(path), 1, PORT_SAVE_QUICK, 2, 0));
    write_text(path, "damaged");
    CHECK(port_save_ring_next(1) == 2);
    count = port_save_list(1, PORT_SAVE_QUICK, &list);
    CHECK(count == 3 && list[port_save_newest(list, count, PORT_SAVE_QUICK)].number == 0);
    CHECK(list[2].number == 2 && list[2].damaged);
    free(list);

    /* the save points' */
    CHECK(port_save_next_number(1) == 1);
    put_save(1, PORT_SAVE_POINT, 1, 1010, 1);
    put_save(1, PORT_SAVE_POINT, 2, 900, 2);
    CHECK(port_save_next_number(1) == 3);
    count = port_save_list(1, PORT_SAVE_ANY, &list);
    CHECK(count == 5 && list[3].kind == PORT_SAVE_POINT && list[3].number == 1 && list[4].number == 2);
    CHECK(port_save_newest(list, count, PORT_SAVE_ANY) == 3);
    free(list);
    CHECK(port_save_delete(1, PORT_SAVE_POINT, 1) && port_save_next_number(1) == 3);

    /* files the program did not name are none of its */
    write_text(DATA "/saves/slot01/quick/q7.staquick", "x");
    write_text(DATA "/saves/slot01/saves/s1.stasave", "x");
    count = port_save_list(1, PORT_SAVE_ANY, &list);
    CHECK(count == 4);
    free(list);

    CHECK(port_save_of_path(DATA "/saves/slot01/quick/q2.staquick", &of) && of.slot == 1 && of.number == 2 &&
          of.kind == PORT_SAVE_QUICK);
    CHECK(port_save_of_path(DATA "\\saves\\slot01\\saves\\s0002.stasave", &of) && of.kind == PORT_SAVE_POINT);
    CHECK(!port_save_of_path("elsewhere/slot01/quick/q2.staquick", &of));
    CHECK(!port_save_of_path(DATA "/quicksaves/quick1.staquick", &of));
}

static void write_name(int slot, const char *name) {
    char path[600];
    FILE *file;

    snprintf(path, sizeof(path), "%s/slot%02d/slot.ini", port_saves_root(), slot);
    file = fopen(path, "w");
    CHECK(file != NULL);
    if (file != NULL) {
        fprintf(file, "name = %s\n", name);
        fclose(file);
    }
}

static void check_slots(void) {
    char name[64];
    int slots[8];

    put_save(3, PORT_SAVE_QUICK, 0, 5000, 1);
    CHECK(port_save_slot_list(slots, 8) == 2 && slots[0] == 1 && slots[1] == 3);
    CHECK(port_save_slot_unused() == 2);
    port_save_slot_name(3, name, sizeof(name));
    CHECK(strcmp(name, "Slot 3") == 0);
    write_name(3, "  A run # with 50%  ");
    port_save_slot_name(3, name, sizeof(name));
    CHECK(strcmp(name, "A run  with 50%") == 0);
    port_save_slot_played(3);
    port_save_slot_name(3, name, sizeof(name));
    CHECK(strcmp(name, "A run  with 50%") == 0);
    write_name(3, "");
    port_save_slot_name(3, name, sizeof(name));
    CHECK(strcmp(name, "Slot 3") == 0);
    CHECK(port_save_slot_delete(3) && port_save_slot_list(slots, 8) == 1);
    CHECK(port_save_slot_delete(3)); /* (none is fine) */
    port_options.save_slot = 0;
    CHECK(port_save_slot() == 1);
    port_save_slot_make_current(4);
    CHECK(port_save_slot() == 4);
    port_options.save_slot = 1;
}

static void put_earlier_quick(int number, long long time) {
    PortQuickInfo info = info_at(time, 0, number + 1);
    char path[256];

    make_image(number + 1, 11);
    snprintf(path, sizeof(path), DATA "/quicksaves/quick%d.staquick", number);
    CHECK(save_file_write(path, image, sizeof(image), &info));
    snprintf(path, sizeof(path), DATA "/quicksaves/quick%d.stastate", number);
    write_text(path, number == 3 ? "state 3" : "state");
}

static void check_import(void) {
    uint8_t options[0xF0] = {0}, marks[8] = {0};
    PortSave *list;
    PortQuickInfo info;
    static uint8_t back[SAVE_FILE_CARD_IMAGE];
    int count;

    clean();
    CHECK(port_save_import() == 0); /* nothing to bring, and nothing made */
    CHECK(port_save_slot_unused() == 1);
    CHECK(data_dir_make_folders(DATA "/quicksaves") && data_dir_make_folders(CARD) &&
          data_dir_make_folders(DATA "/automap"));
    put_earlier_quick(0, 100);
    put_earlier_quick(1, 400);
    put_earlier_quick(3, 300);
    put_earlier_quick(9, 200);
    write_text(DATA "/quicksaves/quick5.staquick", "damaged");
    write_text(DATA "/quicksaves/quick1.staquick.automap", "maps 1");
    make_image(50, 33);
    write_card(CARD "/GAMEDATA0", image, sizeof(image), 2000000);
    make_image(60, 12);
    write_card(CARD "/GAMEDATA2", image, sizeof(image), 1000000);
    write_card(CARD "/GAMEDATA3", image, sizeof(image), 1500000);
    write_card(CARD "/GAMEDATA4", image, sizeof(image), 1600000);
    write_text(CARD "/GAMEDATA5", "damaged");
    marks[4] = 1; /* (cut off as it was written) */
    write_card(CARD "/GAMEDATA7", marks, sizeof(marks), 0);
    options[0x24] = 0x33;
    write_card(CARD "/SYSTEMDATA", options, sizeof(options), 0);
    write_text(DATA "/automap/card0_0.bin", "card maps");
    /* what a crash in the middle leaves is thrown away */
    CHECK(data_dir_make_folders(DATA "/saves/importing/quick"));
    write_text(DATA "/saves/importing/quick/q0.staquick", "half");

    CHECK(port_save_import() == 1);
    CHECK(!there(DATA "/saves/importing"));
    count = port_save_list(1, PORT_SAVE_ANY, &list);
    CHECK(count == 6);
    if (count == 6) {
        CHECK(list[0].info.time == 400 && list[1].info.time == 300 && list[2].info.time == 200);
        CHECK(list[0].number == 2 && list[2].number == 0);
        CHECK(list[3].info.time == 2000000 && list[3].info.hp == 50 && list[3].info.area == 33);
        CHECK(list[4].info.time == 1500000 && list[5].info.time == 1000000 && list[5].number == 1);
        CHECK(list[3].info.has_options && list[3].info.options[4] == 0x33);
    }
    free(list);
    CHECK(size_of(DATA "/saves/slot01/quick/q1.stastate") == 7);
    CHECK(size_of(DATA "/saves/slot01/quick/q2.staquick.automap") == 6);
    CHECK(size_of(DATA "/saves/slot01/saves/s0003.stasave.automap") == 9);
    CHECK(save_file_read(DATA "/saves/slot01/saves/s0003.stasave", back, sizeof(back), &info) == NULL);
    make_image(50, 33);
    CHECK(memcmp(back, image, sizeof(image)) == 0);
    CHECK(port_save_ring_next(1) == 0);

    /* once: not again, also when the slot was deleted, nor when the note beside the slots was lost */
    CHECK(port_save_import() == 0);
    remove(DATA "/saves/imported");
    CHECK(port_save_import() == 0 && there(DATA "/saves/imported"));
    CHECK(port_save_slot_delete(1));
    CHECK(port_save_import() == 0 && port_save_slot_unused() == 1);
    /* the old files are where they were */
    CHECK(there(DATA "/quicksaves/quick0.staquick") && there(CARD "/GAMEDATA0") && there(CARD "/GAMEDATA2"));

    /* slots there already: into one of its own */
    remove(DATA "/saves/imported");
    put_save(1, PORT_SAVE_QUICK, 0, 1, 1);
    CHECK(port_save_import() == 2 && port_save_slot_has_saves(1) && port_save_slot_has_saves(2));
}

static void check_picture(void) {
    static uint32_t rgba[64 * 32];
    static PortSavePicture picture, back;

    port_save_picture_shrink(&picture, rgba, 64, 32, 16, 9);
    CHECK(picture.width == 0); /* black: none */
    memset(rgba, 200, sizeof(rgba));
    port_save_picture_shrink(&picture, rgba, 64, 32, 16, 9);
    CHECK(picture.width == 256 && picture.height == 144 && picture.rgb[0] == 200);
    port_save_picture_shrink(&picture, rgba, 64, 32, 4, 3);
    CHECK(picture.width == 192 && picture.height == 144);
    port_save_picture_shrink(&picture, rgba, 64, 32, 32, 9);
    CHECK(picture.width == 256 && picture.height == 72);

    CHECK(!port_save_picture_wanted());
    port_save_picture_ask(NULL);
    CHECK(port_save_picture_wanted());
    port_save_picture_take(rgba, 64, 32);
    CHECK(!port_save_picture_wanted());
    port_save_picture_write(DATA "/one.stathumb");
    CHECK(port_save_picture_read(DATA "/one.stathumb", &back) && back.width == 256 && back.height == 144 &&
          back.rgb[256 * 144 * 3 - 1] == 200);
    write_text(DATA "/one.stathumb", "STATHUMB and no more");
    CHECK(!port_save_picture_read(DATA "/one.stathumb", &back) && back.width == 0);
    remove(DATA "/one.stathumb");
    port_save_picture_ask(DATA "/two.stathumb");
    port_save_picture_take(rgba, 64, 32);
    CHECK(port_save_picture_read(DATA "/two.stathumb", &back));
}

int main(void) {
    clean();
    check_file();
    check_ring();
    check_slots();
    check_import();
    check_picture();
    clean();
    if (failures != 0) {
        fprintf(stderr, "save_slots_test: %d failed\n", failures);
        return 1;
    }
    printf("save_slots_test: all passed\n");
    return 0;
}
