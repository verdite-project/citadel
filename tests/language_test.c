/* Game language, catalogue coverage and caption boundaries. No disc or graphics device. */
#include <stdio.h>
#include <string.h>

#include "port/language.h"
#include "port/platform.h"
#include "subtitles.h"

PortOptions port_options;

static int failures;
#define CHECK(condition) do { if (!(condition)) { \
    printf("FAIL line %d: %s\n", __LINE__, #condition); failures++; \
} } while (0)

static void game_text(void) {
    static const char original[] = "from the disc";
    CHECK(port_book_text(PORT_BOOK_ITEMS, 800, 0, original) == original);
    CHECK(port_area_text(10, 20, original) == original);
    CHECK(port_help_text(10, original) == original);
    port_options.english = 1;
    CHECK(strcmp(port_help_text(10, original), "Use Item") == 0);
    CHECK(strcmp(port_book_text(PORT_BOOK_CREATURES, 22, 0, original), "Galpis") == 0);
    CHECK(strcmp(port_book_text(PORT_BOOK_ITEMS, 22, 0, original), "SSG69 Ammo") == 0);
    CHECK(strcmp(port_book_text(PORT_BOOK_LOCATIONS, 1, 0, original), "Shrine Below the Forest") == 0);
    CHECK(strcmp(port_book_text(PORT_BOOK_ITEMS, 800, 1, original), "Short and\nlightweight blade") == 0);
    CHECK(strcmp(port_area_text(10, 20, original), "The King dwells\nin his dark tower") == 0);
    CHECK(strcmp(port_area_text(150, 12, original), "The cursed.....") == 0);
    CHECK(port_book_text(PORT_BOOK_ITEMS, -1, 0, original) == original);
    CHECK(port_book_text(PORT_BOOK_LOCATIONS, 16, 1, original) == original);
    CHECK(port_book_text((PortBook)99, 1, 1, original) == original);
    CHECK(port_help_text(128, original) == original); /* original copyright line */
    CHECK(port_help_text(-1, original) == original);
    CHECK(port_area_text(9, 1020, original) == original);
    CHECK(port_area_text(-1, 1, original) == original);
    CHECK(port_area_text(11, 999, original) == original);

    int counts[] = {68, 605, 15};
    for (int book = 0; book < 3; ++book) {
        int n = 0;
        for (int i = 0; i < 1024; ++i) {
            const char *name = port_book_text((PortBook)book, i, 0, NULL);
            const char *desc = port_book_text((PortBook)book, i, 1, NULL);
            CHECK((name == NULL) == (desc == NULL));
            if (name) ++n;
        }
        CHECK(n == counts[book]);
    }
    int help = 0, lines = 0;
    for (int i = 0; i < 1000; ++i) {
        if (port_help_text(i, NULL)) ++help;
        for (int area = 0; area <= 150; ++area) {
            if (port_area_text(area, i, NULL)) ++lines;
        }
    }
    CHECK(help == 93);
    CHECK(lines == 213);
    port_options.english = 0;
    CHECK(port_help_text(10, original) == original);
    port_options.english_disc = 1;
    CHECK(port_english());
}

static int caption(MovieSubtitles *s, unsigned picture) {
    static uint8_t pixels[448][640][4];
    memset(pixels, 0x80, sizeof(pixels));
    movie_subtitles_draw(s, picture, &pixels[0][0][0], 640, 448);
    int ink = 0;
    for (int y = 0; y < 448; ++y) {
        for (int x = 0; x < 640; ++x) {
            const uint8_t *p = pixels[y][x];
            if (p[3] != 0x80 || ((x < 8 || x >= 632 || y < 396) && p[0] != 0x80)) return -1;
            if (p[0] > 0x80) ++ink;
        }
    }
    return ink;
}

static void movie_text(void) {
    MovieSubtitles *s = movie_subtitles_open("cdrom0:\\TARGET\\OPENING.PSS;1");
    CHECK(s != NULL);
    CHECK(caption(s, 59) == 0);
    int first = caption(s, 60);
    CHECK(first > 500);
    CHECK(caption(s, 329) == first);
    CHECK(caption(s, 330) != first);
    CHECK(caption(s, 989) > 500);
    CHECK(caption(s, 990) == 0);
    movie_subtitles_close(s);
    s = movie_subtitles_open("TARGET/PROLOGUE.PSS");
    CHECK(caption(s, 89) == 0);
    CHECK(caption(s, 90) > 500);
    CHECK(caption(s, 1799) > 500);
    CHECK(caption(s, 1800) == 0);
    movie_subtitles_close(s);
    CHECK(movie_subtitles_open("ENDING.PSS") == NULL);
    CHECK(caption(NULL, 120) == 0);
}

int main(void) {
    game_text();
    movie_text();
    return failures != 0;
}
