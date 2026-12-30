/* port/platform/settings_file.c: a missing, empty, whole, marked, broken, too big and unreadable settings.json, and
   writes that work and fail. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/settings_file.h"

#define PATH "settings_file_test.json"
#define BAD PATH ".bad"
#define NEW PATH ".new"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

void port_log(const char *fmt, ...) {
    (void)fmt;
}

static void put(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");

    CHECK(file != NULL);
    if (file != NULL) {
        CHECK(fputs(text, file) >= 0);
        CHECK(fclose(file) == 0);
    }
}

/* the file holds exactly `text`; NULL: there is no file */
static int holds(const char *path, const char *text) {
    char buffer[128] = "";
    FILE *file = fopen(path, "rb");
    size_t n;

    if (file == NULL || text == NULL) {
        if (file != NULL) {
            fclose(file);
        }
        return file == NULL && text == NULL;
    }
    n = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);
    return n == strlen(text) && memcmp(buffer, text, n) == 0;
}

static int reads(PortSettingsFileState state, const char *text) {
    PortSettingsFile file = port_settings_file_read(PATH);
    int ok = file.state == state && (text == NULL ? file.text == NULL : file.text != NULL && strcmp(file.text, text) == 0);

    free(file.text);
    return ok;
}

int main(void) {
    remove(PATH);
    remove(BAD);
    remove(NEW);

    CHECK(reads(PORT_SETTINGS_FILE_NONE, NULL));
    put(PATH, " \r\n");
    CHECK(reads(PORT_SETTINGS_FILE_NONE, NULL));
    CHECK(holds(BAD, NULL));
    put(PATH, "{\"scale\": 2}");
    CHECK(reads(PORT_SETTINGS_FILE_READ, "{\"scale\": 2}"));
    put(PATH, "\xEF\xBB\xBF{\"scale\": 2}");
    CHECK(reads(PORT_SETTINGS_FILE_READ, "{\"scale\": 2}"));

    /* a broken one is kept beside, in place of an older one */
    put(BAD, "older");
    put(PATH, "{\"scale\": 2");
    CHECK(reads(PORT_SETTINGS_FILE_NONE, NULL));
    CHECK(holds(PATH, NULL) && holds(BAD, "{\"scale\": 2"));
    put(PATH, "[1]");
    CHECK(reads(PORT_SETTINGS_FILE_NONE, NULL));
    CHECK(holds(BAD, "[1]"));

    /* too big to be settings: left where it is */
    {
        FILE *file = fopen(PATH, "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            CHECK(fprintf(file, "%70000s", "x") == 70000);
            CHECK(fclose(file) == 0);
        }
        CHECK(reads(PORT_SETTINGS_FILE_LOCKED, NULL));
        CHECK(!holds(PATH, NULL));
    }

    CHECK(port_settings_file_write(PATH, "{}"));
    CHECK(holds(PATH, "{}\n") && holds(NEW, NULL));
    CHECK(!port_settings_file_write("no_such_folder/settings.json", "{}"));
    CHECK(holds(PATH, "{}\n"));

    remove(PATH);
    remove(BAD);
    if (failures == 0) {
        printf("settings_file: ok\n");
    }
    return failures != 0;
}
