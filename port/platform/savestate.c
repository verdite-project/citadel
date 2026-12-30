/* Save states (port/include/port/savestate.h), as Holyland's port/platform/savestate.c.

   When. Only at a safe point: the kernel's vblank (port/platform/kernel.c), where every EE thread is in a kernel
   call, parked on its fiber. The thread that runs the vblank switches to the host's own fiber, which runs
   port_state_host, then switches back (after a load, to the state's current thread). Citadel's DMA controller, VIF1,
   VU1 and sound all run on the game's thread, so nothing else moves meanwhile; the scene renderer's own thread is
   made to stand still by its state function. A state is not taken while a movie plays or a memory card file is
   open: the request waits for the next vblank.

   A load is taken anywhere: a movie playing is ended and a file the game was reading is closed (both are the host's,
   and the game that used them is gone after the load). Only a memory card save being written holds it back: it is
   done as soon as that ends, and the player is told. The state's file is read and checked first, so a bad one leaves
   the game, or the movie, as it was.

   The start point. The game's first menu frame of a run is kept as a state in memory (port_state_start_here): a quick
   load of a save image made where the game cannot take it (a movie, a menu, an event, the death screen) puts the game
   back there first, so it always loads from the same clean place, as at the title (port/platform/quicksave.c). The
   ranges the game names (its options, its random numbers) are carried over it.

   What. Everything the game's run depends on, in this order (sync_all): game RAM, the scratchpad, VU0 and the
   register pages; the program's image of the game's and the SDK's globals (between the markers
   port/platform/state_begin.c and state_end.c); the EE threads' fibers and stacks; the kernel; the game's heap; the
   DMA controller; VIF1; VU1; the GS (the renderer's own); the pad, CD-ROM, SIF and C library; the memory card's
   calls; the sound. Not in a state: what belongs to the host (the window, the sound device, the log, files, the
   options).

   Same build only. The stacks hold return addresses, and game RAM and the globals hold pointers (into game RAM, to
   the program's globals and code, into the stacks). So game RAM and the stacks are at fixed addresses (memory.c,
   fiber.c), the program is linked without ASLR (CMakeLists.txt), and a state carries a build id, a hash of the
   program's code: a state from another build is refused. So is one of another disc or renderer.

   The file: a header (StateHeader), then the state in blocks of up to 4 MB, each compressed in the LZ4 block format
   (or stored as it is when that is no smaller). <data folder>/states/slot<N>.stastate. */
#ifndef _WIN32
#define _GNU_SOURCE /* dl_iterate_phdr */
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <link.h>
#include <pthread.h>
#endif

#include "port/audio_out.h"
#include "port/data_dir.h"
#include "port/file_replace.h"
#include "port/host.h"
#include "port/hud_fade.h"
#include "port/lz4_block.h"
#include "port/memory_card.h"
#include "port/movie.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/sanitize.h"
#include "port/savestate.h"
#include "port/settings.h"
#include "port/stats.h"

/* The parts hand over whole regions: with ASan, the globals' image holds the redzones between them, and a stack the
   redzones of its frames (port/include/port/sanitize.h) */
#if PORT_ASAN
#define state_copy port_raw_copy
#else
#define state_copy memcpy
#endif

#define STATE_MAGIC "STASTATE"
#define STATE_VERSION 3 /* the draw records' skeletons, and the native frame's */
#define BLOCK_SIZE 0x400000u
#define MAX_SAVE_AT 64
#define PATH_BYTES 1100
#define NOTICE_BYTES 128
#define NOTICE_SECONDS 2.5

typedef struct {
    char magic[8];
    uint32_t version;
    uint32_t header_size;
    uint64_t build_id;
    int64_t time; /* when it was written, seconds since 1970 */
    uint64_t vblank;
    uint64_t ee_cycle;
    uint64_t body_size;
    uint64_t body_hash;
    uint64_t disc_id;  /* a hash of the disc's volume descriptor */
    char renderer[16]; /* the renderer that drew: its GS state is its own */
} StateHeader;

/* the program's image of globals that a state holds (port/platform/state_begin.c) */
extern char port_state_data_begin[], port_state_data_end[];
extern char port_state_bss_begin[], port_state_bss_end[];

/* ---- Hashes ------------------------------------------------------------------------------------ */
static uint64_t hash_bytes(uint64_t hash, const void *data, size_t size) {
    const uint8_t *p = data;
    size_t i = 0;

    for (; i + 8 <= size; i += 8) {
        uint64_t word;

        memcpy(&word, p + i, 8);
        hash = (hash ^ word) * 0x100000001B3ull;
        hash ^= hash >> 29;
    }
    for (; i < size; i++) {
        hash = (hash ^ p[i]) * 0x100000001B3ull;
    }
    return hash;
}

#define HASH_START 0xCBF29CE484222325ull

/* the disc played: its primary volume descriptor (sector 16) hashed */
static uint64_t disc_id(void) {
    static uint64_t id;
    uint8_t sector[2048];

    if (id == 0) {
        id = port_disc_read(16, 1, sector) ? hash_bytes(HASH_START, sector, sizeof(sector)) : 1;
    }
    return id;
}

/* ---- Requests --------------------------------------------------------------------------------- */
enum { REQUEST_NONE, REQUEST_SAVE, REQUEST_LOAD };

