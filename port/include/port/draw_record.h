/* Draw records: a model's mesh as the game draws it, handed to the port by value instead of read back from VU1
   (docs/plans/native-renderer.md, slice 2; Holyland's port/include/port/render.h).

   Where model.c builds a mesh's packets for VU1 (Mdl_UploadMeshBones, Mdl_UploadBone, then Mdl_EmitBatches*), it
   also hands its draw here: port_draw_model with what the mesh is drawn with (its bones, morph weights, lights and
   mode), then port_draw_batch for each batch it sends. The state VU1 keeps between models (the camera, the fog,
   the point lights, the waves) is handed where the game sets it, and each record takes the state set last; but the
   camera and the fog are the chain's (below).

   What the game sends by reference is read when the frame is sent (port_draw_frame_sent), as the DMA reads it:
   between building a frame's packets and sending them the game computes the frame's camera (Camera_UpdateView) and
   the point lights move, so the matrices and the lights' places at the build are the frame before's. The camera
   also differs by layer: Frame_RenderGame sends FrameMatrices.vu1_world_screen at the head of layer 0 and
   .world_screen at the head of layer 3, so a model's camera is the one before it in the chain's order (its layers'),
   not the one set last as the game built it; the fog likewise (each creature's, Fog_SetReg, in its layer). So the
   camera and the fog are not in the record: like VU1, the check (and in 2c the renderer) takes them from the chain,
   where port_draw_camera's and port_draw_fog's MARKs put them.

   Step 2a (now): the records are made beside the packets and nothing is drawn from them. STA_SCENE_RECORD_CHECK=1
   (developers) turns them on and checks each against VU1: at each batch's run, what VU1's memory holds against what
   the record says it was given, field by field in the record's terms (port/platform/draw_record_check.c; the
   records are kept by port/platform/draw_record.c). Off,
   port_draw_records_on is 0 and the game makes none.

   Step 2b: the record's maths (port/include/port/model_maths.h) over its batches' vertices converted once
   (port/include/port/model_vertices.h). With the check on, VU1's mesh programs hand each strip they are about to
   kick to port_draw_check_strip, which places the same vertices by the maths and compares them one by one.

   How a record meets VU1's run: port_draw_model returns a VIF code the game puts in its set-up packet's first DMA
   tag (where a NOP was): a MARK naming the record (bit 15 clear; a camera's or a fog's has bits 15 and 14 as 10). The
   chain is walked in its layers' order, not the order the game built it in, so the batches that run after a
   record's MARK are that record's.

   Step 2c (--draw native, port_draw_native_on): the game sends VU1 no batch. port_draw_batch returns a MARK for the
   batch (bits 15 and 14 set, its number in the record below them) which the game sends where the batch's packets
   were, in a tag of its own; where VIF1 meets it (port_draw_native_mark, port/platform/draw_native.c) the batch is
   handed to the renderer (PortGsRenderer::model_batch), its record's set-up before its first (::model), in the
   chain's order among the GS packets around it, as VU1's strip would have been.

   Matrices are VU layout: m[i] is the i-th qword (a column: v' = m[0] v.x + m[1] v.y + m[2] v.z + m[3] v.w).

   One thread: the game's (the DMA controller and VU1 run on it too). */
#ifndef PORT_DRAW_RECORD_H
#define PORT_DRAW_RECORD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- The state VU1 keeps between models (set where the game sets it) ------------------------------------- */

/* The camera: GsPkt_UploadMatrices' four matrices (VU1 0x00-0x0F), sent from FrameMatrices.vu1_world_screen or
   from .world_screen (gfx.h): what VU1 has at 0x00 is the one the record's maths start from, at 0x04 its clip
   test's. And the frame's view matrix (0x10-0x13), sent once a frame (Gfx_BeginFramePacket). */
typedef float PortDrawMatrix[4][4];

/* The fog: Fog_SetReg's or Fog_ApplyDefault's parameters (VU1 0x59) */
typedef struct PortDrawFog {
    float params[4];
} PortDrawFog;

/* The two waves gs_packet.c steps each frame (VU1 0x5B: the texture's ripple; 0x5E: the positions' wave): phase,
   pi, frequency, amount */
