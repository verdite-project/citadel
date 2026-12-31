/* The GS renderers behind port/platform/gs.c: the native one (port/gs/native/, --renderer native), the scene renderer
   (port/gs/scene/, --renderer scene) and paraLLEl-GS (port/gs/gs_parallel.cpp, --renderer gs). Each is a table of the
   calls below. All calls on the game's thread (the scene renderer draws on a thread of its own behind them). */
#ifndef PORT_GS_BACKEND_H
#define PORT_GS_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#include "port/model_maths.h"
#include "port/model_texture.h"

struct PortStateIo;
struct PortScreenLook; /* port/include/port/screen_shader.h */

#define PORT_GS_FRAME_PIXELS (3840u * 3072u)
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
    int never_shown;        /* asked: no tick of the pictures' clock falls in this vblank (45 pictures a second, a game
                               speed), so its picture is not shown: a renderer with take_picture
                               hands none out, and need not draw it */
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

/* One batch after the game's material register writes. Copy everything kept past the callback (including the
   vertices before handing work to another thread). A light map gets a second callback with its own PRIM and pass. */
typedef struct PortGsModel {
    const PortModelSetup *setup;
    PortModelBatchVertices vertices;
    PortModelMaterial material;
    PortModelPass pass;
    uint32_t prim; /* raw GS PRIM, including the context */
    uint64_t identity;
    uint32_t mesh, batch; /* indices in the model, before culling */
    uint32_t serial;      /* record number, shared by its batches */
    uint32_t layer;       /* layer table index, 0 to 5 */
    int view_fixed;
    const PortModelState *state;
    const PortModelTexture *texture;
    PortDrawMaterial surface;
    PortDrawSkeleton skeleton; /* state->record->skeleton's; joints NULL: none */
} PortGsModel;

/* One active Sfx_DrawBillboard particle. Position is in the world, size is before projection,
   UV is the rectangle in texels, depth_bias is applied before the scale of 16. Draw in chain order. */
typedef struct PortGsBillboard {
    uint64_t identity;
    PortDrawMatrix camera[4], view;
    float position[3], cosine;
    float uv[4];
    float size[2];
    float depth_bias;
    uint32_t rgba, prim;
    int flip_uv; /* 0x1000, FxPrim.even_half_turn. Reverse the UV corners when clear. */
    int view_fixed;
    uint32_t layer;
    const PortModelTexture *texture;
    PortDrawMaterial surface;
} PortGsBillboard;

/* A beam (port_draw_beam) with the cameras it is seen by. Draw in chain order. */
typedef struct PortGsBeam {
    PortDrawBeam beam;
    PortDrawMatrix camera[4], view;
    uint32_t prim;
    int view_fixed;
    uint32_t layer;
    PortDrawMaterial surface;
} PortGsBeam;

/* A KAGG record, decoded and copied by value. count is the number of triangles. */
#define PORT_SHADOW_TRIANGLES 64
enum { PORT_GS_SHADOW_VOLUME, PORT_GS_SHADOW_BEGIN, PORT_GS_SHADOW_END };

typedef struct PortGsShadowPass {
    uint32_t phase, width, height, depth_base, depth_width_64, depth_psm;
    uint32_t rgba; /* the stretch's source colour, in GS units */
} PortGsShadowPass;

typedef struct PortGsShadowVertex {
    float position[3];
    uint32_t bone;
} PortGsShadowVertex;

typedef struct PortGsShadow {
    uint64_t identity;
    uint32_t mesh, batch, count, bone_count;
    PortDrawMatrix bones[PORT_DRAW_BONES], clip, screen;
    float extrusion[3], scale[2];
    PortGsShadowVertex vertices[PORT_SHADOW_TRIANGLES * 3];
    PortGsShadowPass pass;
} PortGsShadow;

typedef struct PortGsUiVertex {
    float x, y, z; /* absolute GS screen pixels before XYOFFSET, and GS depth */
    float u, v;    /* texels */
    uint32_t rgba;
} PortGsUiVertex;

typedef struct PortGsUiQuad {
    PortGsUiVertex v[4];
    uint32_t triangles; /* bit 0: vertices 0,1,2; bit 1: vertices 1,2,3 */
    uint64_t identity; /* a game UI item across frames; 0 moves at the game's rate */
} PortGsUiQuad;

/* A screen pass addresses one of the two game frames. Positions and UVs
   are logical 640x448 pixels. No GS texture or sampler is involved. */
typedef enum PortLayerKind {
    PORT_LAYER_NONE, PORT_LAYER_PREPARE, PORT_LAYER_BLUR, PORT_LAYER_WATER,
    PORT_LAYER_ECHO, PORT_LAYER_FILTER, PORT_LAYER_CLEAR, PORT_LAYER_DEPTH,
    PORT_LAYER_HISTORY, PORT_LAYER_FLASH, PORT_LAYER_LETTERBOX, PORT_LAYER_BRIGHTEN, PORT_LAYER_MOVIE,
    PORT_LAYER_SHIFT /* the source moved, on the even rows only (an interlaced TV's next field) */
} PortLayerKind;
typedef struct PortScreenLayer {
    PortLayerKind kind;
    uint32_t target, source, tint;
    float radius_x, radius_y;
    uint32_t inset;
} PortScreenLayer;

typedef struct PortGsUi {
    const PortGsUiQuad *quads; /* valid for the duration of the call */
    uint32_t count, prim, layer;
    const PortModelTexture *texture; /* NULL for the current GS texture or untextured draws */
    PortDrawMaterial surface;
    PortScreenLayer screen;
    const uint8_t *movie; /* 640x448 RGBA8, valid for the call */
} PortGsUi;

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
    /* A model from the game, once per pass in chain order. NULL for renderers taking only GS packets or meshes. */
    void (*model)(const PortGsModel *model);
    void (*billboard)(const PortGsBillboard *billboard);
    void (*beam)(const PortGsBeam *beam);
    void (*shadow_volume)(const PortGsShadow *shadow);
    void (*ui)(const PortGsUi *ui);
    /* Headless diagnostics only. Render the requested phase of the last
       vblank and wait for its pixels. Zero means there is no such picture. */
    int (*capture_between)(PortGsFrame *frame);
    /* The most the automatic resolution (port/include/port/auto_scale.h) draws down on this GPU: a card of its own
       PORT_GS_SCALE_MOST, one in the processor 2, a software one 1. After open. NULL: 1. */
    int (*auto_scale_most)(void);
} PortGsRenderer;

extern const PortGsRenderer port_gs_native;   /* port/gs/native/gs_vulkan.c */
extern const PortGsRenderer port_gs_scene;    /* port/gs/scene/scn_vulkan.cpp */
extern const PortGsRenderer port_gs_parallel; /* port/gs/gs_parallel.cpp */

#endif