static volatile int request; /* from any thread: what the next safe point does */
static volatile int request_slot;
/* A request with a file of its own (the game's thread only) */
static int file_request;
static char file_request_path[PATH_BYTES];
static char file_request_copy[PATH_BYTES]; /* (its copy once written, or "") */
static char file_request_done[NOTICE_BYTES], file_request_failed[NOTICE_BYTES]; /* (its notices, or "") */

typedef struct {
    uint64_t vblank;
    int slot;
} SavePoint;

/* --state-save-at, sorted, and the next one due */
static SavePoint save_at[MAX_SAVE_AT];
static int save_at_count;
static int save_at_next;
/* --state-load */
static int load_pending;     /* not done yet */
static uint64_t load_vblank; /* when (with load_at_vblank; else before the game starts) */
static int load_at_vblank;
static int load_slot;

/* The start point (port_state_start_here) */
#define MAX_CARRIED 4
#define CARRIED_BYTES 0x1000
enum { START_COMING, START_ASKED, START_TAKEN, START_NEVER };
static int start_point = START_COMING;
static int start_load; /* asked: the game put back there at this vblank's end */
static struct {
    void *data;
    size_t size;
} carried[MAX_CARRIED];
static int carried_count;

static int load_told; /* the player was told that a load waits */
static int started;
static char message[512] = "no save state taken or loaded yet";

static int set_message(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* 1 when the message is new (and so logged) */
static int set_message(const char *fmt, ...) {
    char text[sizeof(message)];
    va_list args;
    uint32_t mode = port_host_float_begin(); /* (printf rounds as MXCSR says) */

    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    port_host_float_end(mode);
    /* (a request that waits says so once, not at every vblank) */
    if (strcmp(text, message) != 0) {
        memcpy(message, text, sizeof(message));
        port_log("state: %s", message);
        return 1;
    }
    return 0;
}

/* ---- What the player is told (port/include/port/overlay.h): a notice, logged as well ----------------- */
static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void notice(const char *fmt, ...) {
    char text[NOTICE_BYTES + 128];
    va_list args;

    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    port_overlay_notice(text, NOTICE_SECONDS);
}

/* A reason (the log's) in the player's words */
static const char *short_why(const char *why) {
    static char renderer_why[64];

    if (strstr(why, "another build") != NULL) {
        return "it was made by another build of Citadel";
    }
    if (strstr(why, "another renderer") != NULL) {
        return "it was made with another renderer";
    }
    if (strstr(why, "another disc") != NULL) {
        return "it was made with another disc";
    }
    if (strstr(why, "another version") != NULL) {
        return "it is of another version";
    }
    if (strstr(why, "damaged") != NULL) {
        return "the file is damaged";
    }
    if (strstr(why, "save states are off") != NULL) {
        return "save states are off in this run";
    }
    if (strstr(why, "renderer takes no save states") != NULL) {
        snprintf(renderer_why, sizeof(renderer_why), "the %s renderer has no save states yet",
                 port_gs_renderer_name());
        return renderer_why;
    }
    return why;
}

/* `failed` (the request's, "" for none) with why */
static void say_failed(const char *failed, const char *why) {
    if (failed[0] != 0) {
        notice("%s: %s", failed, short_why(why));
    }
}

void port_state_request_save(int slot) {
    if (__atomic_load_n(&request, __ATOMIC_ACQUIRE) == REQUEST_LOAD) {
        return; /* (a load that waits is not forgotten for it) */
    }
    __atomic_store_n(&request_slot, slot, __ATOMIC_RELAXED);
    __atomic_store_n(&request, REQUEST_SAVE, __ATOMIC_RELEASE);
}

void port_state_request_load(int slot) {
    __atomic_store_n(&request_slot, slot, __ATOMIC_RELAXED);
    __atomic_store_n(&request, REQUEST_LOAD, __ATOMIC_RELEASE);
}

void port_state_request_save_file_and_copy(const char *path, const char *copy_path) {
    snprintf(file_request_path, sizeof(file_request_path), "%s", path);
    snprintf(file_request_copy, sizeof(file_request_copy), "%s", copy_path);
    file_request_done[0] = file_request_failed[0] = 0;
    file_request = REQUEST_SAVE;
}

void port_state_request_save_file(const char *path) {
    port_state_request_save_file_and_copy(path, "");
}

void port_state_request_load_file(const char *path) {
    snprintf(file_request_path, sizeof(file_request_path), "%s", path);
    file_request_done[0] = file_request_failed[0] = 0;
    file_request = REQUEST_LOAD;
}

void port_state_file_notices(const char *done, const char *failed) {
    snprintf(file_request_done, sizeof(file_request_done), "%s", done != NULL ? done : "");
    snprintf(file_request_failed, sizeof(file_request_failed), "%s", failed != NULL ? failed : "");
}

const char *port_state_message(void) {
    return message;
}

int port_state_wanted(void) {
    uint64_t vblank = port_script_vblank();

    return __atomic_load_n(&request, __ATOMIC_ACQUIRE) != REQUEST_NONE || file_request != REQUEST_NONE ||
           start_point == START_ASKED || start_load ||
           (save_at_next < save_at_count && save_at[save_at_next].vblank <= vblank) ||
           (load_pending && load_at_vblank && load_vblank <= vblank);
}

/* ---- Where states go: <data folder>/states/slot<N>.stastate ------------------------------------- */
static int slot_path(char *out, size_t size, int slot, int create) {
    int n = snprintf(out, size, "%s/states", port_data_dir());

    if (n < 0 || (size_t)n >= size || (create && !data_dir_make_folders(out))) {
        return 0;
    }
    n = snprintf(out, size, "%s/states/slot%d.stastate", port_data_dir(), slot);
    return n >= 0 && (size_t)n < size;
}

static int read_header(const char *path, StateHeader *header) {
    FILE *file = fopen(path, "rb");
    int ok;

    if (file == NULL) {
        return 0;
    }
    ok = fread(header, sizeof(*header), 1, file) == 1 && memcmp(header->magic, STATE_MAGIC, 8) == 0;
    fclose(file);
    return ok;
}

int port_state_exists(int slot) {
    char path[PATH_BYTES];
    StateHeader header;

    return slot_path(path, sizeof(path), slot, 0) && read_header(path, &header);
}

long long port_state_time(int slot) {
    char path[PATH_BYTES];
    StateHeader header;

    return slot_path(path, sizeof(path), slot, 0) && read_header(path, &header) ? (long long)header.time : 0;
}

/* ---- The build id: a hash of the program's code and of where its sections are --------------- */
#ifdef _WIN32
static uint64_t compute_build_id(void) {
    unsigned char *image = (unsigned char *)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)image;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(image + dos->e_lfanew);
    IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
    uint64_t hash = HASH_START;
    uintptr_t base = (uintptr_t)image;

    hash = hash_bytes(hash, &base, sizeof(base));
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        hash = hash_bytes(hash, section->Name, sizeof(section->Name));
        hash = hash_bytes(hash, &section->VirtualAddress, sizeof(section->VirtualAddress));
        hash = hash_bytes(hash, &section->Misc.VirtualSize, sizeof(section->Misc.VirtualSize));
        if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            hash = hash_bytes(hash, image + section->VirtualAddress, section->Misc.VirtualSize);
        }
    }
    return hash;
}
#else
static int hash_program(struct dl_phdr_info *info, size_t size, void *data) {
    uint64_t *hash = data;

    (void)size;
    /* the first object listed is the program itself */
    *hash = hash_bytes(*hash, &info->dlpi_addr, sizeof(info->dlpi_addr));
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];

        *hash = hash_bytes(*hash, ph, sizeof(*ph));
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X) && !(ph->p_flags & PF_W)) {
            *hash = hash_bytes(*hash, (const void *)(info->dlpi_addr + ph->p_vaddr), ph->p_memsz);
        }
    }
    return 1;
}