typedef struct PortDrawWaves {
    float ripple[4];
    float position[4];
} PortDrawWaves;

/* The point lights Glow_UploadList sends (VU1 0x3C on, two qwords each): a glow's place and colour */
#define PORT_DRAW_POINT_LIGHTS 12 /* Mdl_UploadLights' most (VU1 0x3C-0x53) */
typedef struct PortDrawPointLight {
    float position[4];
    float colour[4];
} PortDrawPointLight;

/* A camera sent, by reference: matrices, and view or NULL (VU1's view stays). They are read when the frame is sent.
   Returns the VIF code for the tag that sends them: a MARK naming the camera, or 0 (a NOP) when records are off. */
uint32_t port_draw_camera(const PortDrawMatrix matrices[4], const PortDrawMatrix *view);
/* A fog sent: a copy (Fog_SetReg), or by reference (Fog_ApplyDefault: port_draw_fog_at, read when the frame is
   sent). Each returns the VIF code for the tag that sends it: a MARK naming it, or 0 when records are off. */
uint32_t port_draw_fog(const PortDrawFog *fog);
uint32_t port_draw_fog_at(const PortDrawFog *fog);
/* (a copy) */
void port_draw_waves(const PortDrawWaves *waves);
/* The point lights sent for the models after, by reference: count of them (at most PORT_DRAW_POINT_LIGHTS; more are
   not kept), read when the frame is sent */
void port_draw_point_lights(const PortDrawPointLight *const lights[], uint32_t count);

/* ---- A model's mesh ------------------------------------------------------------------------------------------ */

/* How the batches' vertices are stored in the model file (MdlFrame.kind; VU1 42.x) */
typedef enum PortVertexFormat {
    PORT_VERTICES_FLOAT = 0,           /* already floats */
    PORT_VERTICES_INT = 1,             /* integers: positions as they are */
    PORT_VERTICES_INT_SIXTEENTHS = 2,  /* integers: positions in 1/16ths */
} PortVertexFormat;

/* S and T from where each vertex lands on the screen (VU1 40.x 0x200, 0x100) */
typedef enum PortScreenSt {
    PORT_SCREEN_ST_NONE = 0,
    PORT_SCREEN_ST_FLAT = 1,  /* 0x5DA */
    PORT_SCREEN_ST_WAVED = 2, /* 0x5FB: each vertex moved by the ripple's wave first */
} PortScreenSt;

/* PortDrawRecord.flags */
#define PORT_DRAW_CLIP_TEST 0x1u /* the batches drawn by the clip test's transform (VU1 40.w bit 2 or 3) */

/* The lights Mdl_UploadLights sends (MdlLights; VU1 0x2B-0x34) */
typedef struct PortDrawLights {
    float ambient[4];
    float direction[4][4];
    float colour[4][4];
    float extra_colour[4]; /* a fifth colour with no direction */
} PortDrawLights;

#define PORT_DRAW_BONES 4         /* the mesh's own matrix and up to three more it blends (skinned) */
#define PORT_DRAW_MORPH_WEIGHTS 8 /* the base shape's, then one a target */

typedef struct PortDrawRecord {
    const void *identity;                   /* the MdlInst: what pictures between pair by (2d). Its place, which
                                               moves when its pool compacts (between the build and the send):
                                               port_draw_moved moves it along, so the renderer has where it is when
                                               the frame is sent, where the next frame's records find it */
    uint32_t mesh;                          /* the mesh's index in its model */
    uint32_t layer;                         /* draw_layers.h's (2c) */
    uint32_t flags;                         /* PORT_DRAW_* */
    PortVertexFormat vertex_format;
    float bones[PORT_DRAW_BONES][4][4];     /* the mesh's bone, then the ones it blends: the game's matrices, to the
                                               world (VU1 0x18 on, four qwords each) */
    uint32_t bone_count;                    /* 1 + those it blends */
    float morph_weights[PORT_DRAW_MORPH_WEIGHTS]; /* (VU1 0x38) */
    uint32_t morph_count;                   /* targets (VU1 40.y); weights used: morph_count + 1 */
    uint32_t morph_mode;                    /* MdlMeshHeader.unk_E_3 (VU1 40.z): which of VU1's morph routines; 2b
                                               names it */
    uint32_t ripple;                        /* 0 none, 1-3: the texture's ripple (VU1 40.x bits 0-1: the water) */
    uint32_t position_wave;                 /* 0 none, 1-3: the positions' wave (VU1 40.x bits 4-5) */
    PortScreenSt screen_st;
    float default_light[4];                 /* default_light_bone (VU1 0x29) */
    PortDrawLights lights;
    uint32_t point_light_count;             /* MdlFrame.glow_count (VU1 42.y): of port_draw_point_lights' */
} PortDrawRecord;

