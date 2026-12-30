/* libmc for the PC port (sdk/libmc.h): memory card 0 in slot 0 as a folder of host files, <--saves>/mc0
   (saves/mc0 by default), a PS2 card of 8 MB, formatted. Directories on the card are folders, files are files.
   Port 1 has no card.

   Each call is accepted (returns 0) and done at once; sceMcSync then gives its result, as libmc's asynchronous
   calls do. Results follow libmc's: 0 or more is success (bytes, a descriptor, entries), -1 a card that is new
   since the last sceMcGetInfo, -2 unformatted, -3 no space, -4 no such file or directory (or one already there,
   for sceMcMkdir), -5 a file that is open or not allowed, -7 too many open files, -10 no card.

   A file opened for writing is written beside its place, "<file>.citadel-new", which starts as a copy of the old one,
   and takes its place when it is closed with every write whole: a crash or a full disk leaves the old save as it was.
   The game never sees such a file. (Holyland's port/platform/save_files.c keeps a .bak of the old save too; here one
   step replaces it, so there is never a moment without a save.)

   Names come from the game's save code and save data, so each is checked (port/sdk/mc_path.c) before it
   becomes a host path. Game's thread only. */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "port/file_replace.h"
#include "port/host.h"
#include "port/mc_path.h"
#include "port/memory_card.h"
#include "port/platform.h"
#include "port/settings.h"
#include "port/savestate.h"
#include "sdk/libmc.h"

#define MC_OK 0
#define MC_NEW_CARD (-1)
#define MC_NO_SPACE (-3)
#define MC_NOT_FOUND (-4)
#define MC_DENIED (-5)
#define MC_TOO_MANY_OPEN (-7)
#define MC_NO_CARD (-10)

#define MC_OPEN_READ 0x1
#define MC_OPEN_WRITE 0x2
#define MC_OPEN_CREATE 0x200

#define MC_TYPE_PS2 2
#define MC_FREE_CLUSTERS 8000 /* of 1 KB: an empty 8 MB card */
#define MC_MAX_OPEN 16

#define MC_NEW_SUFFIX ".citadel-new"

#define MC_ATTR_FILE 0x8497 /* readable, writable, executable, a file, closed, on a PS2 card */
#define MC_ATTR_DIR 0x8427  /* readable, writable, executable, a directory, on a PS2 card */

static char card_folder[MC_PATH_MAX];
static char current_dir[MC_PATH_MAX] = "/";
static int card_seen;     /* sceMcGetInfo told the game about the card (later calls do not say "new") */
static int result_ready;  /* a call is done and sceMcSync has not given its result yet */
static int result_value;
static int result_command;

static struct {
    FILE *file;
    int writes; /* opened for writing: `file` is host_path's MC_NEW_SUFFIX */
    int failed; /* a write fell short: the old file stays */
    char host_path[MC_PATH_MAX];
} open_files[MC_MAX_OPEN];

static uint64_t written_at; /* port_script_vblank when the save menu last said it writes, plus 1 (0: never) */

static int finish(int command, int value) {
    result_command = command;
    result_value = value;
    result_ready = 1;
    return 0;
}

/* mkdir that makes the parents first; 1 when the folder is there */
static int make_folder(const char *path) {
    char partial[MC_PATH_MAX];
    size_t length = strlen(path);

    if (length >= sizeof(partial)) {
        return 0;
    }
    memcpy(partial, path, length + 1);
    for (size_t i = 1; i <= length; i++) {
        if (partial[i] == '/' || partial[i] == '\0') {
            char kept = partial[i];
            int made;

            partial[i] = '\0';
#ifdef _WIN32
            made = _mkdir(partial);
#else
            made = mkdir(partial, 0777);
#endif
            if (made != 0 && errno != EEXIST) {
                return 0;
            }
            partial[i] = kept;
        }
    }
    return 1;
}

static int card_present(int port, int slot) {
    return port == 0 && slot == 0;
}