static uint64_t compute_build_id(void) {
    uint64_t hash = HASH_START;

    dl_iterate_phdr(hash_program, &hash);
    return hash;
}
#endif

static uint64_t build_id(void) {
    static uint64_t id;

    if (id == 0) {
        id = compute_build_id();
    }
    return id;
}

/* ---- Why there can be no state at all in this run (NULL: there can) ---------------------------- */
static const char *unavailable(void) {
    if (!port_memory_fixed()) {
        return "save states are off: game RAM is not at its fixed address";
    }
    if (!port_fiber_fixed()) {
        return "save states are off: the EE threads' stacks are not at their fixed address";
    }
    if ((uintptr_t)port_state_data_end <= (uintptr_t)port_state_data_begin ||
        (uintptr_t)port_state_bss_end <= (uintptr_t)port_state_bss_begin) {
        return "save states are off: the program's globals were not linked between their markers";
    }
    return NULL;
}

/* why not now (NULL: now) */
static const char *busy(void) {
    const char *why = port_movie_state_busy();

    if (why == NULL) {
        why = port_mc_state_busy();
    }
    if (why == NULL) {
        why = port_gs_state_busy();
    }
    return why;
}

/* ---- The state, in memory --------------------------------------------------------------------- */
typedef struct {
    PortStateIo io;
    uint8_t *data;
    size_t size; /* saving: bytes so far; loading: the whole state */
    size_t capacity;
    size_t at; /* loading: the next byte */
} StateBuffer;

static void buffer_bytes(PortStateIo *io, void *data, size_t size) {
    StateBuffer *b = (StateBuffer *)io;

    if (io->loading) {
        if (size > b->size - b->at) {
            PORT_FATAL("the save state ends early");
        }
        if (data != NULL) {
            state_copy(data, b->data + b->at, size);
        }
        b->at += size;
        return;
    }
    if (size > b->capacity - b->size) {
        size_t capacity = b->capacity != 0 ? b->capacity : 0x6000000;
        uint8_t *grown;

        while (size > capacity - b->size) {
            capacity *= 2;
        }
        grown = realloc(b->data, capacity);
        if (grown == NULL) {
            PORT_FATAL("out of memory for a save state of %zu MB", capacity >> 20);
        }
        b->data = grown;
        b->capacity = capacity;
    }
    if (data != NULL) {
        state_copy(b->data + b->size, data, size);
    } else {
        memset(b->data + b->size, 0, size);
    }
    b->size += size;
}

/* A part's name before its state, checked on loading: a state that does not line up stops here */
static void section(PortStateIo *io, const char *name) {
    char tag[4];

    memcpy(tag, name, 4);
    PORT_STATE(io, tag);
    if (io->loading && memcmp(tag, name, 4) != 0) {
        PORT_FATAL("the save state is out of step at its part \"%.4s\"", name);
    }
}