/* Which of VU1's programs a batch is drawn by */
typedef enum PortDrawPass {
    PORT_PASS_INSIDE = 0,    /* 0x372: inside the view, no clip test */
    PORT_PASS_CLIPPED = 1,   /* 0x096: near or past an edge of the view */
    PORT_PASS_LIGHT_MAP = 2, /* 0x094: 0x096, then drawn again light-mapped */
} PortDrawPass;

/* PortDrawBatch.prim: how its triangles are drawn, as the batch's GIF tag's PRIM says (from MdlDrawFlags by the
   table TexAnim_InitTables makes: blending wins over antialiasing, and antialiasing blends) */
#define PORT_PRIM_GOURAUD 0x1u
#define PORT_PRIM_TEXTURED 0x2u
#define PORT_PRIM_FOG 0x4u
#define PORT_PRIM_BLEND 0x8u
#define PORT_PRIM_ANTIALIAS 0x10u

/* The texture a batch is drawn with (docs/plans/native-renderer.md, slice 3): one of a TTIX table's entries in a
   loaded file, the texture Mdl_BindMaterial bound (Tex_Bind), as Tex_Upload would send it to VRAM. Each of its
   levels and its palette is a DMA chain in the file (a CALL's target) of GIF packets that send the image to the GS.
   None: table_sent NULL and animation 0, and the renderer takes the GS's. A texture TexAnim draws (TEX_KIND_RESIDENT):
   animation names it (3f).
   A light map (PortDrawBatch.light_map, 3e) is one too: LightTex_Bind's 16x16 texels sent by the same kind of chain,
   from the game's light texture cache (table_sent the LightTex, level_offset[0] its DMA tag's). */
#define PORT_DRAW_TEXTURE_LEVELS 7
typedef struct PortDrawTexture {
    const uint8_t *table_sent;  /* the TTIX table where the DMA controller reads it this frame (as vertices_sent) */
    uint32_t level_offset[PORT_DRAW_TEXTURE_LEVELS]; /* each level's chain, from the table; 0 ends them */
    uint32_t palette_offset;    /* the palette's chain, from the table; 0: none */
    uint32_t image_psm;         /* the formats the image and the palette are sent in (their BITBLTBUF's DPSM) */
    uint32_t palette_psm;
    uint64_t tex0, tex1;        /* the texture's TEX0 and TEX1 as bound (TBP0, CBP and CLD are VRAM's: not used) */
    uint32_t animation;         /* (3f) a texture TexAnim draws (TEX_KIND_RESIDENT): 1 + its slot in tex_anim_state,
                                   the renderer's own drawing of it (port_draw_animation); table_sent NULL. 0: not */
} PortDrawTexture;

/* How a batch's pixels are drawn over the frame (slice 3c), as the game chose it: the depth and alpha tests from the
   model's MdlDrawMode (Mdl_SetTestMode), the blend from its MdlMaterial or its draw flags (Mdl_BindMaterial: a
   translucent or antialiased batch blends by its alpha), PABE as model.c left it, the texture's function from its
   TEX0. The renderer draws by these, not by the GS's registers. */