/* the host path of a name on the card; 0 (and logs) if the name cannot be one */
static int host_path_of(const char *name, char *card_path, char *host_path) {
    if (!mc_card_path(current_dir, name, card_path, MC_PATH_MAX) ||
        !mc_host_path(card_folder, card_path, host_path, MC_PATH_MAX)) {
        port_log("memory card: a name refused: %.64s", name);
        return 0;
    }
    return 1;
}

int sceMcInit(void) {
    const char *saves = port_options.saves != NULL ? port_options.saves : port_saves_dir();
    int n = snprintf(card_folder, sizeof(card_folder), "%s/mc0", saves);

    if (n < 0 || (size_t)n >= sizeof(card_folder)) {
        PORT_FATAL("--saves: the folder's name is too long");
    }
    if (!make_folder(card_folder)) {
        PORT_FATAL("memory card: cannot make the folder %s", card_folder);
    }
    return 0;
}

int sceMcEnd(void) {
    return 0;
}

int sceMcChangeThreadPriority(int level) {
    (void)level;
    return 0;
}

int sceMcGetSlotMax(int port) {
    (void)port;
    return 1;
}

int sceMcGetInfo(int port, int slot, int *type, int *free, int *format) {
    if (!card_present(port, slot)) {
        if (type) {
            *type = 0;
        }
        return finish(1, MC_NO_CARD);
    }
    if (type) {
        *type = MC_TYPE_PS2;
    }
    if (free) {
        *free = MC_FREE_CLUSTERS;
    }
    if (format) {
        *format = 1;
    }
    if (!card_seen) {
        card_seen = 1;
        return finish(1, MC_NEW_CARD);
    }
    return finish(1, MC_OK);
}

int sceMcSync(int mode, int *cmd, int *result) {
    (void)mode;
    if (!result_ready) {
        return -1; /* nothing was running */
    }
    result_ready = 0;
    if (cmd) {
        *cmd = result_command;
    }
    if (result) {
        *result = result_value;
    }
    return 1;
}

static int new_path_of(const char *host_path, char *new_path) {
    int n = snprintf(new_path, MC_PATH_MAX, "%s%s", host_path, MC_NEW_SUFFIX);

    return n > 0 && n < MC_PATH_MAX;
}

static int is_new_file(const char *name) {
    size_t length = strlen(name), suffix = strlen(MC_NEW_SUFFIX);

    return length >= suffix && strcmp(name + length - suffix, MC_NEW_SUFFIX) == 0;
}

/* all of `from` written to `to`, which is left at its start */
static int copy_all(FILE *from, FILE *to) {
    char part[4096];
    size_t got;

    do {
        got = fread(part, 1, sizeof(part), from);
        if (ferror(from) || fwrite(part, 1, got, to) != got) {
            return 0;
        }
    } while (got == sizeof(part));
    return fseek(to, 0, SEEK_SET) == 0;
}

/* the file that will take host_path's place, open, holding what is there now; NULL when it cannot be made */
static FILE *open_new(const char *host_path, int is_there) {
    char new_path[MC_PATH_MAX];
    FILE *old = NULL, *file;
    int ok;

    if (!new_path_of(host_path, new_path)) {
        return NULL;
    }
    if (is_there) {
        old = fopen(host_path, "rb");
        if (old == NULL) {
            return NULL;
        }
    }
    file = fopen(new_path, "w+b");
    ok = file != NULL && (old == NULL || copy_all(old, file));
    if (old != NULL) {
        fclose(old); /* (only read) */
    }
    if (file != NULL && !ok) {
        fclose(file); /* (thrown away) */
        remove(new_path);
        return NULL;
    }
    return file;
}

/* Closes an open file; one that was written takes its place when `keep` and every write was whole, else it goes.
   1 when what was asked is done */
static int close_file(int fd, int keep) {
    FILE *file = open_files[fd].file;
    char new_path[MC_PATH_MAX];
    int ok;

    open_files[fd].file = NULL;
    if (!open_files[fd].writes) {
        return fclose(file) == 0;
    }
    ok = keep && !open_files[fd].failed && port_sync_file(file);
    ok = fclose(file) == 0 && ok;
    if (!new_path_of(open_files[fd].host_path, new_path)) {
        return 0; /* (it fitted when it was opened) */
    }
    ok = ok && port_replace_file(new_path, open_files[fd].host_path);
    if (!ok) {
        remove(new_path);
    }
    return ok || !keep;
}

