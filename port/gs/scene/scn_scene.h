// A vblank's work as the scene renderer records it (docs/SCENE_RENDERER.md): built by scn::Builder in the stream's
// order as the GS's packets come, then recorded into Vulkan by the drawer (scn_vulkan.cpp) at the vblank. Nothing here
// is Vulkan's: surfaces and textures are named by number, and the drawer keeps their images.
//
// Steps are in the stream's order. Draws are batched: consecutive primitives into the same surfaces with the same
// state are one Draw. A run of draws with no other step between them is one rendering pass on the GPU.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "scn_blend.h"
#include "scn_memory.h"
#include "scn_model_draw.h"
#include "scn_ui_motion.h"

namespace scn {

inline constexpr uint32_t no_surface = 0xFFFFFFFFu;
inline constexpr uint32_t no_texture = 0xFFFFFFFFu;

// A primitive's corners as the shaders read them (scn_draw.vert): GS window coordinates (XYOFFSET taken off) in
// pixels, Z as the GS's integer, the colour (R in the low byte), S T Q (or U V 1 in texels), fog (0 to 255).
// A mesh's (PipelineKey::mesh, scn_mesh.vert): x y z in object space, S T Q before the divide by w, and in fog's
// bits the index of its MeshMatrices in Scene::mesh_matrices, bit 31 set where its triangle is placed by its
// matrices and clipped by the GPU (mesh_clipped_bit): VU1 left it to its clipper, or it lies wholly off the picture
// (drawn in pictures between only).
inline constexpr uint32_t mesh_clipped_bit = 1u << 31;
struct Vertex {
    float x, y, z;
    uint32_t rgba;
    float s, t, q, fog;
};
static_assert(sizeof(Vertex) == 32);

// A mesh batch's matrices for one matrix index (port/include/port/gs_backend.h's PortGsMesh), as scn_mesh.vert reads
// them (std430)
struct MeshMatrices {
    float screen[16]; // object to the GS's screen, column after column
    float clip[16];   // object to clip space
    float fog[4];     // VU1's fog constants
    float offset[2];  // XYOFFSET, pixels
    uint32_t clip_test; // 1: clipped against clip, fog by its w; 0: neither, fog by the screen's w
    uint32_t flags;     // mesh_turned: the matrices turned by instant mouse look (scn_between.h's turn_ahead);
                        // mesh_view_fixed
    bool operator==(const MeshMatrices &) const = default;
};
static_assert(sizeof(MeshMatrices) == 160);
// MeshMatrices::flags: the batch's view turned after VU1 tested its triangles (instant mouse look), so VU1's "inside"
// no longer holds: scn_mesh.vert has the GPU clip every triangle (a vertex the turn took behind the eye placed as the
// GS would read it threw the triangle across the screen)
constexpr uint32_t mesh_turned = 1u;
// ... the batch drawn in the game's view layers (PortGsMesh::view_fixed: the first-person arms and held item): fixed
// to the view, so instant mouse look leaves it as the game placed it on the screen (turn_ahead)
constexpr uint32_t mesh_view_fixed = 2u;

// A mesh batch drawn: its shape, to find it again in the next game frame, and its matrices (the four in
// Scene::mesh_matrices from `matrices`). For the pictures between (scn_between.h).
struct MeshInstance {
    uint64_t shape = 0;    // its vertices in object space and their matrix indices, hashed (scn_between.h)
    uint32_t matrices = 0;
    uint32_t used = 0;     // which of the four its vertices use (bit k: matrices + k)
};

// What the fragment shader does (scn_draw.frag's push constants, after the vertex shader's)
enum : uint32_t {
    DRAW_TEXTURE = 1u << 0,   // TME
    DRAW_UV = 1u << 1,        // FST: S and T are texels already
    DRAW_FOG = 1u << 2,       // FGE
    DRAW_TCC = 1u << 3,       // the texture's alpha used
    DRAW_FBA = 1u << 4,       // the alpha written has 0x80 set
    DRAW_16BIT = 1u << 5,     // a 16-bit frame buffer: colours kept to 5 bits, alpha to 1
    DRAW_DITHER = 1u << 6,    // DTHE (16-bit frame buffers)
    DRAW_ALPHA_PASS = 1u << 7, // the alpha test: draw where it passes ...
    DRAW_ALPHA_FAIL = 1u << 8, // ... or where it fails
    DRAW_REPEAT_U = 1u << 9,  // (a surface sampled as a texture: the shader wraps U itself)
    DRAW_REPEAT_V = 1u << 10,
    DRAW_TEX_ALPHA24 = 1u << 11, // (a surface sampled as a 24-bit texture: alpha from TEXA)
    DRAW_TEX_ALPHA16 = 1u << 12, // (... as a 16-bit texture: alpha from TEXA by its stored bit)
    DRAW_LINEAR = 1u << 13,      // the texture filtered bilinear, as the GS does it (4 bits of fraction, truncated)
    DRAW_CLAMP_U = 1u << 14,     // (with it: the image's edge kept to across U, else wrapped)
    DRAW_CLAMP_V = 1u << 15,
    DRAW_BLEND_DOWN = 1u << 16, // the blend unit adds the source (add, subtract): it lowered to truncate, not round
    DRAW_BLEND_UP = 1u << 17,   // ... subtracts it (reverse subtract): it raised
    DRAW_FILTER_UNIT = 1u << 18, // (the drawer's) linear by the GPU's filter, where it was found exact (scn_filter.glsl)
    DRAW_GRAZING = 1u << 19,     // (the drawer's) anisotropic: the GPU's own filter along the footprint, at its level
    DRAW_PABE = 1u << 23, // blend only fragments with alpha bit 7 set
    DRAW_SCREEN_CLEAR = 1u << 22,
    DRAW_SCREEN_LAYER = 1u << 21, // sample a full-resolution frame, with optional softening and tint
    DRAW_MODEL_MATERIAL = 1u << 20, // floating-point material and lighting for native models
};

// The push constants of a draw (scn_draw.vert, scn_draw.frag): 64 bytes
struct DrawConstants {
    float target_size[2]; // the surface's GS pixels
    float tex_size[2];    // the texture's texels (1 << TW, 1 << TH): S/Q and T/Q are in units of it
    float image_inv[2];   // 1 / the image's texels (the texture's own size, or a surface's GS pixels)
    float scale_x;        // the renderer's scale across
    uint32_t flags;       // DRAW_*
    uint32_t tex;         // TFX (bits 0-1), ATST (2-4), AREF (8-15), the blend's source scale (16-17), C (18-19), FIX (24-31)
    uint32_t fogcol;
    uint32_t dimx[2];
    float depth_scale;    // 1 / the depth format's largest Z
    uint32_t texa;        // TA0 (bits 0-7), TA1 (8-15), AEM (16)
    float scale_y;        // and down
    uint32_t image_index;
    bool operator==(const DrawConstants &) const = default;
};
static_assert(sizeof(DrawConstants) == 64);

// The fixed state of a draw (the drawer makes a pipeline for each)
struct PipelineKey {
    BlendChoice blend;
    bool depth_test = false, depth_write = false;
    uint8_t depth_compare = 0; // ZTST: 0 never, 1 always, 2 greater or equal, 3 greater
    uint8_t colour_mask = 0xF; // R G B A
    bool indexed = false;       // model image table (scn_model.frag)
    bool clip_lighting = false; // light newly clipped edges before screen-space interpolation
    bool model = false;        // a model draw record (scn_model.vert), no GS vertex buffer
    bool mesh = false;         // the vertices are a mesh's, placed by the GPU (scn_mesh.vert)
    bool operator==(const PipelineKey &) const = default;
};

// What a draw samples
enum class TextureSource : uint8_t {
    none,
    texture, // a texture of the store (Draw::texture)
    surface, // a surface's image as it is (Draw::texture is the surface)
    copy     // a copy of the surface drawn into, made before the draw (Step::Kind::feedback_copy)
};

enum class Filter : uint8_t { nearest, linear };

// Which pictures a draw is in: VU1's clipper pieces in the game's frame only, the mesh triangles they stand for in the
// pictures between only (PORT_GS_MESH_BETWEEN_ONLY)
enum class Shown : uint8_t { always, frame_only, between_only };

struct Draw {
    uint32_t colour = no_surface, depth = no_surface;
    Shown shown = Shown::always;
    PipelineKey pipeline;
    DrawConstants constants{};
    TextureSource source = TextureSource::none;
    uint32_t texture = no_texture;
    Filter filter = Filter::nearest;
    bool clamp_u = false, clamp_v = false;
    bool grazing = false; // a triangle's texture read bilinear (the 3D's): read anisotropic when that is on
    uint32_t instances = 1; // consecutive billboards with matching draw state
    uint32_t model_index = 0; // firstInstance for a model draw
    bool clipped = false; // (a mesh's) a triangle the GPU clips among them (mesh_clipped_bit): drawn again mirrored
                          // (scn_mesh.vert's second instance)
    int32_t scissor[4] = {}; // x0, y0, x1, y1 inclusive, GS pixels
    uint32_t first_vertex = 0, vertex_count = 0;
};

// A texture's texels from the CPU (RGBA8, width * height), or decoded on the GPU from its copy of the GS's memory
struct TextureMake {
    uint32_t texture = no_texture;
    bool video = false;
    uint32_t width = 0, height = 0;
    std::vector<uint32_t> rgba;   // empty: decoded on the GPU (format, clut)
    std::vector<uint32_t> mips; // optional precomputed levels, packed after level zero on upload
    TextureFormat format;
    PixelRect decoded;            // (decoded on the GPU: the texels decoded, those the draws read; the rest undefined)
    std::array<uint16_t, 512> clut{};
};

struct Step {
    enum class Kind : uint8_t {
        draw,           // draws[index]
        blocks_to_gpu,  // the CPU's copy of block_lists[index] copied into the GPU's (their bytes in block_bytes)
        gpu_upload,     // uploads[index]: a transfer written into the GPU's copy (blocks it writes only part of)
        spill,          // surface `surface`'s block_lists[index] written into the GPU's copy
        fill,           // block_lists[index] of the GPU's copy read into surface `surface`
        local_copy,     // copies[index]: a copy within the GPU's copy (TRXDIR 2)
        texture_decode, // textures[index] decoded on the GPU from its copy
        feedback_copy,  // feedback_rects[index] of surface `surface` copied for the draws after that read it as they
                        // draw into it
        shadow,         // shadows[index]: the game's shadow drawn the PC's way (scn_shadow.h)
        screen_copy,    // take one full-resolution snapshot for an in-place screen effect
    };
    Kind kind;
    uint32_t index = 0;
    uint32_t surface = no_surface;