/* The program's image of the game's and the SDK's globals */
static void image_state(PortStateIo *io) {
    port_state_bytes(io, port_state_data_begin,
                     (size_t)((uintptr_t)port_state_data_end - (uintptr_t)port_state_data_begin));
    port_state_bytes(io, port_state_bss_begin,
                     (size_t)((uintptr_t)port_state_bss_end - (uintptr_t)port_state_bss_begin));
}

typedef struct {
    const char *tag;
    void (*sync)(PortStateIo *io);
} Part;

/* The parts, in a state's order: a new part is a new row (and STATE_VERSION one more) */
static const Part parts[] = {
    {"MEM ", port_memory_state}, {"IMG ", image_state},      {"FIBR", port_fiber_state}, {"KERN", port_kernel_state},
    {"HEAP", port_ee_heap_state}, {"DMAC", port_dmac_state}, {"VIF1", port_vif1_state},  {"VU1 ", port_vu1_state},
    {"GS  ", port_gs_state},      {"PAD ", port_pad_state},   {"CDVD", port_cdvd_state},  {"SIF ", port_sif_state},
    {"LIBC", port_libc_state},    {"MC  ", port_mc_state},    {"SND ", port_sound_state},
};

static void sync_all(PortStateIo *io) {
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        section(io, parts[i].tag);
        parts[i].sync(io);
    }
    section(io, "END ");
}

/* ---- The file ----------------------------------------------------------------------------------- */
/* The header of a state taken now: all but the body's hash, which the writer works out */
static StateHeader header_now(size_t body_size) {
    StateHeader header;

    memset(&header, 0, sizeof(header));
    memcpy(header.magic, STATE_MAGIC, 8);
    header.version = STATE_VERSION;
    header.header_size = sizeof(header);
    header.build_id = build_id();
    header.time = (int64_t)time(NULL);
    header.vblank = port_vblank_count();
    header.ee_cycle = port_ee_cycles();
    header.body_size = body_size;
    header.disc_id = disc_id();
    snprintf(header.renderer, sizeof(header.renderer), "%s", port_gs_renderer_name());
    return header;
}

/* (any thread: the state writer's) hashes, packs and writes the state taken; 1 when written */
static int write_state(const char *path, const StateBuffer *buffer, StateHeader header) {
    char temp[PATH_BYTES + 8];
    FILE *file;
    uint8_t *packed;
    uint32_t *table;
    int ok;

    header.body_hash = hash_bytes(HASH_START, buffer->data, buffer->size);
    snprintf(temp, sizeof(temp), "%s.part", path);
    packed = malloc(BLOCK_SIZE + BLOCK_SIZE / 255 + 16);
    table = malloc(sizeof(uint32_t) << LZ_HASH_BITS);
    file = packed != NULL && table != NULL ? fopen(temp, "wb") : NULL;
    if (file == NULL) {
        free(packed);
        free(table);
        return 0;
    }
    ok = fwrite(&header, sizeof(header), 1, file) == 1;
    for (size_t at = 0; ok && at < buffer->size; at += BLOCK_SIZE) {
        uint32_t sizes[2];
        size_t n = buffer->size - at < BLOCK_SIZE ? buffer->size - at : BLOCK_SIZE;
        size_t packed_size = lz_compress(buffer->data + at, n, packed, table);
        const uint8_t *data = packed;

        if (packed_size >= n) {
            packed_size = n;
            data = buffer->data + at;
        }
        sizes[0] = (uint32_t)n;
        sizes[1] = (uint32_t)packed_size;
        ok = fwrite(sizes, sizeof(sizes), 1, file) == 1 && fwrite(data, 1, packed_size, file) == packed_size;
    }
    free(packed);
    free(table);
    if (fclose(file) != 0) {
        ok = 0;
    }
    if (ok) {
        ok = port_replace_file(temp, path); /* the old file is kept if this fails */
    }
    if (!ok) {
        remove(temp);
    }
    return ok;
}

/* why a header cannot be loaded here, or NULL */
static const char *header_refused(const StateHeader *header) {
    if (header->version != STATE_VERSION || header->header_size != sizeof(*header)) {
        return "it is a save state of another version";
    }
    if (header->build_id != build_id()) {
        return "it was saved by another build of the program (a state loads only in the build that saved it)";
    }
    if (header->disc_id != disc_id()) {
        return "it was saved with another disc";
    }
    if (strncmp(header->renderer, port_gs_renderer_name(), sizeof(header->renderer)) != 0) {
        return "it was saved with another renderer (--renderer)";
    }
    return NULL;
}