typedef enum PortDrawBlendInput {
    PORT_BLEND_SOURCE = 0,      /* A, B, D: the batch's colour; C: its alpha */
    PORT_BLEND_DESTINATION = 1, /* ... the frame's colour; C: the frame's alpha */
    PORT_BLEND_NONE = 2,        /* ... 0; C: blend_fix */
} PortDrawBlendInput;
typedef struct PortDrawPixels {
    uint8_t depth_test;   /* 1: drawn where as near as the frame's or nearer; 0: everywhere */
    uint8_t depth_write;
    uint8_t alpha_test;   /* 1: drawn only where its alpha is above alpha_ref (the rest drawn nowhere) */
    uint8_t alpha_ref;
    uint8_t blend[4];     /* (PORT_PRIM_BLEND) (A - B) * C + D, each a PortDrawBlendInput; C 1.0 at 0x80 */
    uint8_t blend_fix;
    uint8_t pabe;         /* 1: blended only where its alpha has its top bit (the rest written as they are) */
    uint8_t texture_function; /* (PORT_PRIM_TEXTURED) TEX0's TFX: 0 modulate, 1 decal, 2 highlight, 3 highlight 2 */
    uint8_t texture_alpha;    /* TEX0's TCC: 1 the texture's alpha used */
} PortDrawPixels;

typedef struct PortDrawBatch {
    const void *file;          /* the model file (its MemPoolBlock: the same while the file is loaded, though the pool
                                  may move the file's bytes) */
    uint32_t vertex_offset;    /* the batch's vertices, in bytes from the file's start: the VIF codes and data that
                                  unpack them (2b converts them once, keyed by file and offset) */
    uint32_t vertex_qwords;
    const void *vertices_sent; /* (the check's) where the DMA controller reads them this frame: the file's place
                                  after the pool's compaction, Pool_Compact, which runs before the frame is sent */
    uint32_t vertex_count;
    PortDrawPass pass;
    uint32_t prim;             /* PORT_PRIM_* */
    int32_t material[4][4];    /* the material's colours as VU1 has them (0x54-0x57: MdlMaterial's first 32 bytes,
                                  4.12) */
    uint32_t material_rows;    /* of them the batch's material sent: 4, or an effect's 2 (Mdl_BindMaterial with
                                  drawing_effects), whose third is port_draw_effect_colour's and fourth unused */
    PortDrawTexture texture;   /* (PORT_PRIM_TEXTURED) */
    PortDrawPixels pixels;
    /* (PORT_PASS_LIGHT_MAP, 3e) the second pass: the light map LightTex_Bind bound for the batch, and how its pixels
       are drawn (context 2 as Gfx_ResetBlendState leaves it: added by the light map's alpha, the depth tested and
       written, the first pass's again; PABE as the first pass's) */
    PortDrawTexture light_map;
    PortDrawPixels light_map_pixels;
} PortDrawBatch;

/* ---- An animated texture (3f; TexAnim_*, texture_anim.c) ------------------------------------------------------ */

/* Each game frame TexAnim_DrawAll draws each live animation (up to 4) into a texture in VRAM: its layers (up to 8) one
   over another as sprites, each layer one of the file's textures, wrapped (CLAMP REPEAT), modulated by a colour;
   layer 0 replaces, the rest blend by their ALPHA. The game keeps all the maths (the scrolls TexAnim_Update moves,
   the waves' 4 x 4 grids of sprites); the record is what TexAnim_DrawFrame drew, in the texture's terms. The renderer
   draws it into a texture of its own where the chain has it, before the models after sample it; a batch that binds
   the animation's texture names it (PortDrawTexture.animation). */
#define PORT_DRAW_ANIMATION_LAYERS 8
#define PORT_DRAW_ANIMATION_SPRITES 16 /* a wave's 4 x 4 */
#define PORT_DRAW_ANIMATIONS 4

typedef struct PortDrawSprite {
    float x0, y0, x1, y1; /* the corners it covers, in the texture's pixels (0,0 its top left) */
    float u0, v0, u1, v1; /* the layer's texture's texels read at them (wrapped past its size) */
} PortDrawSprite;

typedef struct PortDrawAnimationLayer {
    PortDrawTexture texture; /* its file's (3a) */
    uint32_t colour;         /* the sprites' (RGBA, R in the low byte, 0x80 is 1) */
    uint32_t prim;           /* PORT_PRIM_*: GOURAUD | TEXTURED, and BLEND but for layer 0 */
    PortDrawPixels pixels;   /* its blend (PORT_PRIM_BLEND) and PABE, its texture's function; no tests */
    uint32_t sprite_count;
    PortDrawSprite sprites[PORT_DRAW_ANIMATION_SPRITES];
} PortDrawAnimationLayer;

