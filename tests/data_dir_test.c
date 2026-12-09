/* port/platform/data_dir.c: the data folder's rules, and the working folder's files taken into it once */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#define rmdir _rmdir
#else
#include <unistd.h>
#define make_dir(path) mkdir(path, 0755)
#endif

#include "port/data_dir.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

/* the environment a check gives: name=value pairs, NULL-ended */
static const char *const *env_table;

static const char *table_env(const char *name) {
    for (const char *const *e = env_table; e != NULL && e[0] != NULL; e += 2) {
        if (strcmp(e[0], name) == 0) {
            return e[1];
        }
    }
    return NULL;
}

static const char *resolved(DataDirSystem system, const char *const *env) {
    static char out[256];

    env_table = env;
    if (!data_dir_resolve(system, table_env, out, sizeof(out))) {
        return "(did not fit)";
    }
    return out;
}

static void check_rules(void) {
    const char *const none[] = {NULL};
    const char *const home[] = {"HOME", "/home/p", NULL};
    const char *const xdg[] = {"HOME", "/home/p", "XDG_DATA_HOME", "/x", NULL};
    const char *const empty_xdg[] = {"HOME", "/home/p", "XDG_DATA_HOME", "", NULL};
    const char *const given[] = {"STA_DATA_DIR", "/given", "HOME", "/home/p", "APPDATA", "C:\\A", NULL};
    const char *const windows[] = {"APPDATA", "C:\\Users\\p\\AppData\\Roaming", "HOME", "/home/p", NULL};

    CHECK(strcmp(resolved(DATA_DIR_POSIX, home), "/home/p/.local/share/citadel") == 0);
    CHECK(strcmp(resolved(DATA_DIR_POSIX, xdg), "/x/citadel") == 0);
    CHECK(strcmp(resolved(DATA_DIR_POSIX, empty_xdg), "/home/p/.local/share/citadel") == 0); /* (empty: unset) */
    CHECK(strcmp(resolved(DATA_DIR_POSIX, given), "/given") == 0);
    CHECK(strcmp(resolved(DATA_DIR_WINDOWS, given), "/given") == 0);
    CHECK(strcmp(resolved(DATA_DIR_WINDOWS, windows), "C:\\Users\\p\\AppData\\Roaming\\citadel") == 0);
    CHECK(strcmp(resolved(DATA_DIR_POSIX, windows), "/home/p/.local/share/citadel") == 0); /* (APPDATA: Windows') */
    CHECK(strcmp(resolved(DATA_DIR_POSIX, none), "citadel") == 0);
    CHECK(strcmp(resolved(DATA_DIR_WINDOWS, none), "citadel") == 0);

    /* too long for the caller's room: 0 */
    {
        char small[8];

        env_table = home;
        CHECK(data_dir_resolve(DATA_DIR_POSIX, table_env, small, sizeof(small)) == 0);
    }
}

static void write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");

    CHECK(f != NULL);
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static int file_is(const char *path, const char *text) {
    char got[64] = {0};
    FILE *f = fopen(path, "rb");
    size_t n;

    if (f == NULL) {
        return 0;
    }
    n = fread(got, 1, sizeof(got) - 1, f);
    fclose(f);
    got[n] = 0;
    return strcmp(got, text) == 0;
}

static int exists(const char *path) {
    struct stat info;

    return stat(path, &info) == 0;
}

/* the working folder's files copied once, under a temporary root `root` */
static void check_take(const char *root) {
    char working[512], data_home[512], path[600];
    const char *env[] = {"HOME", "/nowhere", "XDG_DATA_HOME", data_home, NULL};

    snprintf(working, sizeof(working), "%s/work", root);
    snprintf(data_home, sizeof(data_home), "%s/share", root);
    CHECK(make_dir(working) == 0);
    snprintf(path, sizeof(path), "%s/saves", working);
    CHECK(make_dir(path) == 0);
    snprintf(path, sizeof(path), "%s/saves/mc0", working);
    CHECK(make_dir(path) == 0);
    snprintf(path, sizeof(path), "%s/saves/mc0/BISLPS", working);
    CHECK(make_dir(path) == 0);
    snprintf(path, sizeof(path), "%s/saves/mc0/BISLPS/save", working);
    write_text(path, "save bytes");
    snprintf(path, sizeof(path), "%s/settings.json", working);
    write_text(path, "{\"scale\": 2}");

    env_table = env;
    CHECK(data_dir_take_working_folder(DATA_DIR_POSIX, table_env, working) == 2);
    snprintf(path, sizeof(path), "%s/citadel/settings.json", data_home);
    CHECK(file_is(path, "{\"scale\": 2}"));
    snprintf(path, sizeof(path), "%s/citadel/saves/mc0/BISLPS/save", data_home);
    CHECK(file_is(path, "save bytes"));
    snprintf(path, sizeof(path), "%s/saves/mc0/BISLPS/save", working);
    CHECK(file_is(path, "save bytes")); /* (copied, not moved) */

    /* the data folder there now: never again, nothing replaced */
    snprintf(path, sizeof(path), "%s/settings.json", working);
    write_text(path, "{\"scale\": 3}");
    CHECK(data_dir_take_working_folder(DATA_DIR_POSIX, table_env, working) == 0);
    snprintf(path, sizeof(path), "%s/citadel/settings.json", data_home);
    CHECK(file_is(path, "{\"scale\": 2}"));

    /* STA_DATA_DIR given: nothing */
    {
        char given[512];
        const char *given_env[] = {"STA_DATA_DIR", given, NULL};

        snprintf(given, sizeof(given), "%s/given", root);
        env_table = given_env;
        CHECK(data_dir_take_working_folder(DATA_DIR_POSIX, table_env, working) == 0);
        CHECK(!exists(given));
    }
}

/* the files and folders check_take made, removed (deepest first) */
static void remove_made(const char *root) {
    static const char *const made[] = {
        "work/saves/mc0/BISLPS/save", "work/saves/mc0/BISLPS", "work/saves/mc0", "work/saves", "work/settings.json",
        "work", "share/citadel/saves/mc0/BISLPS/save", "share/citadel/saves/mc0/BISLPS", "share/citadel/saves/mc0",
        "share/citadel/saves", "share/citadel/settings.json", "share/citadel", "share", ""};
    char path[600];

    for (size_t i = 0; i < sizeof(made) / sizeof(made[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", root, made[i]);
        if (remove(path) != 0 && rmdir(path) != 0) {
            fprintf(stderr, "(left behind: %s)\n", path);
        }
    }
}

int main(int argc, char **argv) {
    char root[512];

    check_rules();
    /* a fresh folder under the build's for the file checks (ctest runs in the build folder) */
    snprintf(root, sizeof(root), "data_dir_test.%ld", (long)time(NULL));
    if (argc > 1) {
        snprintf(root, sizeof(root), "%s", argv[1]);
    }
    if (make_dir(root) != 0) {
        fprintf(stderr, "cannot make %s\n", root);
        return 1;
    }
    check_take(root);
    remove_made(root);
    if (failures > 0) {
        fprintf(stderr, "data_dir: %d check(s) failed\n", failures);
        return 1;
    }
    printf("data_dir: all passed\n");
    return 0;
}