/* Reads a state into buffer, checked; NULL, or why it cannot be loaded */
static const char *read_state(const char *path, StateHeader *header, StateBuffer *buffer) {
    FILE *file = fopen(path, "rb");
    uint8_t *packed = NULL;
    const char *error = NULL;

    if (file == NULL) {
        return "there is no such state";
    }
    if (fread(header, sizeof(*header), 1, file) != 1 || memcmp(header->magic, STATE_MAGIC, 8) != 0) {
        error = "it is not a save state";
    }
    if (error == NULL) {
        error = header_refused(header);
    }
    if (error == NULL && header->body_size > ((uint64_t)1 << 32)) {
        error = "the file is damaged";
    }
    if (error == NULL) {
        buffer->data = malloc(header->body_size != 0 ? header->body_size : 1);
        packed = malloc(BLOCK_SIZE);
        if (buffer->data == NULL || packed == NULL) {
            error = "out of memory";
        }
    }
    for (size_t at = 0; error == NULL && at < header->body_size; at += BLOCK_SIZE) {
        uint32_t sizes[2];
        size_t n = header->body_size - at < BLOCK_SIZE ? header->body_size - at : BLOCK_SIZE;

        if (fread(sizes, sizeof(sizes), 1, file) != 1 || sizes[0] != n || sizes[1] > n ||
            fread(packed, 1, sizes[1], file) != sizes[1]) {
            error = "the file is cut short or damaged";
        } else if (sizes[1] == n) {
            memcpy(buffer->data + at, packed, n);
        } else if (!lz_decompress(packed, sizes[1], buffer->data + at, n)) {
            error = "the file is damaged";
        }
    }
    if (error == NULL && hash_bytes(HASH_START, buffer->data, header->body_size) != header->body_hash) {
        error = "the file is damaged";
    }
    free(packed);
    fclose(file);
    if (error != NULL) {
        free(buffer->data);
        buffer->data = NULL;
        return error;
    }
    buffer->size = header->body_size;
    buffer->at = 0;
    return NULL;
}

/* ---- Writing in the background --------------------------------------------------------------------
   A save takes the state in memory at the safe point (the game waits for that alone), then a thread of its own
   ("state writer") hashes, packs and writes it, so the game goes on meanwhile. One write at a time: the next save, a
   load and the program's exit first wait for the one under way. Whoever takes `writing` (an atomic exchange) ends
   the write, so it is ended once. The writer touches only its Write until it sets `done`. */
typedef struct {
    char path[PATH_BYTES];
    char name[PATH_BYTES + 16]; /* "slot N", or the file */
    char copy_path[PATH_BYTES]; /* a copy made once it is written, or "" */
    char done_notice[NOTICE_BYTES], failed_notice[NOTICE_BYTES]; /* what the player is told ("": nothing) */
    int threaded; /* written by the writer thread (else here: no thread could be started) */
    StateBuffer buffer;
    StateHeader header;
    double taken_ms;   /* how long the game waited: the state taken in memory */
    double written_ms; /* the writer's: how long it took */
    int ok;            /* the writer's: 1 when written */
    int copy_ok;       /* the writer's: 1 when the copy was made */
    int done;          /* set by the writer when it is through (atomic) */
} Write;

static Write *writing; /* the write under way, or NULL */
/* A written state's memory, kept for the next save: memory fresh from the system is handed over a page at a time as
   it is first written, which made Holyland's game wait about 50 ms a save */
static StateBuffer spare;

static void keep_spare(StateBuffer *done) {
    if (spare.data == NULL) {
        spare.data = done->data;
        spare.capacity = done->capacity;
    } else {
        free(done->data);
    }
    done->data = NULL;
}
#ifdef _WIN32
static HANDLE writer;
#else
static pthread_t writer;
#endif

/* A whole file copied to `to` (written beside it, then put in place): 1 when done */
static int copy_file(const char *from, const char *to) {
    char temp[PATH_BYTES + 8];
    char chunk[1 << 16];
    FILE *in, *out;
    size_t got;
    int ok, n = snprintf(temp, sizeof(temp), "%s.part", to);

    if (n < 0 || (size_t)n >= sizeof(temp)) {
        return 0;
    }
    in = fopen(from, "rb");
    if (in == NULL) {
        return 0;
    }
    out = fopen(temp, "wb");
    ok = out != NULL;
    /* (a short read is the end, or an error: no read after it) */
    while (ok) {
        got = fread(chunk, 1, sizeof(chunk), in);
        ok = got == 0 || fwrite(chunk, 1, got, out) == got;
        if (got < sizeof(chunk)) {
            ok = ok && !ferror(in);
            break;
        }
    }
    fclose(in);
    if (out != NULL) {
        ok = fclose(out) == 0 && ok;
    }
    ok = ok && port_replace_file(temp, to);
    if (!ok) {
        remove(temp);
    }
    return ok;
}

static void write_and_mark(Write *w) {
    double start = port_wall_seconds();

    w->ok = write_state(w->path, &w->buffer, w->header);
    w->copy_ok = w->ok && w->copy_path[0] != 0 && copy_file(w->path, w->copy_path);
    w->written_ms = (port_wall_seconds() - start) * 1000.0;
    __atomic_store_n(&w->done, 1, __ATOMIC_RELEASE);
}

/* (the thread "state writer") */
#ifdef _WIN32
static unsigned __stdcall writer_main(void *arg) {
    write_and_mark(arg);
    return 0;
}
#else
static void *writer_main(void *arg) {
    write_and_mark(arg);
    return NULL;
}
#endif

/* Ends the write under way, if any, and says how it went. until_written 0: only when it is through already (each
   vblank); else it is waited for. */