int sceMcOpen(int port, int slot, char *name, int mode) {
    char card_path[MC_PATH_MAX], host_path[MC_PATH_MAX];
    struct stat info;
    int fd, is_there, writes = (mode & (MC_OPEN_WRITE | MC_OPEN_CREATE)) != 0;

    if (!card_present(port, slot)) {
        return finish(2, MC_NO_CARD);
    }
    if (!host_path_of(name, card_path, host_path)) {
        return finish(2, MC_NOT_FOUND);
    }
    for (fd = 0; fd < MC_MAX_OPEN && open_files[fd].file != NULL; fd++) {
    }
    if (fd == MC_MAX_OPEN) {
        return finish(2, MC_TOO_MANY_OPEN);
    }
    is_there = stat(host_path, &info) == 0;
    if (is_there && S_ISDIR(info.st_mode)) {
        return finish(2, MC_DENIED);
    }
    if (!is_there && !(mode & MC_OPEN_CREATE)) {
        return finish(2, MC_NOT_FOUND);
    }
    open_files[fd].file = writes ? open_new(host_path, is_there) : fopen(host_path, "rb");
    if (open_files[fd].file == NULL) {
        port_log("memory card: %s did not open: %s", host_path, strerror(errno));
        return finish(2, MC_NOT_FOUND);
    }
    open_files[fd].writes = writes;
    open_files[fd].failed = 0;
    memcpy(open_files[fd].host_path, host_path, sizeof(host_path));
    return finish(2, fd);
}

static FILE *file_of(int fd) {
    return fd >= 0 && fd < MC_MAX_OPEN ? open_files[fd].file : NULL;
}

int sceMcClose(int fd) {
    if (file_of(fd) == NULL) {
        return finish(3, MC_NOT_FOUND);
    }
    if (!close_file(fd, 1)) {
        port_log("memory card: %s not written, the old one is kept", open_files[fd].host_path);
        return finish(3, MC_NO_SPACE);
    }
    return finish(3, MC_OK);
}

int sceMcFlush(int fd) {
    FILE *file = file_of(fd);

    if (file == NULL) {
        return finish(10, MC_NOT_FOUND);
    }
    if (fflush(file) != 0) {
        open_files[fd].failed = 1;
        return finish(10, MC_NO_SPACE);
    }
    return finish(10, MC_OK);
}

int sceMcRead(int fd, void *buff, int size) {
    FILE *file = file_of(fd);

    if (file == NULL || size < 0) {
        return finish(5, MC_NOT_FOUND);
    }
    return finish(5, (int)fread(buff, 1, (size_t)size, file));
}

int sceMcWrite(int fd, void *buff, int size) {
    FILE *file = file_of(fd);
    size_t written;

    if (file == NULL || size < 0) {
        return finish(6, MC_NOT_FOUND);
    }
    written = fwrite(buff, 1, (size_t)size, file);
    if (written != (size_t)size) {
        port_log("memory card: a write fell short: %s", strerror(errno));
        open_files[fd].failed = 1; /* (the file is not whole whatever is written next) */
        return finish(6, MC_NO_SPACE);
    }
    return finish(6, (int)written);
}

int sceMcSeek(int fd, int offset, int mode) {
    FILE *file = file_of(fd);
    static const int whence[3] = {SEEK_SET, SEEK_CUR, SEEK_END};
    long position;

    if (file == NULL || mode < 0 || mode > 2 || fseek(file, offset, whence[mode]) != 0) {
        return finish(4, MC_NOT_FOUND);
    }
    position = ftell(file);
    return finish(4, position < 0 ? MC_NOT_FOUND : (int)position);
}

int sceMcMkdir(int port, int slot, char *name) {
    char card_path[MC_PATH_MAX], host_path[MC_PATH_MAX];
    struct stat info;

    if (!card_present(port, slot)) {
        return finish(11, MC_NO_CARD);
    }
    if (!host_path_of(name, card_path, host_path)) {
        return finish(11, MC_NOT_FOUND);
    }
    if (stat(host_path, &info) == 0) {
        return finish(11, MC_NOT_FOUND); /* already there */
    }
    return finish(11, make_folder(host_path) ? MC_OK : MC_NO_SPACE);
}

