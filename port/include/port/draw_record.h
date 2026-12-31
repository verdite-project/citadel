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
   camera and the fog are not in the record. The renderer and the check take them from the chain,
   where port_draw_camera's and port_draw_fog's MARKs put them.

   The VIF MARK in a mesh's first tag names its record (bit 15 clear). With --draw native the port converts the
   batches at this point, skipping the mesh uploads and VU1 runs when the record is complete. Each batch is drawn
   where its MSCAL appears in the chain, using the renderer's current GS material state. The actual tags remain
   available when a record is missing, a block does not convert, or a reference draw is needed.

   STA_SCENE_RECORD_CHECK=1 runs VU1 alongside the records. At each batch it checks the inputs against VU1 memory
   and compares the strip VU1 kicks to the output of port_model_place (port/platform/draw_record_check.c).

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
#define PORT_DRAW_MAP_PART 0x2u /* a rigid area part drawn by Mdl_DrawBoneMesh */
#define PORT_DRAW_EFFECT 0x4u /* effect meshes inherit the depth mask selected by earlier effect draws */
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

/* A joint of a model's skeleton, for the pictures between game frames (port/gs/scene/scn_skeleton.h) */
typedef struct PortDrawJoint {
    float world[4][4]; /* where the game has it, as bones below */
    uint32_t parent;   /* the joint it hangs on, before it in the skeleton; its own number: on none */
} PortDrawJoint;

typedef struct PortDrawSkeleton {
    uint64_t identity; /* its model's, as PortDrawRecord's */
    uint32_t motion;   /* the animation it is posed by, and how far in that is; below 0 while the game blends into it */
    float motion_s;
    const PortDrawJoint *joints;
    uint32_t count;
} PortDrawSkeleton;

/* The skeleton the meshes drawn next hang on: a copy, kept as long as their records. Returns its number for
   PortDrawRecord.skeleton (the last one's again when nothing in it changed), or 0 when records are off or there are
   too many joints. */
#define PORT_DRAW_JOINTS 256 /* a model's most (MdlBone.index is a byte) */
uint64_t port_draw_skeleton(const PortDrawSkeleton *skeleton);

