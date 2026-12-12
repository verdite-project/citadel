/* The draw census: what each of the game's frames hands the renderer, and from where (docs/plans/native-renderer.md,
   slice 1). Developers only: STA_DRAW_CENSUS=FILE counts from start to exit and writes, for each count, its total,
   its mean a game frame and its most in one, to FILE (and a line to stderr); STA_DRAW_CENSUS_FROM=V counts only the game
   frames sent from vblank V on (past the title, a new game's menus, the loading). Off, port_census_add costs a branch.

   The counts are what the native renderer's slices replace: model meshes the game draws (slice 2's draw records), the
   VU1 runs by program, the GIF packets by what kicked them, the textures uploaded (slice 3), the effects' billboards
   (slice 4). The scene renderer's own books (spills, fills, decodes, feedback copies) are in its exit log.

   One thread: the game's (the DMA controller and VU1 run on it). */
#ifndef PORT_DRAW_CENSUS_H
#define PORT_DRAW_CENSUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /* the game (patches/game) */
    PORT_CENSUS_MODEL_MESHES,    /* a model's mesh past the game's culling, its bones sent (a draw record each) */
    PORT_CENSUS_BILLBOARDS,      /* Sfx_DrawBillboard's calls */
    PORT_CENSUS_TEXTURE_UPLOADS, /* Tex_Upload's transfers */
    PORT_CENSUS_TEXTURE_BYTES,
    /* VU1's runs by start address (port/platform/vu1_programs.c's table) */
    PORT_CENSUS_VU1_SETUP,      /* 0x000 */
    PORT_CENSUS_VU1_LIGHT_MAP,  /* 0x094 */
    PORT_CENSUS_VU1_CLIP,       /* 0x096 */
    PORT_CENSUS_VU1_NOCLIP,     /* 0x372 */
    PORT_CENSUS_VU1_BILLBOARD,  /* 0x4E2, 0x4EE */
    PORT_CENSUS_VU1_OVERLAY,    /* 0x678: the shadows' volumes */
    PORT_CENSUS_VU1_PRIM,       /* 0x786: the 2D */
    PORT_CENSUS_VU1_OTHER,      /* any other start */
    PORT_CENSUS_VU1_INTERPRETED, /* runs left to the interpreter */
    /* where VU1's mesh batches went */
    PORT_CENSUS_MESHES_NATIVE,  /* handed to the renderer as meshes */
    PORT_CENSUS_MESHES_PACKETS, /* kicked as GS packets (a mode the native draws leave to it) */
    /* the GIF's qwords by what kicked them */
    PORT_CENSUS_GIF_WORLD,     /* PATH1, the world's batches and billboards (meshes' strips included) */
    PORT_CENSUS_GIF_VIEW,      /* PATH1, in the view's layer (arms, held item, HUD) */
    PORT_CENSUS_GIF_2D,        /* PATH1 from 0x786 outside the view's layer */
    PORT_CENSUS_GIF_OTHER,     /* PATH1, the rest (the overlay, set-up) */
    PORT_CENSUS_GIF_PATH2,
    PORT_CENSUS_GIF_PATH3,     /* uploads, screen passes, clears */
    PORT_CENSUS_COUNT
} PortCensusCount;

/* Whether STA_DRAW_CENSUS is set (read once) */
int port_census_on(void);
/* n more of what this frame */
void port_census_add(PortCensusCount what, uint64_t n);
/* A game frame is sent (Gfx_SendPacket) at vblank (port_vblank_count): this frame's counts close */
void port_census_frame(uint64_t vblank);
/* Each count's name, for the report and the tests */
const char *port_census_name(PortCensusCount what);

/* The counts so far, for the tests: total, frames closed, most in one */
typedef struct {
    uint64_t total, most;
} PortCensusTally;
PortCensusTally port_census_tally(PortCensusCount what);
uint64_t port_census_frames(void);
/* Turns counting on without the variable and clears the counts (the tests) */
void port_census_start(void);

#ifdef __cplusplus
}
#endif

#endif