typedef struct PortDrawAnimation {
    uint32_t slot;           /* its slot in tex_anim_state (0 to 3): PortDrawTexture.animation is 1 + this */
    uint32_t width, height;  /* the texture's: layer 0's texture's */
    uint64_t tex1;           /* how the models filter it (its TEX1: layer 0's texture's) */
    uint32_t vram_base;      /* (the check's) where the game draws it in VRAM: its TBP0 */
    uint32_t layer_count;
    PortDrawAnimationLayer layers[PORT_DRAW_ANIMATION_LAYERS];
} PortDrawAnimation;

/* An animation drawn (copied). Returns the VIF code the game sends after the animation's packets: a MARK naming it,
   which VIF1 meets before the models that sample it; 0 when records are off. */
uint32_t port_draw_animation(const PortDrawAnimation *animation);

/* ---- The effects' billboards (slice 4a; Sfx_DrawBillboard, VU1 0x4EE) ----------------------------------------- */

/* Sfx_DrawBillboard draws an emitter's particles, each a square facing the screen, one VU1 run (0x4EE) a particle:
   the particle through the chain's camera, its corners its size away on the screen, turned by its angle. The game
   hands the draw (port_draw_billboards: its texture, its pixels, the raise) and then each particle by reference, as
   the DMA controller reads it (FxPrim's first three qwords: read when the frame is sent). The draw's MARK is a kind
   of chain state: the particles' runs after it are its own, in order. The maths: port/include/port/billboard_maths.h.
   Step 4b (--draw native): the game sends VU1 no particle; at the MARK the renderer is handed the draw's particles
   (PortGsBillboards), a run of them with one PRIM at a time. */

/* A particle as VU1 is sent it (FxPrim's first three qwords) */
typedef struct PortDrawParticle {
    float place[3];  /* in the world */
    float cosine;    /* of its turn on the screen (VU1 takes the sine as the root of 1 - cos^2: 0 or more) */
    float st[4];     /* its texture's texels: u0, v0 and u1, v1, the square's two corners */
    float size[2];   /* across and up, in the world's units (through the camera's fourth matrix) */
    uint32_t colour; /* RGBA, R in the low byte, 0x80 is 1 */
    uint32_t flags;  /* PRIM's 11 bits as the game keeps them (VU1 sends 4 | them: a triangle strip, unless the
                        game's own type bits make it another) and PORT_DRAW_PARTICLE_* */
} PortDrawParticle;
#define PORT_DRAW_PARTICLE_PRIM 0x7FFu
#define PORT_DRAW_PARTICLE_SHOWN 0x800u      /* drawn (else VU1 skips it) */
#define PORT_DRAW_PARTICLE_ST_TURNED 0x1000u /* (u0, v0) at the strip's first corner, not (u1, v1) */

/* PortDrawPixels.depth_test for a billboard: drawn only where nearer than the frame's (ZTST greater) */
#define PORT_DEPTH_TEST_GREATER 2u

typedef struct PortDrawBillboards {
    float raise;             /* added to each corner's depth on the screen: 200 for a raised emitter's, else 0 */
    PortDrawTexture texture; /* a textured sprite's (FX_DRAW_TEXTURED_SPRITE: the node's texture, a file's or an
                                animation's); else none */
    PortDrawPixels pixels;   /* FxDraw's: the depth tested greater (or not at all), never written; its blend, PABE;
                                the texture's function */
} PortDrawBillboards;

/* A billboard draw begun (copied). Returns the VIF code the game sends before its particles' packets: a MARK naming
   it; 0 when records are off. */
uint32_t port_draw_billboards(const PortDrawBillboards *billboards);
/* One of the last port_draw_billboards' particles, by reference (read when the frame is sent) */
void port_draw_particle(const PortDrawParticle *particle);

/* ---- The shadows' volumes (slice 4c; ScreenFx_DrawModelOverlay, VU1 0x678) ------------------------------------ */

/* A shadowed model's mesh draws its shadow's volumes: Mdl_DrawWithOverlay sends the mesh's bones (a record,
   port_draw_model, with no batches), then each of its kagg records' triangles to VU1 with a packet of constants, one
   run (0x678) for them all: each triangle facing away from the light drawn out along it, its sides kicked as a strip
   that adds to or subtracts from the count where the shadow is (port/include/port/shadow_maths.h). The game hands
   each kagg record (port_draw_shadow): its MARK is chain state, met where its run is, its bones the record's met
   before it, its camera the chain's. */

