/* Memory card paths (port/include/port/mc_path.h). */
#include <string.h>

#include "port/mc_path.h"

/* appends text[0..length) to out (of size, holding used bytes); 0 if it does not fit */
static int append(char *out, size_t size, size_t *used, const char *text, size_t length) {
    if (*used + length + 1 > size) {
        return 0;
    }
    memcpy(out + *used, text, length);
    *used += length;
    out[*used] = '\0';
    return 1;
}

/* adds each part of path (split on '/') to out; 0 on a part that is '..' or holds a character not allowed */
static int add_parts(char *out, size_t size, size_t *used, const char *path) {
    while (*path != '\0') {
        size_t length = strcspn(path, "/");

        if (length == 2 && path[0] == '.' && path[1] == '.') {
            return 0;
        }
        for (size_t i = 0; i < length; i++) {
            unsigned char c = (unsigned char)path[i];

            if (c < 0x20 || c == '\\' || c == ':') {
                return 0;
            }
        }
        if (length != 0 && !(length == 1 && path[0] == '.')) {
            if (!append(out, size, used, "/", 1) || !append(out, size, used, path, length)) {
                return 0;
            }
        }
        path += length;
        if (*path == '/') {
            path++;
        }
    }
    return 1;
}

int mc_card_path(const char *current_dir, const char *name, char *out, size_t size) {
    size_t used = 0;

    if (size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (name[0] != '/' && !add_parts(out, size, &used, current_dir)) {
        return 0;
    }
    if (!add_parts(out, size, &used, name)) {
        return 0;
    }
    if (used == 0) {
        return append(out, size, &used, "/", 1);
    }
    return 1;
}

int mc_host_path(const char *card_folder, const char *card_path, char *out, size_t size) {
    size_t used = 0;

    if (size == 0) {
        return 0;
    }
    out[0] = '\0';
    if (strcmp(card_path, "/") == 0) {
        return append(out, size, &used, card_folder, strlen(card_folder));
    }
    return append(out, size, &used, card_folder, strlen(card_folder)) &&
           append(out, size, &used, card_path, strlen(card_path));
}

int mc_name_matches(const char *pattern, const char *name) {
    const char *star = NULL, *resume = NULL;

    /* one star is retried at a time: on a mismatch the last star takes one more character */
    while (*name != '\0') {
        if (*pattern == '*') {
            star = ++pattern;
            resume = name;
        } else if (*pattern == '?' || *pattern == *name) {
            pattern++;
            name++;
        } else if (star != NULL) {
            pattern = star;
            name = ++resume;
        } else {
            return 0;
        }
    }
    while (*pattern == '*') {
        pattern++;
    }
    return *pattern == '\0';
}