int sceMcChdir(int port, int slot, char *newDir, char *currentDir) {
    char card_path[MC_PATH_MAX], host_path[MC_PATH_MAX];
    struct stat info;

    if (!card_present(port, slot)) {
        return finish(12, MC_NO_CARD);
    }
    if (currentDir != NULL) {
        /* libmc's callers give a buffer of 1024 bytes (MC_PATH_MAX) */
        snprintf(currentDir, MC_PATH_MAX, "%s", current_dir);
    }
    if (!host_path_of(newDir, card_path, host_path) || stat(host_path, &info) != 0 || !S_ISDIR(info.st_mode)) {
        return finish(12, MC_NOT_FOUND);
    }
    snprintf(current_dir, sizeof(current_dir), "%s", card_path);
    return finish(12, MC_OK);
}

static void entry_time(sceMcStDateTime *out, time_t when) {
    struct tm parts;

#ifdef _WIN32
    if (gmtime_s(&parts, &when) != 0) {
#else
    if (gmtime_r(&when, &parts) == NULL) {
#endif
        memset(out, 0, sizeof(*out));
        return;
    }
    out->Resv2 = 0;
    out->Sec = (unsigned char)parts.tm_sec;
    out->Min = (unsigned char)parts.tm_min;
    out->Hour = (unsigned char)parts.tm_hour;
    out->Day = (unsigned char)parts.tm_mday;
    out->Month = (unsigned char)(parts.tm_mon + 1);
    out->Year = (unsigned short)(parts.tm_year + 1900);
}

/* one directory entry for the game; 0 when the name does not fit the card's 32 bytes */
static int fill_entry(sceMcTblGetDir *entry, const char *name, const struct stat *info) {
    size_t length = strlen(name);

    if (length >= sizeof(entry->EntryName)) {
        return 0;
    }
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->EntryName, name, length);
    entry_time(&entry->_Create, info->st_mtime);
    entry_time(&entry->_Modify, info->st_mtime);
    if (S_ISDIR(info->st_mode)) {
        entry->AttrFile = MC_ATTR_DIR;
    } else {
        entry->AttrFile = MC_ATTR_FILE;
        entry->FileSizeByte = info->st_size > 0x7FFFFFFF ? 0x7FFFFFFFu : (unsigned int)info->st_size;
    }
    return 1;
}

/* The entries matching a name whose last part may hold '*' and '?', as libmc's (mode 0: from the first; a
   later call with another mode gives nothing more, as the game asks for all at once) */
int sceMcGetDir(int port, int slot, char *name, int mode, int maxent, sceMcTblGetDir *table) {
    char card_path[MC_PATH_MAX], folder_card[MC_PATH_MAX], folder_host[MC_PATH_MAX], entry_host[MC_PATH_MAX];
    const char *pattern;
    char *slash;
    struct stat info;
    struct dirent *item;
    DIR *dir;
    int count = 0;

    if (!card_present(port, slot)) {
        return finish(13, MC_NO_CARD);
    }
    if (mode != 0 || maxent <= 0) {
        return finish(13, 0);
    }
    if (!mc_card_path(current_dir, name, card_path, sizeof(card_path)) || strcmp(card_path, "/") == 0) {
        return finish(13, MC_NOT_FOUND);
    }
    slash = strrchr(card_path, '/');
    pattern = slash + 1;
    snprintf(folder_card, sizeof(folder_card), "%.*s", (int)(slash - card_path), card_path);
    if (folder_card[0] == '\0') {
        snprintf(folder_card, sizeof(folder_card), "/");
    }
    if (!mc_host_path(card_folder, folder_card, folder_host, sizeof(folder_host))) {
        return finish(13, MC_NOT_FOUND);
    }
    dir = opendir(folder_host);
    if (dir == NULL) {
        return finish(13, MC_NOT_FOUND);
    }
    while (count < maxent && (item = readdir(dir)) != NULL) {
        int is_dot = strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0;
        int n;

        /* a card lists "." and ".." in a directory, not at its root */
        if (is_dot && strcmp(folder_card, "/") == 0) {
            continue;
        }
        if (is_new_file(item->d_name) || !mc_name_matches(pattern, item->d_name)) {
            continue;
        }
        n = snprintf(entry_host, sizeof(entry_host), "%s/%s", folder_host, item->d_name);
        if (n < 0 || (size_t)n >= sizeof(entry_host) || stat(entry_host, &info) != 0) {
            continue;
        }
        if (fill_entry(&table[count], item->d_name, &info)) {
            count++;
        }
    }
    if (closedir(dir) != 0) {
        port_log("memory card: %s", strerror(errno));
    }
    return finish(13, count);
}

