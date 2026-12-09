/* Where the developers' captures go (port/include/port/captures.h). */
#ifdef _WIN32
#include <direct.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <sys/stat.h>
#endif
#include <errno.h>
#include <stdio.h>
#include <time.h>

#include "port/captures.h"
#include "port/data_dir.h"
#include "port/settings.h"

static const char *captures_folder; /* (NULL: the data folder's captures/) */

void port_captures_set_folder(const char *folder) {
    if (folder != NULL && folder[0] != '\0') {
        captures_folder = folder;
    }
}

const char *port_captures_folder(void) {
    return captures_folder != NULL ? captures_folder : port_data_captures_dir();
}

int port_make_folder(const char *path) {
#ifdef _WIN32
    if (_mkdir(path) == 0 || errno == EEXIST) {
        return 1;
    }
#else
    struct stat st;

    if (mkdir(path, 0755) == 0) {
        return 1;
    }
    if (errno == EEXIST && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return 1;
    }
#endif
    fprintf(stderr, "[port] captures: cannot make the folder %s\n", path);
    return 0;
}

/* the local time as YYYYmmdd-HHMMSS ("0" when the system cannot say) */
static void local_time(char *out, size_t size) {
    time_t now = time(NULL);
    struct tm local;

#ifdef _WIN32
    int ok = localtime_s(&local, &now) == 0;
#else
    int ok = localtime_r(&now, &local) != NULL;
#endif
    if (!ok || strftime(out, size, "%Y%m%d-%H%M%S", &local) == 0) {
        snprintf(out, size, "0");
    }
}

int port_capture_path(const char *stem, uint64_t vblank, const char *extension, char *out, size_t size) {
    char when[32];
    int n;

    if (size == 0) {
        return 0;
    }
    local_time(when, sizeof(when));
    n = snprintf(out, size, "%s/%s_%06llu_%s%s%s", port_captures_folder(), stem, (unsigned long long)vblank, when,
                 extension != NULL ? "." : "", extension != NULL ? extension : "");
    if (n < 0 || (size_t)n >= size) {
        return 0;
    }
    return data_dir_make_folders(port_captures_folder());
}