static void finish_write(int until_written) {
    Write *w = __atomic_load_n(&writing, __ATOMIC_ACQUIRE);

    if (w == NULL || (!until_written && !__atomic_load_n(&w->done, __ATOMIC_ACQUIRE))) {
        return;
    }
    if (__atomic_exchange_n(&writing, NULL, __ATOMIC_ACQ_REL) != w) {
        return; /* (another thread is ending it) */
    }
    if (w->threaded) {
#ifdef _WIN32
        WaitForSingleObject(writer, INFINITE);
        CloseHandle(writer);
#else
        pthread_join(writer, NULL);
#endif
    }
    if (!w->ok) {
        set_message("cannot write the state to %s", w->path);
        say_failed(w->failed_notice, "the file could not be written");
    } else {
        set_message("saved to %s at vblank %llu (%.1f MB; the game waited %.0f ms, written in %.0f ms)", w->name,
                    (unsigned long long)w->header.vblank, (double)w->buffer.size / 1048576.0, w->taken_ms,
                    w->written_ms);
        if (w->done_notice[0] != 0) {
            notice("%s", w->done_notice);
        }
    }
    if (w->copy_path[0] != 0) {
        port_log(w->copy_ok ? "state: copied to %s" : "state: cannot copy to %s", w->copy_path);
    }
    keep_spare(&w->buffer);
    free(w);
}

static void finish_at_exit(void) {
    finish_write(1);
}

/* Hands a state taken to the writer (or writes it here, if no thread can be started) */
static void start_write(Write *w) {
    static int exit_hooked;
    int threaded;

    if (!exit_hooked) {
        exit_hooked = 1;
        if (atexit(finish_at_exit) != 0) {
            port_log("state: no exit handler: a state being written at exit may be cut short");
        }
    }
#ifdef _WIN32
    /* _beginthreadex, not CreateThread: the game's PS2 kernel has its own CreateThread (kernel.c) */
    writer = (HANDLE)_beginthreadex(NULL, 0, writer_main, w, 0, NULL);
    threaded = writer != NULL;
#else
    threaded = pthread_create(&writer, NULL, writer_main, w) == 0;
#endif
    w->threaded = threaded;
    if (!threaded) {
        write_and_mark(w);
    }
    __atomic_store_n(&writing, w, __ATOMIC_RELEASE);
    if (!threaded) {
        finish_write(1);
    }
}

/* ---- Saving and loading, on the host's fiber ------------------------------------------------------ */
/* The game replaced by a state in memory, wherever it is: what of it is the host's is let go first */
static void take_in(StateBuffer *buffer) {
    buffer->io.bytes = buffer_bytes;
    buffer->io.loading = 1;
    buffer->at = 0;
    port_movie_let_go();
    port_mc_let_go();
    sync_all(&buffer->io);
    if (buffer->at != buffer->size) {
        PORT_FATAL("the save state has %zu bytes more than this program reads", buffer->size - buffer->at);
    }
    for (int line = 0; line < AUDIO_LINES; line++) {
        port_audio_out_clear((AudioLine)line); /* (the sound queued before the load is not the state's) */
    }
    /* the save points before the state's vblank have passed */
    while (save_at_next < save_at_count && save_at[save_at_next].vblank < port_script_vblank()) {
        save_at_next++;
    }
    /* what counts from a vblank of the game before the load */
    port_hud_fade_wake();
    port_stats_hits_clear();
}

/* ---- The start point ------------------------------------------------------------------------------ */
static StateBuffer start_state;

void port_state_start_here(void) {
    if (start_point == START_COMING) {
        start_point = START_ASKED;
    }
}

void port_state_start_carries(void *data, size_t size) {
    size_t total = size;

    if (start_point != START_COMING) {
        return; /* (known) */
    }
    for (int i = 0; i < carried_count; i++) {
        total += carried[i].size;
    }
    if (carried_count == MAX_CARRIED || total > CARRIED_BYTES) {
        PORT_FATAL("the start point carries too much over");
    }
    carried[carried_count].data = data;
    carried[carried_count].size = size;
    carried_count++;
}

PortStartPoint port_state_start_point(void) {
    if (start_point == START_TAKEN) {
        return PORT_START_READY;
    }
    if (start_point == START_NEVER || unavailable() != NULL || port_gs_state_busy() != NULL) {
        return PORT_START_NONE;
    }
    return PORT_START_COMING;
}

void port_state_request_load_start(void) {
    start_load = start_point == START_TAKEN;
}

static void take_start(void) {
    double start = port_wall_seconds();
    uint8_t *trimmed;

    if (unavailable() != NULL || port_gs_state_busy() != NULL) {
        start_point = START_NEVER;
        return;
    }
    if (busy() != NULL) {
        return; /* (at the next vblank) */
    }
    start_state.io.bytes = buffer_bytes;
    sync_all(&start_state.io);
    trimmed = realloc(start_state.data, start_state.size);
    if (trimmed != NULL) {
        start_state.data = trimmed;
        start_state.capacity = start_state.size;
    }
    start_point = START_TAKEN;
    port_log("state: the start point kept at vblank %llu (%.1f MB, %.0f ms)",
             (unsigned long long)port_vblank_count(), (double)start_state.size / 1048576.0,
             (port_wall_seconds() - start) * 1000.0);
}

static void load_start(void) {
    static uint8_t kept[CARRIED_BYTES];
    double start = port_wall_seconds();
    size_t at = 0;

    for (int i = 0; i < carried_count; i++) {
        memcpy(kept + at, carried[i].data, carried[i].size);
        at += carried[i].size;
    }
    take_in(&start_state);
    at = 0;
    for (int i = 0; i < carried_count; i++) {
        memcpy(carried[i].data, kept + at, carried[i].size);
        at += carried[i].size;
    }
    port_log("state: back at the start point (%.0f ms)", (port_wall_seconds() - start) * 1000.0);
}

