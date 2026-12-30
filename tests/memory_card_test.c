/* The memory card (port/sdk/libmc.c) and loads: a write under way is known (a file open for writing, or the save menu
   between its files) until it ends, and a file being read is let go. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __linux__
#include <unistd.h>
#endif

#include "port/memory_card.h"
#include "port/platform.h"
#include "port/savestate.h"
#include "port/settings.h"
#include "sdk/libmc.h"

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static uint64_t vblank = 100;

uint64_t port_script_vblank(void) {
    return vblank;
}

PortOptions port_options;

const char *port_saves_dir(void) {
    return "memory_card_test_saves";
}

void port_log(const char *fmt, ...) {
    (void)fmt;
}

_Noreturn void port_fatal(const char *file, int line, const char *fmt, ...) {
    fprintf(stderr, "%s:%d: fatal: %s\n", file, line, fmt);
    exit(2);
}

static int result(void) {
    int value = -100;

    CHECK(sceMcSync(0, NULL, &value) == 1);
    return value;
}

int main(void) {
    char name[] = "/loads_test", data[4] = "abc", back[4] = "";
    int fd;

    CHECK(sceMcInit() == 0);
    CHECK(!port_mc_write_under_way());

    /* open for writing: under way until it is closed */
    sceMcOpen(0, 0, name, 0x203);
    fd = result();
    CHECK(fd >= 0);
    CHECK(port_mc_write_under_way());
    vblank += 1000;
    CHECK(port_mc_write_under_way());
    sceMcWrite(fd, data, 4);
    CHECK(result() == 4);
    sceMcClose(fd);
    CHECK(result() == 0);
    CHECK(!port_mc_write_under_way());

    /* open for reading: no write, and a load closes it */
    sceMcOpen(0, 0, name, 1);
    fd = result();
    CHECK(fd >= 0);
    CHECK(!port_mc_write_under_way());
    CHECK(port_mc_state_busy() != NULL);
    port_mc_let_go();
    CHECK(port_mc_state_busy() == NULL);

    /* what was written is whole */
    sceMcOpen(0, 0, name, 1);
    fd = result();
    sceMcRead(fd, back, 4);
    CHECK(result() == 4 && memcmp(back, data, 4) == 0);
    sceMcClose(fd);
    CHECK(result() == 0);
    sceMcDelete(0, 0, name);
    CHECK(result() == 0);

    {
        char save[] = "/whole_test", seen[8] = "", old_text[5] = "old!", new_text[5] = "new";
        const char *left = "memory_card_test_saves/mc0/whole_test.citadel-new";
        sceMcTblGetDir entries[4];
        struct stat info;
        FILE *file;

        sceMcOpen(0, 0, save, 0x203);
        fd = result();
        sceMcWrite(fd, old_text, 4);
        CHECK(result() == 4);
        sceMcClose(fd);
        CHECK(result() == 0);

        /* a write cut short leaves the old save, and the file beside it is not the game's to see */
        sceMcOpen(0, 0, save, 3);
        fd = result();
        sceMcWrite(fd, new_text, 3);
        CHECK(result() == 3);
        sceMcGetDir(0, 0, "/whole_test*", 0, 4, entries);
        CHECK(result() == 1);
        port_mc_let_go();
        CHECK(stat(left, &info) != 0);
        sceMcOpen(0, 0, save, 1);
        fd = result();
        sceMcRead(fd, seen, 8);
        CHECK(result() == 4 && memcmp(seen, "old!", 4) == 0);
        sceMcClose(fd);
        CHECK(result() == 0);

        /* a crash's left-over does not stand in the way; what is not written over is kept, as on the card */
        file = fopen(left, "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            CHECK(fputs("left by a crash", file) >= 0);
            CHECK(fclose(file) == 0);
        }
        sceMcOpen(0, 0, save, 3);
        fd = result();
        CHECK(fd >= 0);
        sceMcWrite(fd, new_text, 3);
        CHECK(result() == 3);
        sceMcClose(fd);
        CHECK(result() == 0);
        sceMcOpen(0, 0, save, 1);
        fd = result();
        sceMcRead(fd, seen, 8);
        CHECK(result() == 4 && memcmp(seen, "new!", 4) == 0);
        sceMcClose(fd);
        CHECK(result() == 0);
        sceMcDelete(0, 0, save);
        CHECK(result() == 0);

#ifdef __linux__
        /* a full disk: the save fails, and the old one is there */
        sceMcOpen(0, 0, save, 0x203);
        fd = result();
        sceMcWrite(fd, old_text, 4);
        CHECK(result() == 4);
        sceMcClose(fd);
        CHECK(result() == 0);
        CHECK(symlink("/dev/full", left) == 0);
        sceMcOpen(0, 0, save, 3);
        fd = result();
        if (fd >= 0) {
            sceMcWrite(fd, new_text, 3);
            (void)result();
            sceMcClose(fd);
            CHECK(result() < 0);
        }
        sceMcOpen(0, 0, save, 1);
        fd = result();
        memset(seen, 0, sizeof(seen));
        sceMcRead(fd, seen, 8);
        CHECK(result() == 4 && memcmp(seen, "old!", 4) == 0);
        sceMcClose(fd);
        CHECK(result() == 0);
        sceMcDelete(0, 0, save);
        CHECK(result() == 0);
#endif
    }

    /* the save menu says so at each frame of a save: under way between its files too, and over soon after the last */
    port_mc_writing();
    CHECK(port_mc_write_under_way());
    vblank += 2;
    CHECK(port_mc_write_under_way());
    port_mc_writing();
    vblank += PORT_MC_WRITE_VBLANKS;
    CHECK(port_mc_write_under_way());
    vblank += 1;
    CHECK(!port_mc_write_under_way());

    if (failures == 0) {
        printf("memory_card: ok\n");
    }
    return failures != 0;
}