/* A kagg triangle as VU1 holds it: each corner x, y, z in 12.4 and w its bone (0-3) */
typedef struct PortDrawShadowTriangle {
    int32_t corners[3][4];
} PortDrawShadowTriangle;

typedef struct PortDrawShadow {
    const int16_t *corners_sent; /* the triangles as the DMA controller reads them (the file's copy that is sent):
                                    after the VIF code that unpacks them (V4-16, signed), four 16-bit numbers a corner,
                                    three corners a triangle; by reference, read when the frame is sent */
    uint32_t triangle_count;
    float light[4];  /* the light's direction times its reach (x, y, z: what each corner is drawn out by), the reach */
    float centre[2]; /* the GS's coordinates the volumes are scaled about (the frame's centre with its offset) */
    float scale[2];  /* ... and by (the depth copy's size over the frame's) */
} PortDrawShadow;

/* A kagg record's triangles drawn (copied; its triangles by reference). Returns the VIF code for its packet's first
   tag: a MARK naming it, or 0 (a NOP) when records are off. */
uint32_t port_draw_shadow(const PortDrawShadow *shadow);

/* (4d) Where the game darkened the frame by its shadows (ScreenFx_EndOffscreen's stretch), the colour it sent: with
   --draw native the game sends no depth copy, no volumes and no stretch, and the volumes of the kagg records met
   since the last stretch are drawn here (port/platform/draw_native.c). Its MARK is chain state. */
typedef struct PortDrawShadowStretch {
    uint32_t colour; /* RGBAQ's R, G, B, A (R in the low byte): the shadow's colour, and its alpha how dark */
} PortDrawShadowStretch;
/* Returns the VIF code for the place: a MARK naming it, or 0 (a NOP) when records are off. */
uint32_t port_draw_shadow_stretch(const PortDrawShadowStretch *stretch);

/* ---- The 2D (slice 5a; Draw_Prim, Ui_FlushSprites, Font_DrawDebugText: VU1 0x786) ------------------------------ */

/* The game builds its 2D packets itself, in the GS's coordinates, and VU1's program 0x786 kicks each as it is (no
   maths). Each of the three hands the port the packet it builds as a record (port_draw_flat): its MARK, chain state,
   is met before the packet's run. Step 5b (--draw native): the game sends no packet; the renderer draws the record
   where its MARK is, by the GS's registers there (the callers write them themselves). */
#define PORT_DRAW_FLAT_VERTICES 64 /* the most a packet has: Ui_FlushSprites' 16 quads, Font_DrawDebugText's 32 sprites */

typedef struct PortDrawFlatVertex {
    float x, y;      /* the GS's coordinates in pixels, XYOFFSET not taken off (the frame's top left: 1728, 1824) */
    uint32_t z;      /* the GS's Z */
    uint32_t colour; /* RGBA, R in the low byte, 0x80 is 1 */
    float u, v;      /* (TME) texels, UV's over 16 (FST); without FST, ST's S and T */
    uint32_t draws;  /* 1: the vertex draws its primitive (its ADC clear); 0: it only places a corner */
} PortDrawFlatVertex;

typedef struct PortDrawFlat {
    uint32_t prim;           /* the GS's PRIM (11 bits): the type, IIP, TME, ABE, FST, CTXT */
    PortDrawTexture texture; /* (TME) the texture Tex_Bind bound last, as a record names it (a file's, an animation's);
                                the caller may have written another TEX0 since: 5b draws by it only where the GS's TEX0
                                is still its */
    uint32_t vertex_count;
    PortDrawFlatVertex vertices[PORT_DRAW_FLAT_VERTICES];
} PortDrawFlat;

/* A 2D packet built (copied). Returns the VIF code for its first tag's free slot: a MARK naming it, or 0 (a NOP)
   when records are off. */
uint32_t port_draw_flat(const PortDrawFlat *flat);

