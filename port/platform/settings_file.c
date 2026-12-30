/* settings.json on the disk (port/include/port/settings_file.h). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "port/file_replace.h"
#include "port/platform.h"
#include "port/settings_file.h"

#define MOST_BYTES ((size_t)64 * 1024)
#define PATH_BYTES 1200

/* the open file's text, the caller's to free; NULL when it is too big or cannot be read whole */
static char *read_whole(FILE *file) {
    char *text = malloc(MOST_BYTES + 1);
    size_t got;

    if (text == NULL) {
        return NULL;
    }
    got = fread(text, 1, MOST_BYTES + 1, file);
    if (got > MOST_BYTES || ferror(file)) {
        free(text);
        return NULL;
    }
    text[got] = '\0';
    return text;
}

/* a text editor's UTF-8 mark, which cJSON does not skip, taken off the start */
static void drop_utf8_mark(char *text) {
    if (strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
        memmove(text, text + 3, strlen(text + 3) + 1);
    }
}

static int is_object(const char *text) {
    cJSON *json = cJSON_Parse(text);
    int object = cJSON_IsObject(json);

    cJSON_Delete(json);
    return object;
}

static int set_aside(const char *path) {
    char aside[PATH_BYTES];
    int n = snprintf(aside, sizeof(aside), "%s.bad", path);

    if (n < 0 || (size_t)n >= sizeof(aside) || !port_replace_file(path, aside)) {
        port_log("settings: %s is broken and cannot be moved aside: the defaults, and nothing is saved", path);
        return 0;
    }
    port_log("settings: %s is broken: moved to %s, and the defaults are used", path, aside);
    return 1;
}

PortSettingsFile port_settings_file_read(const char *path) {
    PortSettingsFile none = {PORT_SETTINGS_FILE_NONE, NULL};
    PortSettingsFile locked = {PORT_SETTINGS_FILE_LOCKED, NULL};
    FILE *file = fopen(path, "rb");
    char *text;

    if (file == NULL) {
        if (errno == ENOENT) {
            return none;
        }
        port_log("settings: %s cannot be opened: the defaults, and nothing is saved", path);
        return locked;
    }
    text = read_whole(file);
    fclose(file); /* (only read: nothing to lose) */
    if (text == NULL) {
        port_log("settings: %s cannot be read whole: the defaults, and nothing is saved", path);
        return locked;
    }
    drop_utf8_mark(text);
    if (is_object(text)) {
        return (PortSettingsFile){PORT_SETTINGS_FILE_READ, text};
    }
    if (text[strspn(text, " \t\r\n")] == '\0') {
        free(text);
        return none; /* (emptied by hand, or by a crash as it was written: no text to keep) */
    }
    free(text);
    return set_aside(path) ? none : locked;
}

int port_settings_file_write(const char *path, const char *text) {
    char temporary[PATH_BYTES];
    int n = snprintf(temporary, sizeof(temporary), "%s.new", path);
    FILE *file;
    int ok;

    if (n < 0 || (size_t)n >= sizeof(temporary)) {
        return 0;
    }
    file = fopen(temporary, "wb");
    if (file == NULL) {
        return 0;
    }
    ok = fputs(text, file) >= 0 && fputc('\n', file) != EOF;
    ok = fclose(file) == 0 && ok; /* (a full disk may first show at the close) */
    ok = ok && port_replace_file(temporary, path);
    if (!ok) {
        remove(temporary);
    }
    return ok;
}