    bool uses_gs_memory() const {
        return kind != Kind::draw && kind != Kind::screen_copy && kind != Kind::shadow &&
               kind != Kind::feedback_copy;
    }
};

// The game's shadow drawn the PC's way (scn_shadow.h): its volumes counted at the frame's size against the frame's
// depth, then the frame darkened where they leave a pixel in shadow, the edge softened
// A triangle of a body's shadow mesh and where the light carries its corners: a prism, closed by itself. Homogeneous on
// the frame (x, y its GS pixels times w, z the GS's times w, w the distance before the eye, at or behind it 0 or less),
// so that a corner anywhere, off the picture or behind the eye, moves and turns as any other; the GPU clips what is
// drawn. Every triangle of the mesh is here, those facing the light with no vertices of their own: the picture
// between knows where a triangle was that has only now turned away.
struct ShadowPrism {
    static constexpr uint32_t vertices = 24;
    static constexpr uint32_t faces_light = ~0u;
    using Points = std::array<std::array<float, 4>, 6>; // the three corners, then the three carried ones
    std::array<uint64_t, 4> key; // instance lifetime, mesh, KAGG batch, source triangle
    Points points;
    uint32_t first; // relative to this shadow's first vertex, or faces_light
    uint32_t unused = 0; // (saved with a state: no bytes left unset)
};

struct ShadowPass {
    std::vector<ShadowPrism> prisms;
    uint32_t colour = no_surface, depth = no_surface; // the frame darkened, and its depth tested
    uint32_t first_vertex = 0, vertex_count = 0;      // the volumes (Scene::vertices: scn_shadow.h)
    int32_t scissor[4] = {}; // x0, y0, x1, y1 inclusive, GS pixels: the most it darkens (where: shadow_box)
    float offset[2] = {};    // the frame's XYOFFSET, pixels (ShadowFound::offset)
    float darken = 0;     // of the colour, what a pixel in shadow loses: 0 to 1
    float tint[3] = {};   // ... and the colour it is moved toward by as much: 0 to 1 (black in most areas)
    float bias_z = 0;     // the frame's depth is taken as this much (the GS's Z) nearer than it is ...
    float bias_ref = 0;   // ... times (Z / bias_ref) squared where Z is above bias_ref (nearer): the same distance in the
                          // world, Z being the GS's 1/w (0: the bias the same at every Z; scn_shadow_depth.frag)
    float depth_scale = 0; // 1 / the depth format's largest Z
};

// How a vertex's S T Q are turned with its place (turn_screen_points)
enum class PointTexture : uint8_t {
    unchanged,  // as they are (texels, FST; or no texture: the shadow volumes' S is their sign)
    perspective // S T Q, each divided by the GS's w as the VU divides them: by the turned point's
};

// Triangles of the world placed on the frame by VU1 (PortGsRenderer::world_gif: the mesh batches drawn as packets,
// the clipper's pieces, the effects' billboards), which instant mouse look turns as it turns the meshes
struct ScreenPoints {
    uint32_t first_vertex = 0, vertex_count = 0; // (Scene::vertices, three a triangle)
    float offset[2] = {};                        // the frame's XYOFFSET, pixels
    PointTexture texture = PointTexture::unchanged;
};

struct GpuUpload {
    uint64_t bitbltbuf, trxpos, trxreg;
    std::vector<uint8_t> data; // the whole rectangle's
};

struct LocalCopy {
    uint64_t bitbltbuf, trxpos, trxreg;
};

struct Scene {
    std::vector<Step> steps;
    std::vector<Draw> draws;
    std::vector<Vertex> vertices;
    std::vector<PortModelSetup> model_setups;
    std::vector<ModelMotion> model_motion;
    Skeletons skeletons; // model_motion's
    std::shared_ptr<const KeptSkeleton> skeleton; // the last of them as it came, to know it again
    std::vector<UiInstance> ui_instances;
    std::vector<ModelDraw> model_draws;
    std::vector<ModelLook> model_looks; // one per model_draw
    std::vector<std::shared_ptr<const ModelGeometry>> model_geometry; // one per model_draw
    uint64_t model_serial = 0;
    std::vector<MeshMatrices> mesh_matrices;
    std::vector<MeshInstance> mesh_instances; // (the batches that drew, in the stream's order)
    std::vector<std::vector<uint32_t>> block_lists;
    std::vector<uint8_t> block_bytes; // (blocks_to_gpu's, 256 a block, in the steps' order)
    std::vector<GpuUpload> uploads;
    std::vector<LocalCopy> copies;
    std::vector<PixelRect> feedback_rects;
    std::vector<ShadowPass> shadows;
    std::vector<ScreenPoints> world_points;
    std::vector<TextureMake> textures; // made this vblank (CPU ones uploaded before every step)
    std::vector<uint32_t> textures_dropped;
    // surfaces made (or remade) and dropped this vblank: made before every step, dropped after
    std::vector<std::pair<uint32_t, SurfaceDesc>> surfaces_made;
    std::vector<uint32_t> surfaces_dropped;

    void clear() {
        steps.clear();
        draws.clear();
        vertices.clear();
        model_setups.clear();
        model_motion.clear();
        skeletons.clear();
        skeleton.reset();
        ui_instances.clear();
        model_draws.clear();
        model_looks.clear();
        model_geometry.clear();
        mesh_matrices.clear();
        mesh_instances.clear();
        block_lists.clear();
        block_bytes.clear();
        uploads.clear();
        copies.clear();
        feedback_rects.clear();
        shadows.clear();
        world_points.clear();
        textures.clear();
        textures_dropped.clear();
        surfaces_made.clear();
        surfaces_dropped.clear();
    }
};

} // namespace scn
