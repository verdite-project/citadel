/* The GS renderers behind port/platform/gs.c: the native one (port/gs/native/, --renderer native), the scene renderer
   (port/gs/scene/, --renderer scene) and paraLLEl-GS (port/gs/gs_parallel.cpp, --renderer gs). Each is a table of the
   calls below. All calls on the game's thread (the scene renderer draws on a thread of its own behind them). */
#ifndef PORT_GS_BACKEND_H
#define PORT_GS_BACKEND_H


#include <stddef.h>
#include <stdint.h>

#include "port/draw_record.h"

struct PortStateIo;
struct PortScreenLook; /* port/include/port/screen_shader.h */
struct PortModelSetup; /* port/include/port/model_maths.h */
struct PortModelVertex; /* port/include/port/model_vertices.h */

#define PORT_GS_FRAME_PIXELS (2048u * 2048u)
#define PORT_GS_SCALE_MOST 6 /* the most a renderer draws a GS pixel across or down (a 640-wide picture: 3840) */

/* What a vsync is asked for of its picture, and what it gave (bits) */
enum {
    PORT_GS_PIXELS = 1, /* rgba at the picture's own size (--dump-frames, comparing, a window that takes pixels) */
    PORT_GS_SMALL = 2,  /* rgba at the GS's own size or more: a renderer drawing bigger may give them smaller (the
                           flash recorder). PORT_GS_PIXELS, when given, does for it too. */
    PORT_GS_IMAGE = 4,  /* the picture left on the renderer's device (PortGsDevice): image */
};

/* A picture on the renderer's device: a VkImage, VK_FORMAT_R8G8B8A8_UNORM, in VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
   between vsyncs, the picture at its top left. It is the renderer's, made at open and kept until close; it holds this
   picture until the next vsync. A user on the renderer's queue samples it in the fragment shader, submitted before
   the next vsync: the renderer's next write waits for that. */
typedef struct {
    uint64_t handle;              /* VkImage */
    uint32_t width, height;       /* the picture's */
    uint32_t image_width, image_height; /* the image's: the picture's right column and bottom row are repeated past
                                           it, so a filter that reads one texel beyond sees the picture's edge */
} PortGsImage;

/* A picture as scanned out. */
typedef struct {
    uint32_t width, height; /* rgba's */
    uint32_t *rgba;         /* PORT_GS_FRAME_PIXELS, the caller's: R in the low byte */
    unsigned want;          /* PORT_GS_* asked for: a renderer without PORT_GS_IMAGE gives pixels whatever it asks */
    PortGsImage image;      /* with PORT_GS_IMAGE given */
    double shown_s;         /* asked: when the window shows this vblank's picture (port_wall_seconds); 0: now. A
                               renderer with take_picture hands its image out there, at that time, not here. */
    float phase;            /* asked: the moment that picture shows, as a phase of the vblank from its own (0 to 1;
                               on the pictures' clock it is shown at a tick up to one after the vblank's moment,
                               port/include/port/pacing.h): a renderer making pictures between shows it at that
                               phase, as it does its pictures between */
} PortGsFrame;

/* A renderer's Vulkan device, for a window that draws on it (port/include/port/window.h). The instance has the
   surface extensions the loader offers, the device VK_KHR_swapchain. Its queue (the family's first) is shared by the
   renderer and the window: each uses it holding lock_queue (a renderer drawing on a thread of its own submits from
   there; Holyland's pcr_queue_lock), which may be taken again by the thread holding it. */
typedef struct PortGsDevice {
    void *instance;        /* VkInstance */
    void *physical_device; /* VkPhysicalDevice */
    void *device;          /* VkDevice */
    uint32_t queue_family; /* graphics and compute */
    void (*lock_queue)(void);
    void (*unlock_queue)(void);
} PortGsDevice;

/* A mesh batch as VU1's mesh programs draw it (port/platform/vu1_mesh.c, MSCAL 0x096 and 0x372): a triangle strip
   in object space, its colours lit, with the matrices that place it. A renderer that takes it (--native-draw) does
   the transform, the divide and the clipping itself, where VU1 kicks the strip; the others are given the strip. */
enum {
    PORT_GS_MESH_DRAWN = 1,   /* the triangle this vertex ends is drawn (the batch's ADC clear) */
    PORT_GS_MESH_CLIPPED = 2, /* ... and it crosses the clip volume: VU1 leaves it to its clipper, and the strip's
                                 XYZF2 for it is no place to go by */
    PORT_GS_MESH_BETWEEN_ONLY = 4, /* ... drawn in pictures between only: a game frame draws the clipper's pieces of
                                      it (PortGsRenderer::frame_piece), which do not move, or nothing of it (a batch
                                      VU1 drew nothing of, port_gs_mesh_left_out) */
};

