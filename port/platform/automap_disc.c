/* The areas' files read from the player's own disc for the automap's cheats (port/include/port/automap.h, "Areas read from
   the disc"): one at a time, on a thread of its own with its own handle on the image, so that neither the game's reads
   nor the drive's timing know of it. What is in them the game's side takes out (src/game/ui/automap_disc.c). */
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/arc_file.h"
#include "port/automap.h"
#include "port/disc_image.h"
#include "port/platform.h"
#include "port/thread_name.h"

#define ARCHIVE "TARGET/STAZ.STZ" /* (Arc_Mount's) */
#define ALIGNED 64

static struct {
    int asked; /* a thread reads, or has read, map's file */
    int done;  /* (atomic) it has: file and size are the game's thread's */
    int map;
    uint8_t *file;
    size_t size;
    uint32_t lsn, bytes; /* the archive's, looked up once */
    int looked_up, exit_set;
    DiscImage *image; /* the thread's */
    void *kept[PORT_AUTOMAP_DISC_KEPT];
#ifdef _WIN32
    HANDLE thread;
#else
    pthread_t thread;
#endif
} disc;

static void read_file(void) {
    char name[32];

    port_name_thread("sta-map-disc");
    snprintf(name, sizeof(name), "map/m%4.04dm.stm", disc.map); /* (Map_GetFile's) */
    if (disc.image == NULL) {
        disc.image = port_disc_open_again();
    }
    disc.file = arc_file_read(disc.image, disc.lsn, disc.bytes, name, &disc.size);
    __atomic_store_n(&disc.done, 1, __ATOMIC_RELEASE);
}

#ifdef _WIN32
static unsigned __stdcall reader(void *unused) {
    (void)unused;
    read_file();
    return 0;
}

/* (_beginthreadex: port/platform/flash_recorder.c's note) */
static int start_reader(void) {
    disc.thread = (HANDLE)_beginthreadex(NULL, 0, reader, NULL, CREATE_SUSPENDED, NULL);
    if (disc.thread == NULL) {
        return 0;
    }
    SetThreadPriority(disc.thread, THREAD_PRIORITY_BELOW_NORMAL);
    ResumeThread(disc.thread);
    return 1;
}

static void join_reader(void) {
    WaitForSingleObject(disc.thread, INFINITE);
    CloseHandle(disc.thread);
}
#else
static void *reader(void *unused) {
    (void)unused;
    read_file();
    return NULL;
}

static int start_reader(void) { return pthread_create(&disc.thread, NULL, reader, NULL) == 0; }

static void join_reader(void) { pthread_join(disc.thread, NULL); }
#endif

static void at_exit(void) {
    if (disc.asked) {
        join_reader();
        disc.asked = 0;
        arc_file_free(disc.file);
        disc.file = NULL;
    }
    disc_image_close(disc.image);
    disc.image = NULL;
}

int port_automap_disc_ask(int map) {
    if (disc.asked) {
        return 0;
    }
    if (!disc.looked_up) {
        disc.looked_up = 1;
        if (!port_disc_find(ARCHIVE, &disc.lsn, &disc.bytes)) {
            disc.bytes = 0;
        }
    }
    if (!disc.exit_set) {
        disc.exit_set = 1;
        if (atexit(at_exit) != 0) {
            port_log("[automap] a read under way will not be waited for at the end");
        }
    }
    disc.map = map;
    disc.file = NULL;
    disc.size = 0;
    disc.done = 0;
    disc.asked = start_reader();
    return disc.asked;
}

int port_automap_disc_busy(void) { return disc.asked; }

int port_automap_disc_take(int *map, uint8_t **file, size_t *size) {
    if (!disc.asked || !__atomic_load_n(&disc.done, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    join_reader();
    disc.asked = 0;
    *map = disc.map;
    *file = disc.file;
    *size = disc.size;
    disc.file = NULL;
    return 1;
}

void port_automap_disc_free(uint8_t *file) { arc_file_free(file); }

void *port_automap_disc_kept(int which, size_t size) {
    if (which < 0 || which >= PORT_AUTOMAP_DISC_KEPT) {
        return NULL;
    }
    if (disc.kept[which] == NULL) {
        uint8_t *block = calloc(1, size + ALIGNED);

        if (block != NULL) {
            disc.kept[which] = block + (ALIGNED - (uintptr_t)block % ALIGNED) % ALIGNED;
        }
    }
    return disc.kept[which];
}
