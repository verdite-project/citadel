/* The data folder (port/include/port/data_dir.h), as Holyland's port/platform/data_dir.c: the folder is the first
   rule of the table whose variable is set. */
#include "port/data_dir.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#endif

typedef enum { ANY_SYSTEM, WINDOWS_ONLY, POSIX_ONLY } RuleSystem;

typedef struct {
    RuleSystem system;
    const char *variable; /* NULL: always applies */
    const char *format;   /* the path, from the variable's value */
} Rule;

static const Rule data_rules[] = {
    {ANY_SYSTEM, "STA_DATA_DIR", "%s"},
    {WINDOWS_ONLY, "APPDATA", "%s\\citadel"},
    {POSIX_ONLY, "XDG_DATA_HOME", "%s/citadel"},
    {POSIX_ONLY, "HOME", "%s/.local/share/citadel"},
    {ANY_SYSTEM, NULL, "citadel"},
};

/* how deep saves/ is copied: saves/mc0/<a save>/<its files> */
#define COPY_MOST_DEPTH 4
#define PATH_BYTES 1024

static int applies(RuleSystem rule, DataDirSystem system) {
    switch (rule) {
    case WINDOWS_ONLY:
        return system == DATA_DIR_WINDOWS;
    case POSIX_ONLY:
        return system == DATA_DIR_POSIX;
    default:
        return 1;
    }
}

static const char *nonempty(DataDirEnv env, const char *name) {
    const char *value = env(name);

    return value != NULL && *value != 0 ? value : NULL;
}

int data_dir_resolve(DataDirSystem system, DataDirEnv env, char *out, size_t out_size) {
    for (size_t i = 0; i < sizeof(data_rules) / sizeof(data_rules[0]); i++) {
        const char *value = data_rules[i].variable != NULL ? nonempty(env, data_rules[i].variable) : "";
        int n;

        if (!applies(data_rules[i].system, system) || value == NULL) {
            continue;
        }
        n = snprintf(out, out_size, data_rules[i].format, value);
        return n >= 0 && (size_t)n < out_size;
    }
    return 0; /* (not reached: the last rule always applies) */
}

DataDirSystem data_dir_this_system(void) {
#ifdef _WIN32
    return DATA_DIR_WINDOWS;
#else
    return DATA_DIR_POSIX;
#endif
}

static int exists(const char *path) {
    struct stat info;

    return stat(path, &info) == 0;
}

static int is_folder(const char *path) {
    struct stat info;

    return stat(path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFDIR;
}

static int make_folder(const char *path) {
#ifdef _WIN32
    return _mkdir(path) == 0 || (errno == EEXIST && is_folder(path));
#else
    return mkdir(path, 0755) == 0 || (errno == EEXIST && is_folder(path));
#endif
}

/* every folder of `path` made, as mkdir -p; 1, or 0 if one could not be */
int data_dir_make_folders(const char *path) {
    char partial[PATH_BYTES];
    size_t length = strlen(path);

    if (length == 0 || length >= sizeof(partial)) {
        return 0;
    }
    for (size_t i = 1; i <= length; i++) {
        if (path[i] != '/' && path[i] != '\\' && path[i] != 0) {
            continue;
        }
        if (path[i - 1] == ':') {
            continue; /* (C:\) */
        }
        memcpy(partial, path, i);
        partial[i] = 0;
        if (!make_folder(partial)) {
            return 0;
        }
    }
    return 1;
}

/* `folder` + '/' + `name` into `out`; 1, or 0 if it did not fit */
static int join(const char *folder, const char *name, char *out, size_t out_size) {
    int n = snprintf(out, out_size, "%s/%s", folder, name);

    return n >= 0 && (size_t)n < out_size;
}

/* the file `from` copied to `to` (which must not exist); 1 if it was */
static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    FILE *out;
    char buffer[16384];
    size_t got;
    int ok = 1;

    if (in == NULL) {
        return 0;
    }
    out = fopen(to, "wb");
    if (out == NULL) {
        fclose(in);
        return 0;
    }
    do {
        got = fread(buffer, 1, sizeof(buffer), in);
        if (got > 0 && fwrite(buffer, 1, got, out) != got) {
            ok = 0;
        }
    } while (ok && got == sizeof(buffer));
    if (ferror(in)) {
        ok = 0;
    }
    fclose(in);
    if (fclose(out) != 0) {
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "data folder: could not copy %s to %s\n", from, to);
        remove(to);
    }
    return ok;
}

static int copy_tree(const char *from, const char *to, int depth);

/* one entry of a folder being copied: a file copied, a folder copied whole; how many files */
static int copy_entry(const char *from, const char *to, const char *name, int depth) {
    char source[PATH_BYTES], target[PATH_BYTES];

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || !join(from, name, source, sizeof(source)) ||
        !join(to, name, target, sizeof(target)) || exists(target)) {
        return 0;
    }
    if (is_folder(source)) {
        return copy_tree(source, target, depth + 1);
    }
    return copy_file(source, target);
}

/* the folder `from` copied into `to` (made), a file already there kept; how many files were copied */
static int copy_tree(const char *from, const char *to, int depth) {
    int copied = 0;

    if (depth > COPY_MOST_DEPTH || !data_dir_make_folders(to)) {
        return 0;
    }
#ifdef _WIN32
    char pattern[PATH_BYTES];
    WIN32_FIND_DATAA found;
    HANDLE search;

    if (!join(from, "*", pattern, sizeof(pattern))) {
        return 0;
    }
    search = FindFirstFileA(pattern, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        copied += copy_entry(from, to, found.cFileName, depth);
    } while (FindNextFileA(search, &found));
    FindClose(search);
#else
    DIR *folder = opendir(from);
    struct dirent *entry;

    if (folder == NULL) {
        return 0;
    }
    while ((entry = readdir(folder)) != NULL) {
        copied += copy_entry(from, to, entry->d_name, depth);
    }
    closedir(folder);
#endif
    return copied;
}

int data_dir_take_working_folder(DataDirSystem system, DataDirEnv env, const char *working) {
    char data[PATH_BYTES], from[PATH_BYTES], to[PATH_BYTES];
    int copied = 0;

    if (nonempty(env, "STA_DATA_DIR") != NULL || !data_dir_resolve(system, env, data, sizeof(data)) ||
        exists(data)) {
        return 0;
    }
    if (join(working, "settings.json", from, sizeof(from)) && exists(from) && !is_folder(from)) {
        if (data_dir_make_folders(data) && join(data, "settings.json", to, sizeof(to))) {
            copied += copy_file(from, to);
        }
    }
    if (join(working, "saves", from, sizeof(from)) && is_folder(from) && join(data, "saves", to, sizeof(to))) {
        copied += copy_tree(from, to, 1);
    }
    if (copied > 0) {
        fprintf(stderr, "data folder: copied %d file(s) of the working folder's (%s) settings.json and saves/ into %s\n",
                copied, working, data);
    }
    return copied;
}