typedef struct {
    float x, y, z;   /* object space */
    uint32_t matrix; /* which of the mesh's matrices place it: 0 to 3 */
    float s, t, q;   /* the texture coordinates before the divide (the strip's ST is these times 1/w) */
    uint32_t rgba;   /* lit; R in the low byte */
    uint32_t flags;  /* PORT_GS_MESH_* */
} PortGsMeshVertex;

typedef struct PortGsMesh {
    const void *strip;   /* the strip as VU1 kicks it on PATH1: its GIF tag, then ST, RGBAQ and XYZF2 a vertex */
    size_t strip_bytes;
    const PortGsMeshVertex *vertices; /* the strip's, in its order */
    uint32_t count;
    /* VU1's matrices, each four columns of four (as its memory holds them): object to the GS's screen (x and y
       in GS pixels before XYOFFSET is taken off, z the GS's Z, after the divide by w), and object to clip space
       (inside where |x|, |y| and |z| are at most w) */
    float screen[4][16];
    float clip[4][16];
    /* fog = min(max((fog[1] - w) * fog[2], fog[3]), fog[0]); the GS's F is (int)(fog * 4096) >> 3 */
    float fog[4];
    int clip_test; /* 1 (MSCAL 0x096): clipped against clip[], fog by its w; 0 (0x372): not clipped, fog by the
                      screen's w */
    int view_fixed; /* 1: drawn in the game's view layers (port/include/port/draw_layers.h: the first-person arms and
                       held item), fixed to the view, not to the world (port_gs_mesh sets it) */
} PortGsMesh;

/* An animated texture the renderer draws (--draw native; docs/plans/native-renderer.md, step 3f; draw_record.h's
   PortDrawAnimation) where the game drew it into VRAM: each layer's texture by its decode's serial (given before),
   drawn over the one before into a texture of the renderer's own, kept for the animation's slot. A model batch
   samples it by PORT_GS_ANIMATION_TEXTURE(slot) as its texture. */
#define PORT_GS_ANIMATION_TEXTURE(slot) (0x8000000000000000ull | (uint64_t)(slot)) /* (no decode's serial) */
typedef struct PortGsAnimationLayer {
    uint64_t texture;   /* the decode's serial (PortModelTexture.serial) */
    uint64_t tex1;      /* its TEX1: how it is filtered */
    uint32_t colour;
    uint32_t prim;      /* PORT_PRIM_* */
    PortDrawPixels pixels;
    uint32_t sprite_count;
    PortDrawSprite sprites[PORT_DRAW_ANIMATION_SPRITES];
} PortGsAnimationLayer;
typedef struct PortGsAnimation {
    uint32_t slot;
    uint32_t width, height;
    uint64_t tex1;
    uint32_t vram_base; /* (STA_SCENE_TEXANIM_CHECK's) where the game draws it in VRAM (TBP0): compared with that */
    uint32_t layer_count;
    PortGsAnimationLayer layers[PORT_DRAW_ANIMATION_LAYERS];
} PortGsAnimation;

/* A model batch drawn from its draw record (--draw native; docs/plans/native-renderer.md, step 2c), where VU1 would
   have kicked its strip: the game sends VU1 no batch, the port hands the renderer the record's set-up
   (PortGsRenderer::model) and then each of its batches (model_batch). The renderer places, lights and fogs the
   batch's vertices on the GPU (port/gs/scene/shaders/scn_model.vert, the maths of port/include/port/model_maths.h),
   from its copy of them (model_vertices), and draws them with the GS's registers as they are there, its PRIM
   `prim`. */
typedef struct PortGsModelBatch {
    uint64_t vertices;     /* its vertices: the conversion's serial (PortModelBatchVertices.serial), given before */
    uint64_t prim;         /* the PRIM VU1's kick would have set (the batch's GIF tag) */
    uint64_t texture;      /* its texture: the decode's serial (PortModelTexture.serial), given before, or an
                              animation's (PORT_GS_ANIMATION_TEXTURE); 0: the GS's (TEX0 where it is drawn) */
    uint32_t pass;         /* PortModelPass: of the light map's two, one batch each */
    uint32_t has_pixels;   /* 1: its pixels drawn as `pixels` says (slice 3c); 0: as the GS's registers say (the
                              light map's pass, context 2's) */
    float material[3][4];  /* PortModelMaterial */
    PortDrawPixels pixels;
} PortGsModelBatch;