/* 1 when the game makes records (STA_SCENE_RECORD_CHECK, or --draw native) */
int port_draw_records_on(void);
/* --draw native: from now on the batches go to the renderer (port_gs_model_batch), not to VU1; 0: to VU1. Set
   before the game draws (gs.c, at the start, when the renderer takes model batches). */
void port_draw_set_native(int on);
/* 1 with --draw native */
int port_draw_native_on(void);
/* A mesh drawn: the record is copied (and takes the waves and point lights set last). Returns the VIF
   code for its set-up packet's first tag: the record's MARK, or 0 (a NOP) when records are off. */
uint32_t port_draw_model(const PortDrawRecord *record);
/* A batch of the last port_draw_model's mesh, in the order the game sends them. Returns the VIF code the game sends
   in place of the batch's packets with --draw native: the batch's MARK; else 0 (VU1 draws it: its packets as
   before). */
uint32_t port_draw_batch(const PortDrawBatch *batch);
/* (sfx_draw.c) An effect's colour, VU1 0x56 for its batches (material_rows 2) */
void port_draw_effect_colour(const int32_t colour[4]);
/* (Gfx_SendPacket) The frame's packets are sent: what was sent by reference is read now */
void port_draw_frame_sent(void);
/* (Pool_Compact) A pool's block of `bytes` moved from `from` to `to`: the identities of the records made since the
   frame was last sent that lie in it move with it */
void port_draw_moved(const void *from, const void *to, uint32_t bytes);

/* ---- --draw native's tap (port/platform/draw_native.c; VIF1 calls it while port_draw_native_on) ---------------- */

/* VIF1 met a MARK: a camera's or a fog's taken as the chain's state, a record's begun, a batch's drawn */
void port_draw_native_mark(uint32_t mark);

/* What --draw native drew, for the exit log */
typedef struct PortDrawNativeTally {
    uint64_t records, batches;  /* handed to the renderer */
    uint64_t lost;              /* batch MARKs with no record kept for them (none expected) */
    uint64_t not_converted;     /* batches whose vertices could not be converted (not drawn) */
    uint64_t conversions;       /* vertex conversions handed to the renderer */
    uint64_t textures;          /* (slice 3) textures decoded from their files, handed to the renderer */
    uint64_t textured;          /* textured batches drawn with one of those */
    uint64_t textured_by_gs;    /* ... with the GS's (TEX0 where drawn: drawn into VRAM, or not decoded) */
    uint64_t light_maps;        /* (3e) light maps taken from the game's cache, handed to the renderer */
    uint64_t light_mapped;      /* light-mapped passes drawn with one, by the record's pixels */
    uint64_t light_mapped_by_gs; /* ... with the GS's texture and registers (not decoded) */
    uint64_t animations;        /* (3f) animated textures handed to the renderer to draw */
    uint64_t animated;          /* textured batches drawn with one of those (counted in textured too) */
    uint64_t layers_not_decoded; /* animations' layers whose texture was not decoded (not drawn) */
    uint64_t billboards;        /* (4b) billboard draws' runs (a PRIM each) handed to the renderer ... */
    uint64_t particles;         /* ... their particles */
    uint64_t billboards_textured_by_gs; /* runs textured with the GS's (TEX0 where drawn: not decoded) */
    uint64_t particles_fogged;  /* particles with FGE (not drawn fogged: the effects fog their alpha themselves) */
    uint64_t shadows;           /* (4d) stretches whose volumes were handed to the renderer */
    uint64_t shadow_triangles;  /* kagg triangles placed by the maths ... */
    uint64_t shadow_volumes;    /* ... and of them drawn out as volumes (facing away from the light, in view) */
    uint64_t shadow_vertices_lost; /* volumes' vertices past what a stretch holds (not drawn) */
    uint64_t shadows_lost;      /* kagg records no longer kept, or met with no bones' record before them */
    uint64_t flats;             /* (5b) 2D records handed to the renderer ... */
    uint64_t flat_vertices;     /* ... their vertices */
    uint64_t flats_textured;    /* ... textured, naming a texture decoded from its file (or an animation's) */
    uint64_t flats_textured_by_gs; /* ... textured with no texture of their own (the GS's) */
    uint64_t flats_lost;        /* 2D MARKs whose record is no longer kept (not drawn) */
} PortDrawNativeTally;
PortDrawNativeTally port_draw_native_tally(void);