/* 1 when done (or given up), 0 when it has to wait for a later vblank. path NULL: slot's. copy_path: "" or a copy
   made once written. */
static int save(int slot, const char *path, const char *copy_path) {
    const char *why = unavailable();
    double start = port_wall_seconds();
    StateBuffer buffer;
    char name[PATH_BYTES + 16], done[NOTICE_BYTES], failed[NOTICE_BYTES];
    Write *w;

    if (path != NULL) {
        snprintf(name, sizeof(name), "%s", path);
        memcpy(done, file_request_done, sizeof(done));
        memcpy(failed, file_request_failed, sizeof(failed));
    } else {
        snprintf(name, sizeof(name), "slot %d", slot);
        snprintf(done, sizeof(done), "State saved to slot %d", slot);
        snprintf(failed, sizeof(failed), "Can't save the state to slot %d", slot);
    }
    if (why != NULL) {
        set_message("%s", why);
        say_failed(failed, why);
        return 1;
    }
    why = busy();
    if (why != NULL && port_gs_state_busy() != NULL) {
        /* (the renderer's: so for the whole run, not waited for) */
        set_message("cannot save to %s: %s", name, why);
        say_failed(failed, why);
        return 1;
    }
    if (why != NULL) {
        if (set_message("waiting to save to %s: %s", name, why) && path == NULL) {
            notice("The state will be saved once %s", strstr(why, "movie") != NULL ? "the movie ends"
                                                                               : "the memory card is free");
        }
        return 0;
    }
    finish_write(1); /* (one write at a time: the memory of two states is not held) */
    memset(&buffer, 0, sizeof(buffer));
    buffer.io.bytes = buffer_bytes;
    buffer.data = spare.data;
    buffer.capacity = spare.capacity;
    spare.data = NULL;
    spare.capacity = 0;
    sync_all(&buffer.io);
    w = calloc(1, sizeof(*w));
    if (w == NULL || (path == NULL && !slot_path(w->path, sizeof(w->path), slot, 1)) ||
        (path != NULL && snprintf(w->path, sizeof(w->path), "%s", path) >= (int)sizeof(w->path))) {
        set_message("cannot save to %s: %s", name, w == NULL ? "out of memory" : "no states folder");
        say_failed(failed, w == NULL ? "out of memory" : "no states folder in the data folder");
        keep_spare(&buffer);
        free(w);
        return 1;
    }
    memcpy(w->name, name, sizeof(w->name));
    snprintf(w->copy_path, sizeof(w->copy_path), "%s", copy_path);
    memcpy(w->done_notice, done, sizeof(done));
    memcpy(w->failed_notice, failed, sizeof(failed));
    w->buffer = buffer;
    w->header = header_now(buffer.size);
    w->taken_ms = (port_wall_seconds() - start) * 1000.0;
    start_write(w);
    return 1;
}

/* why a load has to wait, as the player is told, or NULL; *told: whether the player is told at all */
static const char *load_waits(int *told) {
    *told = 1;
    if (port_mc_write_under_way()) {
        return "the memory card save is done";
    }
    if (port_state_start_point() == PORT_START_COMING) {
        *told = 0; /* (a second or two, before the first picture) */
        return "the game has started";
    }
    return NULL;
}

typedef enum { LOAD_FAILED, LOAD_DONE, LOAD_WAITS } LoadResult;

/* file NULL: slot's */
static LoadResult load(int slot, const char *file) {
    char path[PATH_BYTES], name[PATH_BYTES + 16], done[NOTICE_BYTES], failed[NOTICE_BYTES];
    const char *why = unavailable();
    double start = port_wall_seconds();
    StateHeader header;
    StateBuffer buffer;
    int tell;

    if (file != NULL) {
        snprintf(name, sizeof(name), "%s", file);
        memcpy(done, file_request_done, sizeof(done));
        memcpy(failed, file_request_failed, sizeof(failed));
    } else {
        snprintf(name, sizeof(name), "slot %d", slot);
        snprintf(done, sizeof(done), "State loaded from slot %d", slot);
        snprintf(failed, sizeof(failed), "Can't load the state from slot %d", slot);
    }
    if (why == NULL) {
        why = port_gs_state_busy();
    }
    if (why != NULL) {
        set_message("cannot load %s: %s", name, why);
        say_failed(failed, why);
        return LOAD_FAILED;
    }
    if ((file == NULL && !slot_path(path, sizeof(path), slot, 0)) ||
        (file != NULL && snprintf(path, sizeof(path), "%s", file) >= (int)sizeof(path))) {
        set_message("cannot load %s: the path is too long", name);
        say_failed(failed, "the path is too long");
        return LOAD_FAILED;
    }
    why = load_waits(&tell);
    /* (one that cannot be loaded says so now, below) */
    if (why != NULL && read_header(path, &header) && header_refused(&header) == NULL) {
        set_message("waiting to load %s until %s", name, why);
        if (tell && !load_told) {
            load_told = 1;
            notice("The load waits until %s", why);
        }
        return LOAD_WAITS;
    }
    load_told = 0;
    finish_write(1); /* (it may be this very file) */
    memset(&buffer, 0, sizeof(buffer));
    why = read_state(path, &header, &buffer);
    if (why != NULL) {
        set_message("cannot load %s: %s", name, why);
        if (file == NULL && strcmp(why, "there is no such state") == 0) {
            notice("No state in slot %d to load", slot);
        } else {
            say_failed(failed, why);
        }
        return LOAD_FAILED;
    }
    take_in(&buffer);
    free(buffer.data);
    set_message("loaded %s, saved at vblank %llu (%.0f ms)", name, (unsigned long long)header.vblank,
                (port_wall_seconds() - start) * 1000.0);
    if (done[0] != 0) {
        notice("%s", done);
    }
    return LOAD_DONE;
}

