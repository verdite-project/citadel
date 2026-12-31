/* Save states (port/platform/savestate.c, Holyland's port/include/port/savestate.h): the whole running game written
   to a file and read back. F5 saves to the quick slot (0), F7 loads it. A request is taken at the next safe point (a
   vblank, with every EE thread parked in the kernel), never in the middle of the game's code. A load is taken
   anywhere, in a movie too (it ends); only a memory card save being written holds it back, until it is done.

   A state loads only in the build that saved it, with the same disc and the same renderer (a state holds the
   renderer's own picture of the GS).

   The player is told how F5 and F7 (and the command line's slots) ended in a notice (port/include/port/overlay.h):
   "State saved to slot 0" once the file is written, "State loaded from slot 0", or why not. A file's request says
   what its caller asks for (port_state_file_notices), else nothing. */
#ifndef PORT_SAVESTATE_H
#define PORT_SAVESTATE_H

#include <stddef.h>
#include <stdint.h>

#include "port/quick_load_rules.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Asks for the state to be saved to, or loaded from, `slot` (0 is the quick slot) at the next safe point. Safe from
   any thread (the window's events). */
void port_state_request_save(int slot);
void port_state_request_load(int slot);

/* The same with a file of its own, at the next safe point (the quick saves' states beside their files,
   port/include/port/quicksave.h): the game's thread only; path is copied. A save to a file replaces it whole. */
void port_state_request_save_file(const char *path);
void port_state_request_load_file(const char *path);
/* (after one of those) what the player is told when that request is done (a save: written; a load: loaded), and when
   it fails (": why" added); copied; NULL or "": nothing. Each request above starts with none. */
void port_state_file_notices(const char *done, const char *failed);
/* (after port_state_request_load_file) called once the load is through: 1 when the state is loaded, 0 when the game
   goes on as it was */
void port_state_file_then(void (*then)(int ok));
/* Waits for a state being written in the background: its file is about to be deleted */
void port_state_finish_write(void);
/* NULL when `path` holds a state this program can load (this build, this disc, this renderer), with when it was
   written in *time (seconds since 1970); else why not */
const char *port_state_file_usable(const char *path, long long *time);

/* Whether `slot` has a state, and when it was written (seconds since 1970, 0 if none). */
int port_state_exists(int slot);
long long port_state_time(int slot);

/* The last thing a request did, for the developer menu and the log ("saved to slot 0", or why not). */
const char *port_state_message(void);

/* ---- The start point (port/platform/savestate.c): where a quick load of a save image starts from when the game
   cannot take it where it is (port/platform/quicksave.c). The game's thread. */
/* The game's first menu frame of the run: its state is kept in memory at the next safe point (later calls: nothing) */
void port_state_start_here(void);
/* (before it) `size` bytes at `data`, the game's, which going back to the start point leaves as they are */
void port_state_start_carries(void *data, size_t size);
PortStartPoint port_state_start_point(void);
/* Puts the game back there at this vblank's end */
void port_state_request_load_start(void);

/* ---- The port's side ------------------------------------------------------------------------- */

/* Reads --state-save-at and --state-load (port/platform/main_host.c), once the host is set up. */
void port_state_init(const char *save_at, const char *load);
/* (the kernel, at each vblank) 1 when a request waits: the EE thread then hands the host's fiber the work
   (port_state_host), and goes on when it returns */
int port_state_wanted(void);
/* (the host's fiber, with every EE thread parked) does what was asked: a save, a load, or nothing. After a load the
   kernel runs the state's current thread, which goes on from the vblank where the state was taken. */
void port_state_host(void);

/* Each part of the PC's PS2 writes its state into a state, or reads it back, through one function that does both:
   port_state_bytes copies `size` bytes at `data` into the state when saving, and from it when loading. A part lists
   its variables in the same order either way. */
/* During synchronous scene restoration, the game can resolve the previous
   frame's inputs by content. This table itself never enters the file. */
typedef struct PortSceneAssets {
    const struct PortModelTexture *const *images;
    size_t image_count;
    const struct PortModelBatchVertices *blocks;
    size_t block_count;
} PortSceneAssets;
typedef struct PortStateIo PortStateIo;
struct PortStateIo {
    void (*bytes)(PortStateIo *io, void *data, size_t size);
    int loading;
    const PortSceneAssets *scene_assets;
};

static inline void port_state_bytes(PortStateIo *io, void *data, size_t size) {
    io->bytes(io, data, size);
}
#define PORT_STATE(io, variable) port_state_bytes((io), &(variable), sizeof(variable))

/* The parts, in the order a state holds them; each on the game's thread. */
void port_memory_state(PortStateIo *io);  /* game RAM, the scratchpad, VU0, the register pages */
void port_fiber_state(PortStateIo *io);   /* the EE threads' fibers and their stacks */
void port_kernel_state(PortStateIo *io);  /* threads, semaphores, handlers, timers, EE time */
void port_ee_heap_state(PortStateIo *io); /* the blocks given out of game RAM */
void port_dmac_state(PortStateIo *io);
void port_vif1_state(PortStateIo *io);
void port_vu1_state(PortStateIo *io);
void port_gs_state(PortStateIo *io);      /* the renderer's GS: its memory, registers, a transfer under way */
void port_pad_state(PortStateIo *io);
void port_cdvd_state(PortStateIo *io);
void port_sif_state(PortStateIo *io);     /* the IOP's memory and heap */
void port_libc_state(PortStateIo *io);
void port_mc_state(PortStateIo *io);      /* the memory card's calls (no file may be open) */
void port_sound_state(PortStateIo *io);   /* the sound driver, the effects, the music and its stream */

/* Why a state cannot be taken now (NULL: it can), from the parts that know; the request waits for the next vblank. */
const char *port_mc_state_busy(void);
const char *port_movie_state_busy(void);
const char *port_gs_state_busy(void);
/* the renderer drawing (PortGsRenderer::name), which a state names */
const char *port_gs_renderer_name(void);

/* 1 when game RAM (memory.c) and the EE threads' stacks (fiber.c) are at their fixed addresses, which save states
   need */
int port_memory_fixed(void);
int port_fiber_fixed(void);

#ifdef __cplusplus
}
#endif

#endif