/* ---- The check's taps (port/platform: VIF1, the DMA controller and VU1 call these while the check is on) ---- */

/* 1 when STA_SCENE_RECORD_CHECK is set */
int port_draw_check_on(void);
/* VIF1 met a MARK */
void port_draw_check_mark(uint32_t mark);
/* Channel 1 sent qwords from data (host memory): a batch's vertices are checked against these */
void port_draw_check_sent(const void *data, uint32_t qwords);
/* VU1 starts the program at pc, TOP top, on its data memory (1024 qwords) */
void port_draw_check_run(uint32_t pc, const uint8_t *data, uint32_t top);
/* (step 2b) A mesh program is about to kick the batch's strip at strip_at (its GIF tag; port/platform/vu1_mesh.c,
   the C programs alone): its vertices are checked against the record's maths (port/include/port/model_maths.h) */
void port_draw_check_strip(const uint8_t *data, uint32_t strip_at);
/* (4a) VU1's billboard program (0x4EE, port/platform/vu1_billboard.c) is about to kick its particle's packet at
   packet_at (its GIF tag): the corners are checked against the maths (port/include/port/billboard_maths.h) */
void port_draw_check_billboard(const uint8_t *data, uint32_t packet_at);
/* (4c) VU1's shadow program (0x678, port/platform/vu1_screen_model.c) is about to kick a triangle's sides: they are
   checked against the maths (port/include/port/shadow_maths.h) */
typedef struct PortDrawShadowKick {
    uint32_t triangle;  /* from 0 in its run */
    uint32_t packet_at; /* the qword of the packet's GIF tag */
} PortDrawShadowKick;
void port_draw_check_shadow(const uint8_t *data, PortDrawShadowKick kick);

/* What the check found so far, for the tests and the exit log */
typedef struct PortDrawCheckTally {
    uint64_t records, batches;  /* checked */
    uint64_t mismatches;        /* batches with a field unlike VU1's */
    uint64_t unrecorded;        /* mesh runs with no record batch for them */
    uint64_t unrun;             /* record batches VU1 never ran */
    uint64_t strips;            /* (2b) strips compared vertex by vertex with the record's maths */
    uint64_t vertices;          /* their vertices */
    uint64_t vertex_mismatches; /* vertices placed, coloured or fogged unlike VU1's */
    uint64_t degenerate;        /* vertices at w 0 (no place to compare: an area's first frames, no camera yet) */
    uint64_t not_compared;      /* strips not compared: the record unlike VU1's input, or its block not converted */
    uint64_t particles;         /* (4a) billboard runs (0x4EE) checked against their particle's record */
    uint64_t particle_mismatches; /* ... their input unlike the record's (the camera, the raise, the particle) */
    uint64_t particles_unrecorded; /* 0x4EE runs with no particle recorded for them */
    uint64_t particles_unrun;   /* particles recorded that VU1 never ran */
    uint64_t particles_placed;  /* particles whose packet (or none) was compared with the maths */
    uint64_t particles_misplaced; /* ... unlike VU1's: a corner's place, depth or S T, the colour, PRIM, drawn or not */
    uint64_t shadows;           /* (4c) shadow runs (0x678) checked against their kagg record */
    uint64_t shadow_mismatches; /* ... their input unlike the record's (the triangles, constants, bones, camera) */
    uint64_t shadows_unrecorded; /* 0x678 runs with no kagg record for them */
    uint64_t shadows_unrun;     /* kagg records VU1 never ran */
    uint64_t shadow_triangles;  /* triangles whose sides (or none) were compared with the maths */
    uint64_t shadow_misplaced;  /* ... unlike VU1's: a point's place or depth, a side's sign, kicked or not */
    uint64_t flats;             /* (5a) 2D runs (0x786) checked against their record */
    uint64_t flat_mismatches;   /* ... their packet unlike the record (PRIM, a vertex, the count) */
    uint64_t flats_unrecorded;  /* 0x786 runs with no 2D record for them */
    uint64_t flats_unrun;       /* 2D records VU1 never ran */
} PortDrawCheckTally;
PortDrawCheckTally port_draw_check_tally(void);

#ifdef __cplusplus
}
#endif

#endif