const char *port_state_file_usable(const char *path, long long *time) {
    StateHeader header;
    const char *why;

    *time = 0;
    if (!read_header(path, &header)) {
        return "there is no state there";
    }
    why = header_refused(&header);
    if (why == NULL) {
        *time = (long long)header.time;
    }
    return why;
}

void port_state_host(void) {
    int kind;

    finish_write(0);
    if (!started) {
        started = 1;
        if (load_pending && !load_at_vblank) {
            load_pending = 0;
            start_point = START_NEVER; /* (the game never comes by its first menu) */
            if (load(load_slot, NULL) != LOAD_DONE) {
                exit(2);
            }
        }
    }
    if (start_point == START_ASKED) {
        take_start();
    }
    if (start_load) {
        start_load = 0;
        load_start();
    }
    if (load_pending && load_at_vblank && load_vblank <= port_script_vblank()) {
        load_pending = load(load_slot, NULL) == LOAD_WAITS;
    }
    if (file_request == REQUEST_LOAD) {
        if (load(0, file_request_path) != LOAD_WAITS) {
            file_request = REQUEST_NONE;
        }
    } else if (file_request == REQUEST_SAVE && save(0, file_request_path, file_request_copy)) {
        file_request = REQUEST_NONE;
    }
    kind = __atomic_load_n(&request, __ATOMIC_ACQUIRE);
    if (kind == REQUEST_LOAD) {
        if (load(__atomic_load_n(&request_slot, __ATOMIC_RELAXED), NULL) != LOAD_WAITS) {
            __atomic_store_n(&request, REQUEST_NONE, __ATOMIC_RELEASE);
        }
    } else if (kind == REQUEST_SAVE) {
        if (save(__atomic_load_n(&request_slot, __ATOMIC_RELAXED), NULL, "")) {
            __atomic_compare_exchange_n(&request, &kind, REQUEST_NONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        }
    }
    while (save_at_next < save_at_count && save_at[save_at_next].vblank <= port_script_vblank()) {
        if (!save(save_at[save_at_next].slot, NULL, "")) {
            break;
        }
        save_at_next++;
    }
}

/* ---- The command line ------------------------------------------------------------------------- */
static int compare_save_points(const void *a, const void *b) {
    const SavePoint *x = a, *y = b;

    return x->vblank < y->vblank ? -1 : x->vblank > y->vblank;
}

/* "SLOT" as a slot number (0 to 99): 1, or 0 when it is none */
static int parse_slot(const char *text, int *slot) {
    char *end;
    long value = strtol(text, &end, 10);

    if (*text == 0 || *end != 0 || value < 0 || value > 99) {
        return 0;
    }
    *slot = (int)value;
    return 1;
}

/* --state-save-at VBLANK[:SLOT],... */
static void parse_save_at(const char *list) {
    const char *item = list;

    while (*item != 0) {
        SavePoint *point = &save_at[save_at_count];
        char text[32];
        size_t length = strcspn(item, ",");
        char *end;

        if (save_at_count == MAX_SAVE_AT || length == 0 || length >= sizeof(text)) {
            PORT_FATAL("--state-save-at wants at most %d VBLANK[:SLOT], comma separated: %s", MAX_SAVE_AT, list);
        }
        memcpy(text, item, length);
        text[length] = 0;
        point->vblank = strtoull(text, &end, 10);
        point->slot = 0;
        if (end == text || (*end != 0 && (*end != ':' || !parse_slot(end + 1, &point->slot)))) {
            PORT_FATAL("--state-save-at wants VBLANK[:SLOT], not %s", text);
        }
        save_at_count++;
        item += length + (item[length] == ',');
    }
    qsort(save_at, (size_t)save_at_count, sizeof(save_at[0]), compare_save_points);
}

/* --state-load [VBLANK:]SLOT */
static void parse_load(const char *text) {
    char *end;
    unsigned long long vblank = strtoull(text, &end, 10);

    if (end != text && *end == ':') {
        load_at_vblank = 1;
        load_vblank = vblank;
        text = end + 1;
    }
    if (!parse_slot(text, &load_slot)) {
        PORT_FATAL("--state-load wants [VBLANK:]SLOT, not %s", text);
    }
    load_pending = 1;
}

void port_state_init(const char *save_at_list, const char *load_text) {
    const char *why;

    if (save_at_list != NULL) {
        parse_save_at(save_at_list);
    }
    if (load_text != NULL) {
        parse_load(load_text);
    }
    why = unavailable();
    if (why != NULL && (save_at_count > 0 || load_pending)) {
        PORT_FATAL("%s", why);
    }
}
