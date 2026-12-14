/* The widescreen's 2D squeeze (Holyland's port/platform/gs.c, read_gif and squeeze_x, as a module of its own): the
   GIF packets read as they go to the renderers, and the X of each vertex of the 2D (laid out for 4:3) squeezed by
   the picture's shape about the frame's middle, so it keeps its shape in the wide picture
   (port/include/port/widescreen.h).

   What is 2D: STA draws its 3D world through VU1's mesh and effect programs (PATH1, or meshes), and its HUD, menus
   and text through VU1's program at 0x786, which kicks the game's packet as it is (port_gs_kicks_from), PATH2 and
   PATH3; the caller says which paths are 2D now (squeezed_paths). The GS's registers (the draw offset, the
   texture) are one set, whichever path writes them: STA sets them on PATH2 and draws on PATH1. Left as
   they are, as Holyland leaves them:
   - anything drawn while the draw offset (XYOFFSET_1, or _2 for context 2) is not the frame's (frame_offset_x):
     copies into textures, the game's smaller draw environments;
   - anything drawn into a buffer narrower than the frame (FRAME_1's or _2's width, STA's, not Holyland's): STA
     builds its shadow mask in 256-wide buffers at the frame's own draw offset;
   - a vertex of an untextured primitive at or past the frame's left or right edge: full-screen fades, clears and
     fills keep reaching the wide picture's edges;
   - a run of vertices wholly past the frame's left or right edge (STA's, not Holyland's): what the game parks off
     the screen (a menu's scroll bar out of view) stays off it. A run is the vertices between one PRIM, or one GIF
     tag, and the next;
   and before the squeeze, a textured strip's or sprite's vertex past the frame's edge is moved onto it, its Y and
   UV cut in proportion along its row (STA's, not Holyland's): menu art the PS2's scissor cut at the edge stays
   cut there, and does not reach into the wide picture's sides;
   - a primitive textured with a picture the GS drew (a TBP0 that a FRAME_1 or FRAME_2 has drawn to, of any width,
     until an image is sent there: BITBLTBUF's DBP): the dimmed world behind the menus, the screen effects, and
     (STA's, not Holyland's) the shadow mask and the glows laid over the whole frame from smaller buffers.

   The game's marks (PORT_GS_REG_WIDESCREEN, port/include/port/widescreen.h) place the HUD: after
   PORT_WIDESCREEN_HUD_SIDES, each piece (a sprite, or a run of other primitives) is squeezed about the frame's
   edge on its side of the middle and moved in by hud_inset, against the HUD area's edge; after PORT_WIDESCREEN_2D,
   about the middle again.

   The rules work on a run's points (gs_squeeze_points), which the packets' reader fills from the qwords and writes
   back. No state of its own beyond the GsSqueeze it is given; the caller's thread. */
#ifndef PORT_GS_SQUEEZE_H
#define PORT_GS_SQUEEZE_H

#include <stddef.h>
#include <stdint.h>

#include "port/widescreen.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GS_SQUEEZE_DRAWN 16 /* buffers drawn to, remembered as pictures (TBP0s) */
#define GS_SQUEEZE_RUN 256  /* vertices held for one decision (a longer run is decided in parts) */

/* A vertex held: its XYZ and its UV (NULL: none), pointers into the qwords of the call under way */
typedef struct {
    uint8_t *xyz;
    uint8_t *uv;
    int xyz_packed; /* in PACKED's layout (Y, V at byte 4, not 2) */
    int uv_packed;
} GsSqueezeVertex;

typedef struct {
    uint32_t left;   /* qwords (PACKED, REGLIST) or qwords of data (IMAGE) still to come in the current tag */
    uint32_t flg;    /* its FLG */
    uint32_t nreg;   /* its NREG (1..16) */
    uint64_t regs;   /* its REGS */
    uint32_t reg;    /* the register of the next qword */
    uint32_t dwords; /* REGLIST: the register writes still to come */
    uint32_t prim;   /* PRIM as this path last set it (a tag's PRE sets it for its path) */
    uint8_t *uv;   /* the last UV written (into the qwords of the call under way only), or NULL */
    int uv_packed; /* in PACKED's layout */
    GsSqueezeVertex run[GS_SQUEEZE_RUN]; /* the run's 2D vertices, held to the run's end */
    unsigned run_count;
} GsSqueezePath;

typedef struct {
    PortShape shape;          /* the picture's (4:3: nothing squeezed) */
    uint32_t frame_offset_x;  /* the frame's draw offset X (12.4): the frame's left edge */
    uint32_t frame_width;     /* in pixels (640) */
    int hud_inset;            /* the HUD area's edges in from the frame's, 12.4 (port_widescreen_hud_inset) */
    int mark;                 /* the game's last mark: PORT_WIDESCREEN_2D or _HUD_SIDES (one for all paths: the
                                 port runs VIF1's chain in order, VU1's kicks within it) */
    int squeezed_paths;       /* bit n: PATHn is 2D */
    GsSqueezePath paths[4];
    uint32_t draw_offset_x[2]; /* XYOFFSET_1's and _2's X (the GS's registers: one set, whichever path writes) */
    uint32_t tbp[2];           /* TEX0_1's and TEX0_2's TBP0 (STA sets them on PATH2 and draws on PATH1) */
    uint32_t drawn_width[2];   /* FRAME_1's and _2's width in pixels: the frame's (frame_width) or a texture's */
    uint32_t drawn_tbp[GS_SQUEEZE_DRAWN]; /* buffers drawn to, as TBP0 + 1 (0: none) */
    unsigned drawn_next;
} GsSqueeze;

/* A vertex as the squeeze's rules see it: its X and Y in 12.4 (the GS's 16 bits, XYOFFSET not taken off), its U and V
   in 10.4 (14 bits), has_uv 0 for none (an untextured vertex, or ST's: not cut) */
typedef struct {
    int32_t x, y;
    int32_t u, v;
    int has_uv;
} GsSqueezePoint;

/* A reader for a frame `frame_width` pixels wide drawn at draw offset X `frame_offset_x`, squeezing `paths` (bit n:
   PATHn) */
void gs_squeeze_init(GsSqueeze *squeeze, uint32_t frame_offset_x, uint32_t frame_width, int paths);

/* The path's qwords (16 bytes each) read on from where the last call left off, and the 2D's vertices squeezed in
   place to squeeze->shape. Reads (keeps the path's state) whatever the shape. */
void gs_squeeze_gif(GsSqueeze *squeeze, int path, uint64_t *qwords, size_t count);

/* (docs/plans/native-renderer.md, step 5b) A 2D record's vertices squeezed in place as a run of a packet with PRIM prim
   would be where the reader is now (the registers it has read: the draw offset, the frame, the texture; the game's
   last mark): nothing when the shape is 4:3 or the primitive is not the frame's 2D. Longer than GS_SQUEEZE_RUN, as
   a packet's run, in parts. The reader's state is not changed. */
void gs_squeeze_points(const GsSqueeze *squeeze, uint32_t prim, GsSqueezePoint *points, unsigned count);

#ifdef __cplusplus
}
#endif

#endif