int sceMcDelete(int port, int slot, char *name) {
    char card_path[MC_PATH_MAX], host_path[MC_PATH_MAX], new_path[MC_PATH_MAX];

    if (!card_present(port, slot)) {
        return finish(15, MC_NO_CARD);
    }
    if (!host_path_of(name, card_path, host_path) || strcmp(card_path, "/") == 0) {
        return finish(15, MC_NOT_FOUND);
    }
    if (new_path_of(host_path, new_path)) {
        remove(new_path); /* (a crash's: most often there is none; its folder could not be deleted with it there) */
    }
    return finish(15, remove(host_path) == 0 ? MC_OK : MC_NOT_FOUND);
}

int sceMcRename(int port, int slot, char *oldname, char *newname) {
    char old_card[MC_PATH_MAX], old_host[MC_PATH_MAX], new_card[MC_PATH_MAX], new_host[MC_PATH_MAX];

    if (!card_present(port, slot)) {
        return finish(16, MC_NO_CARD);
    }
    if (!host_path_of(oldname, old_card, old_host) || !host_path_of(newname, new_card, new_host)) {
        return finish(16, MC_NOT_FOUND);
    }
    return finish(16, rename(old_host, new_host) == 0 ? MC_OK : MC_NOT_FOUND);
}

int sceMcSetFileInfo(int port, int slot, char *name, void *info, int valid) {
    (void)name;
    (void)info;
    (void)valid;
    return finish(14, card_present(port, slot) ? MC_OK : MC_NO_CARD);
}

int sceMcGetEntSpace(int port, int slot, char *path) {
    (void)path;
    return finish(17, card_present(port, slot) ? 1024 : MC_NO_CARD);
}

int sceMcFormat(int port, int slot) {
    return finish(9, card_present(port, slot) ? MC_OK : MC_NO_CARD);
}

int sceMcUnformat(int port, int slot) {
    /* never erases the folder: the card stays formatted */
    return finish(18, card_present(port, slot) ? MC_OK : MC_NO_CARD);
}

/* (a save state) a state is not taken with a file open on the card: its host FILE is not the next run's */
const char *port_mc_state_busy(void) {
    for (int i = 0; i < MC_MAX_OPEN; i++) {
        if (open_files[i].file != NULL) {
            return "a file is open on the memory card";
        }
    }
    return NULL;
}

void port_mc_writing(void) {
    written_at = port_script_vblank() + 1;
}

int port_mc_write_under_way(void) {
    if (written_at != 0 && port_script_vblank() < written_at + PORT_MC_WRITE_VBLANKS) {
        return 1;
    }
    for (int i = 0; i < MC_MAX_OPEN; i++) {
        if (open_files[i].file != NULL && open_files[i].writes) {
            return 1;
        }
    }
    return 0;
}

void port_mc_let_go(void) {
    for (int i = 0; i < MC_MAX_OPEN; i++) {
        if (open_files[i].file != NULL && !close_file(i, 0)) { /* (a write cut short is not kept) */
            port_log("memory card: %s did not close", open_files[i].host_path);
        }
    }
}

/* (a save state) the card's calls: the folder the game is in and a result not yet given */
void port_mc_state(PortStateIo *io) {
    PORT_STATE(io, current_dir);
    PORT_STATE(io, card_seen);
    PORT_STATE(io, result_ready);
    PORT_STATE(io, result_value);
    PORT_STATE(io, result_command);
}
