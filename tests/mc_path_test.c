/* Memory card paths (port/sdk/mc_path.c): names the game gives, made into card and host paths, and the names
   refused (they come from save data, which is outside the program). */
#include <stdio.h>
#include <string.h>

#include "port/mc_path.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

static int card_is(const char *dir, const char *name, const char *want) {
    char out[MC_PATH_MAX];

    return mc_card_path(dir, name, out, sizeof(out)) && strcmp(out, want) == 0;
}

static int refused(const char *dir, const char *name) {
    char out[MC_PATH_MAX];

    return !mc_card_path(dir, name, out, sizeof(out));
}

int main(void) {
    char out[MC_PATH_MAX];
    char small[8];
    char long_name[MC_PATH_MAX + 10];

    CHECK(card_is("/", "/BISLPS-25217STA/STA00", "/BISLPS-25217STA/STA00"));
    CHECK(card_is("/", "BISLPS-25217STA", "/BISLPS-25217STA"));
    CHECK(card_is("/BISLPS-25217STA", "icon.sys", "/BISLPS-25217STA/icon.sys"));
    CHECK(card_is("/BISLPS-25217STA", "/other", "/other"));
    CHECK(card_is("/", "/", "/"));
    CHECK(card_is("/a", ".", "/a"));
    CHECK(card_is("/", "//a//./b/", "/a/b"));
    CHECK(card_is("/", "/BISLPS-25217STA*", "/BISLPS-25217STA*"));

    CHECK(refused("/", "/../etc/passwd"));
    CHECK(refused("/", "a/../../b"));
    CHECK(refused("/", "a\\b"));
    CHECK(refused("/", "c:x"));
    CHECK(refused("/", "a\nb"));
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK(refused("/", long_name));
    CHECK(!mc_card_path("/", "/abcdefghij", small, sizeof(small)));

    CHECK(mc_host_path("saves/mc0", "/BISLPS-25217STA/STA00", out, sizeof(out)) &&
          strcmp(out, "saves/mc0/BISLPS-25217STA/STA00") == 0);
    CHECK(mc_host_path("saves/mc0", "/", out, sizeof(out)) && strcmp(out, "saves/mc0") == 0);
    CHECK(!mc_host_path("saves/mc0", "/abc", small, sizeof(small)));

    CHECK(mc_name_matches("BISLPS-25217STA*", "BISLPS-25217STA00"));
    CHECK(mc_name_matches("BISLPS-25217STA*", "BISLPS-25217STA"));
    CHECK(!mc_name_matches("BISLPS-25217STA*", "BISLPS-25217ST"));
    CHECK(mc_name_matches("*", "icon.sys"));
    CHECK(mc_name_matches("*", ""));
    CHECK(mc_name_matches("a?c", "abc"));
    CHECK(!mc_name_matches("a?c", "ac"));
    CHECK(mc_name_matches("*.sys", "icon.sys"));
    CHECK(mc_name_matches("a*b*c", "aXbYbZc"));
    CHECK(!mc_name_matches("a*b*c", "aXbYbZ"));
    CHECK(!mc_name_matches("abc", "abcd"));
    CHECK(!mc_name_matches("", "a"));

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    puts("mc_path: ok");
    return 0;
}