/* Where a record's model is, for the pictures between (docs/plans/native-renderer.md, step 2d): handed with its
   set-up (PortGsRenderer::model). The renderer finds the record again in the next game frame by its identity and
   mesh (of several draws of one, the n-th by the n-th), moves its bones t of the way by their own turn and move, and
   sees them through the camera t of the way; fixed to the view (the first-person arms), the bones as the eye sees
   them (view times bone) are moved instead. Matrices are VU layout (draw_record.h's). */
typedef struct PortGsModelPlace {
    uint64_t identity;      /* PortDrawRecord.identity: the model instance, where it is when the frame is sent */
    uint32_t mesh;          /* PortDrawRecord.mesh */
    uint32_t bone_count;    /* of bones: 1 to 4 */
    int view_fixed;         /* 1: drawn in the game's view layers (as PortGsMesh's) */
    uint32_t unused;
    float bones[4][4][4];   /* PortDrawRecord.bones: the bones to the world */
    float camera[2][4][4];  /* the chain's camera there: 0 the world to the screen, 1 to the clip test's space (VU1
                               0x00, 0x04; the set-up's screen and clip are these times the bones) */
    float view[4][4];       /* the frame's view, the world to the eye's space (VU1 0x10): camera = projection view */
} PortGsModelPlace;

/* An effect's billboards drawn from their records (--draw native; docs/plans/native-renderer.md, step 4b), where VU1
   would have kicked their squares: the game sends VU1 no particle, the port hands the renderer a billboard draw's
   particles, a run of them with one PRIM at a time. The renderer places each (port/gs/scene/shaders/scn_billboard.vert,
   the maths of port/include/port/billboard_maths.h) through the chain's camera, kept as a record's place with no bone
   so pictures between move the particles with the camera and instant mouse look turns them, and draws them by the
   game's pixels with the GS's frame and depth buffers where they are. Matrices are VU layout. */
typedef struct PortGsBillboards {
    uint64_t prim;            /* the GS PRIM VU1's packets would have set (PortBillboardPlaced.prim) */
    uint64_t texture;         /* the decode's serial (given before), an animation's (PORT_GS_ANIMATION_TEXTURE), or 0:
                                 the GS's (TEX0 where drawn) */
    PortDrawPixels pixels;    /* the draw's (PortDrawBillboards.pixels) */
    float raise;              /* PortDrawBillboards.raise */
    int view_fixed;           /* 1: drawn in the game's view layers (port_gs_billboards sets it, as port_gs_model) */
    float camera[4][4][4];    /* the chain's camera there (VU1 0x00-0x0F) */
    float view[4][4];         /* the frame's view (VU1 0x10) */
    const PortDrawParticle *particles; /* the caller's, until the call returns */
    uint32_t particle_count;
} PortGsBillboards;

/* A frame's shadows drawn from their records (--draw native; docs/plans/native-renderer.md, step 4d), where the game's
   stretch was: the volumes of each kagg record met since the last, placed by port/include/port/shadow_maths.h at the
   frame's own size (not the 256x256 count the game draws), each of their triangles adding to the count or subtracting
   from it. The renderer counts them against the frame's depth and darkens the frame where they leave shadow
   (port/gs/scene/scn_shadow.h), by the GS's registers there: context 1's FRAME, ZBUF, SCISSOR and XYOFFSET, and TEXA,
   with the PRIM the stretch would have set. */
typedef struct PortGsShadowVertex {
    float x, y; /* the GS's coordinates (XYOFFSET not taken off), pixels */
    float z;    /* the GS's Z (as XYZF2 takes VU1's word: its bits 4 to 27) */
    float sign; /* its triangle's: +1 adds to the count, -1 subtracts */
} PortGsShadowVertex;

typedef struct PortGsShadows {
    uint64_t prim;   /* the stretch's PRIM (a sprite, context 1): the registers it is drawn by */
    uint32_t colour; /* PortDrawShadowStretch.colour */
    const PortGsShadowVertex *vertices; /* three a triangle; the caller's, until the call returns */
    uint32_t vertex_count;
} PortGsShadows;

/* The 2D drawn from its records (--draw native; docs/plans/native-renderer.md, step 5b), where VU1 would have kicked
   its packet: the game sends VU1 no 2D packet, the port hands the renderer the record (its vertices squeezed for the
   widescreen first: port/include/port/gs_squeeze.h). The renderer takes its vertices as the packet's register writes
   would come (PRIM, then each vertex's colour, texture place and place: the GS's queue forms the primitives, and the
   registers are left as the packet left them) and draws them by the GS's registers there, the colour's maths in
   float; textured with the file's texture where the GS's TEX0 is the one it was bound with (else the GS's: a
   picture the GS drew, the debug font). */