typedef struct PortDrawRecord {
    uint64_t identity;                      /* instance serial, carried with the MdlInst through pool compaction */
    uint64_t skeleton;                      /* port_draw_skeleton's; 0: none, its bones stand alone */
    uint32_t joints[PORT_DRAW_BONES];       /* with a skeleton: which of its joints each of bones is */
    uint32_t mesh;                          /* the mesh's index in its model */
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

/* The material chosen by Mdl_SetTestMode/Mdl_BindMaterial or Sfx_DrawBillboard, before packing.
   valid=0 asks for the compatibility state. A/B/D select source (0), destination (1) or zero (2).
   C selects source alpha (0), destination alpha (1) or alpha_fix (2), where 128 is one.
   alpha_test means alpha > alpha_ref. A failed test discards. The game's always-fail FB_ONLY
   mode is represented directly as alpha_test=0 and depth_write=0. depth_test is 1 always,
   2 greater or equal, 3 greater. Context 0 is the normal target and 1 is the light map.
   texture_function is 0 modulate, 1 decal, 2 highlight, 3 highlight2. UV is in texels. */
typedef struct PortDrawMaterial {
    uint32_t fog_rgb;
    uint8_t valid, textured, gouraud, fog, blend, pabe;
    uint8_t alpha_a, alpha_b, alpha_c, alpha_d, alpha_fix;
    uint8_t alpha_test, alpha_ref, depth_test, depth_write;
    uint8_t linear, clamp_u, clamp_v, texture_alpha, texture_function, uv, context;
} PortDrawMaterial;

typedef struct PortDrawBatch {
    const void *file;          /* the model file (its MemPoolBlock: the same while the file is loaded, though the pool
                                  may move the file's bytes) */
    uint32_t vertex_offset;    /* the batch's vertices, in bytes from the file's start: the VIF codes and data that
                                  unpack them (2b converts them once, keyed by file and offset) */
    uint32_t vertex_qwords;
    const void *vertices_sent; /* (the check's) where the DMA controller reads them this frame: the file's place
                                  after the pool's compaction, Pool_Compact, which runs before the frame is sent */
    uint32_t vertex_count;
    uint32_t index;            /* in the mesh before culling */
    const struct PortModelTexture *texture; /* static file texture if available */
    PortDrawMaterial surface;
    const struct PortModelTexture *light_map;
    PortDrawPass pass;
    uint32_t prim;             /* PORT_PRIM_* */
    int32_t material[4][4];    /* the material's colours as VU1 has them (0x54-0x57: MdlMaterial's first 32 bytes,
                                  4.12) */
    uint32_t material_rows;    /* of them the batch's material sent: 4, or an effect's 2 (Mdl_BindMaterial with
                                  drawing_effects), whose third is port_draw_effect_colour's and fourth unused */
} PortDrawBatch;

/* 1 when the game makes records (native drawing or STA_SCENE_RECORD_CHECK) */
int port_draw_records_on(void);
int port_draw_native_on(void);
/* Whether to update the weighted fog blend. A zero-weight native frame
   reuses the previous blend. Keep unmodified inputs for packet comparisons,
   unless STA_SAME_LIGHT is set: then every way of drawing has the corrected fog. */
int port_draw_blend_fog(float total);
/* A mesh drawn: the record is copied (and takes the waves and point lights set last). Returns the VIF
   code for its set-up packet's first tag: the record's MARK, or 0 (a NOP) when records are off. */
uint32_t port_draw_model(const PortDrawRecord *record);
/* A batch of the last port_draw_model's mesh, in the order the game sends them */
void port_draw_batch(const PortDrawBatch *batch);
/* (sfx_draw.c) An effect's colour, VU1 0x56 for its batches (material_rows 2) */
void port_draw_effect_colour(const int32_t colour[4]);
/* (Gfx_SendPacket) The frame's packets are sent: what was sent by reference is read now */
void port_draw_frame_sent(void);

/* Native drawing. The renderer takes records synchronously in chain order. When the reference renderer, a
   recording or a developer check needs the PS2 draws too, VU1 also runs and only those consumers get its kicks. */
struct PortGsModel;
void port_draw_set_renderer(void (*draw)(const struct PortGsModel *), int need_packets);
/* FxPrim's first three qwords stay in the game's double buffer. Read them when the chain reaches
   this particle, after the game has applied fog, before VU1 would have run 0x4EE. */
struct PortGsBillboard;
void port_draw_set_billboard_renderer(void (*draw)(const struct PortGsBillboard *));
int port_draw_billboards_on(void);
uint32_t port_draw_billboard(const void *sprite, uint64_t identity, float depth_bias, const struct PortModelTexture *texture);
/* A beam of light and the spot where it ends (the gun's laser: the game's src/game/player/gun_laser.c). Not the PS2's:
   there is no packet or VU1 program behind it, so it draws only where port_draw_beams_on() says. It lies in a frame
   of its own, the aim's: the origin at the eye, z along the aim. Between two game frames the frame turns and the ends
   move along it, so the beam swings with the view whatever distance it ends at. */
typedef struct PortDrawBeam {
    uint64_t identity;    /* the same from frame to frame */
    PortDrawMatrix frame; /* the aim's to the world, a turn and a place */
    float from[3], to[3]; /* the ends, in the frame; the spot lies at `to`, facing back along z */
    float half_width;     /* the world's units, as the spot's radius; both are kept to a pixel or so far off */
    float spot_radius;
    uint32_t rgba;        /* R in the low byte, alpha 128 full: added to what is behind it */
} PortDrawBeam;
struct PortGsBeam;
void port_draw_set_beam_renderer(void (*draw)(const struct PortGsBeam *));
int port_draw_beams_on(void);
/* A beam drawn where the tag holding the returned VIF code lies in the frame's chain (0, a NOP: beams are off) */
uint32_t port_draw_beam(const PortDrawBeam *beam);
/* One KAGG packet belonging to the most recent mesh setup. dir[3] scales the extrusion. */
struct PortGsShadow;
void port_draw_set_shadow_renderer(void (*draw)(const struct PortGsShadow *));
void port_draw_shadow(const void *vertices_sent, uint32_t qwords, uint32_t count, const float dir[4],
                      uint32_t width, uint32_t height);
/* Additional material state, attached before the game emits the corresponding packet. */
void port_draw_fog_colour(uint32_t mark, uint32_t rgb);
uint32_t port_draw_effect_reset(void);
void port_draw_billboard_material(uint32_t mark, const PortDrawMaterial *surface);

/* A native consumer opts in immediately before Tex_Bind. Other consumers keep that slot shared.
   The original transfer packet remains in the chain for checks, state restores and fallback. */
#define PORT_TEXTURE_MARK 0x07050000u
#define PORT_LIGHT_MAP_MARK (PORT_TEXTURE_MARK | 0x100u)
#define PORT_ANIMATION_MARK 0x07060000u
void port_draw_texture_begin(void);
void port_draw_texture_native(uint32_t slot);
void port_draw_texture_bind(uint32_t slot);
void port_draw_texture_reset(void);
void port_draw_animation_source(uint32_t slot);
void port_draw_animation_target(uint32_t slot, int ready);
void port_draw_texture_upload(uint32_t slot, uint32_t bytes);
int port_draw_skip_texture(uint32_t mark);

void port_draw_mark(uint32_t code);
int port_draw_skip_upload(uint32_t code, uint32_t qwords);
int port_draw_skip_vertices(const void *data, uint32_t qwords);
int port_draw_skip_run(uint32_t pc);
int port_draw_reference_only(void);
void port_draw_run_end(void);
void port_draw_chain_end(void);
void port_draw_forget(void);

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
} PortDrawCheckTally;
PortDrawCheckTally port_draw_check_tally(void);

#ifdef __cplusplus
}
#endif

#endif
