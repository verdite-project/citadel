/* The native renderer's front end (gs_front.c): the GS as the game drives it, without drawing. It reads GIF packets
   (PACKED, REGLIST and IMAGE), keeps the GS's registers, assembles primitives from the vertex writes, and hands the
   work to a back end in the order the GS does it: primitives with the registers they use, image transfers into
   local memory, copies within it, and CLUT loads. The back end (gs_vulkan.c) draws; tests use a recording one.

   Coordinates in a GsPrim are the GS's window coordinates in 12.4 fixed point (XYOFFSET already taken off). */
#ifndef PORT_GS_FRONT_H
#define PORT_GS_FRONT_H

#include <stddef.h>
#include <stdint.h>

/* PRIM's primitive types */
enum { GS_POINT = 0, GS_LINE = 1, GS_LINE_STRIP = 2, GS_TRIANGLE = 3, GS_TRIANGLE_STRIP = 4, GS_TRIANGLE_FAN = 5,
       GS_SPRITE = 6 };

/* GsPrim.flags: PRIM's (or PRMODE's) attribute bits, as PRIM holds them from bit 3 */
#define GS_PRIM_IIP (1u << 3)  /* Gouraud */
#define GS_PRIM_TME (1u << 4)  /* textured */
#define GS_PRIM_FGE (1u << 5)  /* fogged */
#define GS_PRIM_ABE (1u << 6)  /* alpha blended */
#define GS_PRIM_AA1 (1u << 7)  /* antialiased (not drawn differently here) */
#define GS_PRIM_FST (1u << 8)  /* UV, not STQ */
#define GS_PRIM_CTXT (1u << 9) /* context 2 */
#define GS_PRIM_FIX (1u << 10) /* fragment value fixed (not used here) */
/* and from bit 11, SCANMSK as it was when the primitive was drawn (GS_SCANMSK_*: lines it may not draw) */
#define GS_PRIM_SCANMSK_SHIFT 11
#define GS_PRIM_SCANMSK_MASK (3u << GS_PRIM_SCANMSK_SHIFT)
enum { GS_SCANMSK_NONE = 0, GS_SCANMSK_SKIP_EVEN = 2, GS_SCANMSK_SKIP_ODD = 3 };

typedef struct {
    int32_t x, y;  /* 12.4 */
    uint32_t z;
    uint32_t rgba; /* R in the low byte */
    float s, t, q;
    uint32_t uv;   /* U in the low 16 bits, V in the high, each 14.4 */
    uint32_t fog;  /* 0 to 255 */
    uint32_t serial; /* the vertex's number among all the front end has been given (gs_front_vertex_serial) */
} GsVertex;

/* A context's drawing registers, as written (64 bits each) */
typedef struct {
    uint64_t frame, zbuf, tex0, tex1, clamp, alpha, test, scissor, fba;
} GsContextRegs;

/* A primitive and every register it is drawn with. The layout is the shaders' (port/gs/native/shaders/common.glsl):
   change both together. */
typedef struct {
    GsVertex v[3];   /* 0 and 1 for a line or a sprite, 0 for a point */
    uint32_t type;   /* GS_POINT, GS_LINE, GS_TRIANGLE or GS_SPRITE */
    uint32_t flags;  /* GS_PRIM_* */
    int32_t xyoffset[2]; /* the context's XYOFFSET (12.4), taken off the vertices' x and y */
    GsContextRegs ctx;
    uint64_t texa, fogcol, dimx, dthe, colclamp, pabe;
} GsPrim;

/* An image transfer from the EE (BITBLTBUF, TRXPOS and TRXREG at TRXDIR), in pieces as it arrives: `bytes` of
   the rectangle's pixels (row by row, packed at the format's size) from its byte `first_byte`. */
typedef struct {
    uint64_t bitbltbuf, trxpos, trxreg;
    uint32_t first_byte;
    const uint8_t *data;
    size_t bytes;
} GsUpload;

typedef struct {
    void *ctx;
    void (*draw)(void *ctx, const GsPrim *prim);
    void (*upload)(void *ctx, const GsUpload *upload);
    /* a local to local copy: BITBLTBUF, TRXPOS, TRXREG */
    void (*copy)(void *ctx, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    /* a CLUT load from TEX0 (its CLD says to load) and that context's TEXCLUT */
    void (*load_clut)(void *ctx, uint64_t tex0, uint64_t texclut);
} GsBackEnd;

typedef struct GsFront GsFront;

/* NULL when there is no memory. */
GsFront *gs_front_create(const GsBackEnd *back);
void gs_front_destroy(GsFront *front);
/* A GIF packet from PATH1, 2 or 3: whole qwords. A tag's data may continue in the next packet of the same path. */
void gs_front_gif(GsFront *front, int path, const void *data, size_t bytes);
/* The serial the next vertex written will have (GsVertex.serial): a back end that knows where a packet's vertices
   came from finds each primitive's by it. */
uint32_t gs_front_vertex_serial(const GsFront *front);
/* A register write as A+D gives it (also what the GIF's other modes become). */
void gs_front_write(GsFront *front, uint32_t reg, uint64_t value);
/* The registers a primitive of `type` would be drawn with now, its vertices left zero: what a back end that places
   its own vertices draws by (the scene renderer's model batches, after a write of their PRIM). */
GsPrim gs_front_registers(const GsFront *front, uint32_t type);

/* Save states (port/include/port/savestate.h): everything the front end keeps (the registers, the paths' tags, the
   vertex queue, a transfer under way) but its back end, written into a state or read back through io. */
struct PortStateIo;
void gs_front_state(GsFront *front, struct PortStateIo *io);

#endif