typedef struct PortGsFlat {
    uint64_t prim;    /* PortDrawFlat.prim */
    uint64_t texture; /* (TME) the decode's serial (given before), an animation's (PORT_GS_ANIMATION_TEXTURE), or 0: the
                         GS's */
    uint64_t tex0;    /* its TEX0 as bound (PortDrawTexture.tex0): the texture is drawn only where the GS's is this */
    const PortDrawFlatVertex *vertices; /* the caller's, until the call returns */
    uint32_t vertex_count;
} PortGsFlat;

/* When a vblank's picture comes out of vsync. */
typedef enum {
    PORT_GS_PICTURE_SAME_VBLANK, /* vsync waits for the vblank's work: the picture is that vblank's */
    PORT_GS_PICTURE_LATER,       /* vsync waits only for older work, so the GPU draws while the game makes the next
                                    frame: the picture is an earlier vblank's (the native renderer's is two before) */
} PortGsPacing;

typedef struct {
    const char *name;
    /* Starts the renderer on a Vulkan device; 0 when there is none it can use (it says why on stderr). A renderer
       may give its pictures at the same vblank whatever the pacing asks. scale: the pictures' size against the GS's,
       1 to 3 (--scale); a renderer that draws only at the GS's own size draws at 1 whatever it is asked. */
    int (*open)(PortGsPacing pacing, uint32_t scale_x, uint32_t scale_y);
    /* Takes it down (before exit). Nothing may call it after, and nothing may still use its device. */
    void (*close)(void);
    /* A GIF packet on PATH1, 2 or 3: whole qwords. */
    void (*gif)(int path, const void *data, size_t bytes);
    /* A vblank: the privileged registers PMODE..BGCOLOR (0xF0 bytes, a register every 16 bytes) and the field (0
       even, 1 odd). With frame, the picture is given as frame->want asks; returns the PORT_GS_* bits given (0: no
       picture). A renderer asked for PORT_GS_PIXELS or PORT_GS_SMALL at each vblank gives them without waiting
       for the GPU; asked only now and then, it may wait. */
    int (*vsync)(const uint64_t *privileged, int field, PortGsFrame *frame);
    /* Its device, for the window; NULL (the member or what it returns) when it has none to share. Valid from open
       to close. */
    const PortGsDevice *(*device)(void);
    /* A mesh batch, where VU1 kicks its strip: drawn whole, the triangles VU1's clipper would cut among them (its
       pieces are not given). NULL when the renderer takes only packets. */
    void (*mesh)(const PortGsMesh *mesh);
    /* Pictures a second in play: 30 (the default) shows each of the game's frames for both its vblanks, as the PS2;
       60 shows at the vblank between them a picture between (docs/SCENE_RENDERER.md, "Pictures between"): the frame
       drawn for the next vblank, its meshes moved half way back to where the frame shown has them. 120, 180 and 240
       offer pictures between at moments within each vblank too (between). It needs the meshes
       (PortGsRenderer::mesh). At any vblank (the developer menu changes it); NULL when the renderer makes none. */
    void (*set_frame_rate)(int pictures_a_second);

    /* Pictures at their times (docs/SCENE_RENDERER.md, "Pictures at their times"; Holyland's scene renderer): a renderer
       drawing on a thread of its own hands each picture for the window out when it is made, with the time it is to
       be shown; the window takes them by their times. NULL (both) for a renderer that gives its image in vsync. */
    /* A picture between offered (above 60 a second): `phase` (0 to 1) of a vblank after the last vsync's own picture,
       to be shown at shown_s (port_wall_seconds). Drawn by pull: when the GPU has room, begun no sooner than its cost
       before its time, left out when its moment has passed. */
    void (*between)(float phase, double shown_s);
    /* The newest picture handed out whose time has come by now_s: 1 and *image (the renderer's, held until a few
       vblanks on), the ones before it passed (not shown); 0 when none has. *next_s: when the next one handed out is
       shown (0: none handed out yet). */
    int (*take_picture)(double now_s, PortGsImage *image, double *next_s);
    /* A piece of VU1's clipper, a GIF packet on PATH1, drawn in the game's own frames only: it stands in for a mesh
       triangle marked PORT_GS_MESH_BETWEEN_ONLY, which the pictures between draw whole and moved. NULL when the
       renderer takes no meshes. */
    void (*frame_piece)(const void *data, size_t bytes);
    /* Save states (port/include/port/savestate.h): the GS as the renderer holds it (its memory with every buffer's
       newest pixels, its registers, what the scanout keeps of the last pictures) written into a state or read back
       from one through io, between vblanks. NULL: the renderer takes no save states. */
    void (*state)(struct PortStateIo *io);
    /* The picture's anti-aliasing from now on: PORT_AA_* (port/include/port/antialias.h). NULL: the renderer has
       none (its picture as drawn). */
    void (*set_antialias)(int method);
    /* Anisotropic filtering from the next scene on: up to taps reads along a pixel's footprint (port/anisotropy.h;
       1 off). NULL: the renderer has none. */
    void (*set_anisotropy)(int taps);
    /* The screen shader from the next picture on: PORT_SCREEN_* and its settings (port/include/port/screen_shader.h),
       copied. NULL: the renderer has none (its picture as drawn). */
    void (*set_screen)(int shader, const struct PortScreenLook *look);
    /* (the game's thread, between vblanks) Draws at scale_x across and scale_y down from the next vblank on (1 to
       PORT_GS_SCALE_MOST): its GS memory kept, every surface and picture image made again at the new size, the
       pictures handed out and not yet taken let go of. Returns once done: 1, or 0 when it could not (it draws as
       before). The window must have let go of the renderer's picture images first (port_window_forget_pictures).
       NULL: the scale is the one it opened with. */
    int (*set_scale)(uint32_t scale_x, uint32_t scale_y);
    /* Its GPU and driver for a problem report (port/include/port/problem_report.h), a fact a line into out (size
       bytes, always ended). Any thread, from open to close. NULL: the renderer says nothing of it. */
    void (*describe)(char *out, size_t size);
    /* A GIF packet on PATH1 of the world projected by VU1 through the frame's view onto it (PORT_GS_KICKS_WORLD
       outside the view's layers: the mesh batches drawn as packets, the clipper's pieces, the effects' billboards):
       drawn as gif draws it, its triangles turned by instant mouse look as the meshes are
       (port/include/port/mouse_lead.h). NULL: given to gif. */
    void (*world_gif)(const void *data, size_t bytes);

    /* Model batches from their draw records (PortGsModelBatch; --draw native). NULL (all four): the renderer takes
       none, and the game sends VU1 its batches. */
    /* A conversion's vertices (port/include/port/model_vertices.h), kept by its serial until model_vertices_dropped;
       copied */
    void (*model_vertices)(uint64_t serial, const struct PortModelVertex *vertices, uint32_t count,
                           const float (*targets)[4], uint32_t target_count);
    void (*model_vertices_dropped)(uint64_t serial);
    /* A texture decoded from its file (port/include/port/model_textures.h): its levels (level 0 first, each half the
       last, at least 1), RGBA8 with the GS's alpha, kept by its serial until model_texture_dropped; copied */
    void (*model_texture)(uint64_t serial, const uint32_t *texels, uint32_t width, uint32_t height, uint32_t levels);
    void (*model_texture_dropped)(uint64_t serial);
    /* A record's set-up (port/include/port/model_maths.h) and where it is (PortGsModelPlace), copied: its batches
       follow */
    void (*model)(const struct PortModelSetup *setup, const PortGsModelPlace *place);
    /* One of the last set-up's batches */
    void (*model_batch)(const PortGsModelBatch *batch);
    /* An animated texture drawn (PortGsAnimation, copied), before the batches that sample it */
    void (*model_animation)(const PortGsAnimation *animation);
    /* An effect's billboards (PortGsBillboards; its particles copied). NULL: the game's billboards are drawn by VU1
       (the renderer takes no model batches either) */
    void (*billboards)(const PortGsBillboards *billboards);
    /* (4d) A frame's shadows (PortGsShadows; its vertices copied). NULL: drawn the game's way (the renderer takes no
       model batches either) */
    void (*shadows)(const PortGsShadows *shadows);
    /* (5b) A 2D record (PortGsFlat; its vertices copied). NULL: the game's 2D is drawn by VU1's packets (the renderer
       takes no model batches either) */
    void (*flat)(const PortGsFlat *flat);
} PortGsRenderer;

extern const PortGsRenderer port_gs_native;   /* port/gs/native/gs_vulkan.c */
extern const PortGsRenderer port_gs_scene;    /* port/gs/scene/scn_vulkan.cpp */
extern const PortGsRenderer port_gs_parallel; /* port/gs/gs_parallel.cpp */

#endif
