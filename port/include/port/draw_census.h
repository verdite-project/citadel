/* The draw census: what each of the game's frames hands the renderer, and from where (docs/plans/native-renderer.md,
   slice 1). Developers only: STA_DRAW_CENSUS=FILE counts from start to exit and writes, for each count, its total,
   its mean a game frame and its most in one, to FILE (and a line to stderr); STA_DRAW_CENSUS_FROM=V counts only the game
   frames sent from vblank V on (past the title, a new game's menus, the loading). Off, port_census_add costs a branch.

   The counts are what the native renderer's slices replace: model meshes the game draws (slice 2's draw records), the
   VU1 runs by program, the GIF packets by what kicked them, the textures uploaded (slice 3), the effects' billboards
   (slice 4). Scene byte counts use block coverage and exact palette sizes.
   The game owns the tallies. The renderer accumulates privately and merges
   its counters on shutdown after its thread has stopped. */
#ifndef PORT_DRAW_CENSUS_H
#define PORT_DRAW_CENSUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /* the game (patches/game) */
    PORT_CENSUS_MATERIAL_NATIVE,
    PORT_CENSUS_MATERIAL_FALLBACK,
    PORT_CENSUS_LIGHT_TEXTURE,
    PORT_CENSUS_ANIMATED_TEXTURE,
    PORT_CENSUS_PALETTE_TEXTURE,
    PORT_CENSUS_QUEUED_UPLOADS,
    PORT_CENSUS_QUEUED_BYTES,
    PORT_CENSUS_SKIPPED_BINDS,
    PORT_CENSUS_SKIPPED_UPLOADS,
    PORT_CENSUS_SKIPPED_BYTES,
    PORT_CENSUS_SKIPPED_ANIMATIONS,
    PORT_CENSUS_MODEL_MESHES,    /* a model's mesh past the game's culling, its bones sent (a draw record each) */
    PORT_CENSUS_BILLBOARDS,      /* Sfx_DrawBillboard's calls */
    PORT_CENSUS_TEXTURE_UPLOADS, /* Tex_Upload's transfers */
    PORT_CENSUS_TEXTURE_BYTES,
    PORT_CENSUS_SCREEN_PASSES,
    PORT_CENSUS_UI_BATCHES,
    PORT_CENSUS_UI_QUADS,
    PORT_CENSUS_UI_PACKETS,
    PORT_CENSUS_EMPTY_SETUPS,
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
    /* --draw native: the chain's handoff to the scene renderer */
    PORT_CENSUS_SHADOW_RECORDS,  /* KAGG records handed to the scene */
    PORT_CENSUS_SHADOW_SKIPPED,  /* 0x678 runs replaced */
    PORT_CENSUS_SHADOW_FALLBACK, /* 0x678 runs left to VU1 */
    PORT_CENSUS_PARTICLES,          /* active billboard particles handed to the scene */
    PORT_CENSUS_PARTICLES_SKIPPED,  /* 0x4EE runs replaced, including inactive particles */
    PORT_CENSUS_PARTICLES_FALLBACK, /* 0x4EE calls left to VU1 */
    PORT_CENSUS_MODEL_TEXTURE,          /* file texture handed directly to a model's first pass */
    PORT_CENSUS_MODEL_TEXTURE_FALLBACK, /* textured first pass using GS memory */
    PORT_CENSUS_RECORD_BATCHES,   /* model batches drawn from records, including when VU1 also runs for a check */
    PORT_CENSUS_RECORD_FALLBACK,  /* model batches left to VU1 */
    PORT_CENSUS_RECORD_SKIPPED,   /* setup and batch VU1 runs skipped */
    PORT_CENSUS_RECORD_LIGHT_MAP, /* second passes drawn from records */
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
    PORT_CENSUS_UI_NO_MARK,
    PORT_CENSUS_UI_EXPIRED,
    PORT_CENSUS_UI_UNPACK,
    PORT_CENSUS_UI_TARGET,
    PORT_CENSUS_UI_FEEDBACK,
    PORT_CENSUS_UI_OFFSCREEN,
    PORT_CENSUS_UI_DIRECT_MATERIAL,
    PORT_CENSUS_SHADOW_PASSES,
    PORT_CENSUS_SHADOW_MASK_SKIPPED,
    PORT_CENSUS_GIF_PRIMITIVES,
    PORT_CENSUS_GS_TEXTURE_BYTES,
    PORT_CENSUS_GS_CLUT_BYTES,
    PORT_CENSUS_GS_FILL_BYTES,
    PORT_CENSUS_GS_TRANSFER_BYTES,
    PORT_CENSUS_GS_LOCAL_BYTES,
    PORT_CENSUS_GS_REPLAY_BYTES,
    PORT_CENSUS_GS_READ_BYTES,
    PORT_CENSUS_SCENE_SCREEN_COPIES,
    PORT_CENSUS_SCENE_UI_COMPAT,
    PORT_CENSUS_SCENE_UI_MISMATCH,
    PORT_CENSUS_SCENE_WORLD_COMPAT,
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
/* After the renderer thread has stopped. These metrics cover each rendered
   vblank, and the report divides totals by the same game-frame count. */
void port_census_rendered(PortCensusCount what, PortCensusTally tally);
/* Turns counting on without the variable and clears the counts (the tests) */
void port_census_start(void);

#ifdef __cplusplus
}
#endif

#endif
