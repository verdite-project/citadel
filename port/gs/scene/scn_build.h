// The scene renderer's builder (docs/SCENE_RENDERER.md): the GS's work as the front end hands it
// (port/gs/native/gs_front.h's GsBackEnd: primitives with their registers, transfers, copies, CLUT loads) turned into a
// scn::Scene in the stream's order. It keeps the CPU's copy of the GS's memory, the books of who holds each block
// (scn::Blocks), the surfaces and the texture store, and decides how each primitive is drawn. No Vulkan here.
//
// One thread: the game's.
#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include "gs_front.h"
#include "port/gs_backend.h"
#include "port/savestate.h"
#include "scn_scene.h"

namespace scn {

// A VU float as the host's. The VU has no Inf or NaN: exponent 255 is a number like any other, up to
// (2 - 2^-23) * 2^128, and its results clamp to the largest there is. The host's nearest is FLT_MAX, sign kept. The
// game uses such numbers for "no fog" (VU1's fog constants 0x7FFFFFFF and the like, in most areas but the first):
// read as the host's NaN they put every vertex in the fog.
float vu_float(float value);

// The PCRTC's read-out at a vblank, resolved to surfaces (the drawer reads the picture out of them)
struct Scanout {
    struct Circuit {
        bool enabled = false;
        uint32_t surface = no_surface;
        uint32_t dbx = 0, dby = 0;    // the buffer's first pixel shown
        uint32_t out_x = 0, out_y = 0; // where it goes in the picture
        bool y_shift = false;          // field mode: each buffer row shown twice
        bool ct24 = false;             // a 24-bit buffer: alpha 0x80
        bool ct16 = false;             // a 16-bit buffer: alpha from bit 15
    };
    Circuit c[2];
    uint32_t width = 0, height = 0; // the picture's, GS pixels; 0 when nothing is shown
    uint32_t pmode = 0, bgcolor = 0;
};

// Counts of what was drawn approximately, and of the work done: for the log and the census
struct BuildStats {
    uint64_t prims = 0, mesh_prims = 0, mesh_prims_clipped = 0, mesh_prims_off_picture = 0, draws = 0, fills = 0, spills = 0, blocks_to_gpu = 0, gpu_uploads = 0, local_copies = 0,
             textures_cpu = 0, textures_gpu = 0, textures_reused = 0, feedback_copies = 0, surfaces_made = 0,
             uploads_skipped = 0, uploads_done = 0, upload_bytes = 0;
    uint64_t shadows_native = 0; // the game's shadows drawn the PC's way (scn_shadow.h)
    uint64_t model_batches = 0;  // (--draw native) model batches drawn from their records
    uint64_t model_textures = 0; // ... textures decoded from their files, taken (Builder::model_texture)
    uint64_t model_textured = 0; // ... draws of model batches sampling one, not GS memory
    // STA_SCENE_TEXTURE_CHECK: those draws' textures against GS memory's at the draw (TEX0 there, the CPU's copy):
    // alike texel for texel, unlike, or not compared (the CPU's copy not the newest, or another size)
    uint64_t texture_checks_alike = 0, texture_checks_unlike = 0, texture_checks_not_compared = 0;
    // STA_SCENE_MATERIAL_CHECK: model batches' pixels as the game chose them against the GS's registers where they draw
    uint64_t material_checks_alike = 0, material_checks_unlike = 0;
    uint64_t billboards = 0, particles = 0; // (4b) billboard runs drawn (Builder::billboards), their particles
    uint64_t shadows_from_records = 0;      // (4d) shadows handed over (Builder::shadows; drawn: shadows_native)
    uint64_t shadows_untoned = 0;           // ... not drawn: TEXA would change the unshadowed too (shadow_tone)
    uint64_t flats = 0, flat_prims = 0;     // (5b) 2D records drawn (Builder::begin_flat), their primitives ...
    uint64_t flat_prims_textured = 0;       // ... textured with their record's texture ...
    uint64_t flat_prims_by_gs = 0;          // ... textured with the GS's: no texture of their own, or its TEX0 another
    uint64_t model_animations = 0;     // (3f) animated textures drawn (Builder::model_animation) ...
    uint64_t animation_layers = 0;     // ... their layers ...
    uint64_t animation_layers_pabe = 0; // ... of them with PABE (not done: blended everywhere, as the GS path)
    uint64_t inexact_blend = 0, date = 0, fbmsk = 0, region_wrap = 0, lines_points = 0, clut_stale = 0;
};

class Builder {
public:
    // scale_x, scale_y: the surfaces' size against the GS's across and down (1: the GS's own)
    Builder(uint32_t scale_x, uint32_t scale_y);
    ~Builder();
    Builder(const Builder &) = delete;
    Builder &operator=(const Builder &) = delete;

    // The front end's calls (GsBackEnd's)
    void draw(const GsPrim &prim);
    void upload(const GsUpload &u);
    void copy(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    void load_clut(uint64_t tex0, uint64_t texclut);

    // A mesh batch whose strip the front end is about to be given (port/include/port/gs_backend.h's PortGsMesh):
    // the triangles it hands over until end_mesh are drawn from the mesh's vertices, placed by the GPU. first_serial:
    // the serial the strip's first vertex gets (gs_front_vertex_serial). The mesh is the caller's until end_mesh.
    void begin_mesh(const PortGsMesh &mesh, uint32_t first_serial);
    void end_mesh();
    // (--draw native; docs/plans/native-renderer.md, step 2c) A model's record: its set-up and place (copied); the
    // batches after it are its.
    void model(const PortModelSetup &setup, const PortGsModelPlace &place);
    // One of its batches, drawn with `registers` (the front end's for its PRIM: gs_front_registers), placed by
    // scn_model.vert from `batch` (its vertices in the model store, its pass and material; its setup, matrices and
    // flags are the builder's to fill). What it may cover is taken to be the whole scissor rectangle, what it may
    // sample the whole texture. The record's first batch keeps its place (Scene::records) for the pictures between.
    // texture: the serial of its texture (model_texture), or 0: the GS's (TEX0 there). pixels: how its pixels are
    // drawn as the game chose it (slice 3c), or nullptr: as the registers say.
    void model_batch(const GsPrim &registers, const ModelDraw &batch, uint64_t texture, const PortDrawPixels *pixels);
    // (--draw native; slice 3) A texture decoded from its file (port/include/port/model_textures.h), kept by its
    // serial until model_texture_dropped: a model batch naming it (model_batch's texture) samples it, not the GS's
    // memory. texels: its levels, level 0 first.
    void model_texture(uint64_t serial, std::span<const uint32_t> texels, uint32_t width, uint32_t height,
                       uint32_t levels);
    void model_texture_dropped(uint64_t serial);
    // (--draw native; slice 3f) An animated texture drawn (copied): into a texture of the builder's own for its slot
    // (made, or made again at another size), its layers' textures (model_texture's serials; a layer whose texture is
    // not held is left out) drawn one over another where the stream is. A model batch whose texture is
    // PORT_GS_ANIMATION_TEXTURE(slot) samples it, not the GS's memory.
    void model_animation(const PortGsAnimation &animation);
    // (--draw native; step 4b) An effect's billboards: a run of a draw's particles with one PRIM (copied), drawn with
    // `registers` (the front end's for its PRIM) and the draw's pixels, placed by scn_billboard.vert through the
    // draw's camera, which is kept as a record's place with no bone (Scene::records) so pictures between move the
    // particles with the camera. Its texture as a model batch's (model_batch). What it may cover is taken to be the
    // whole scissor rectangle.
    void billboards(const GsPrim &registers, const PortGsBillboards &billboards);
    // (--draw native; step 4d) A frame's shadows where the game's stretch was (port/include/port/gs_backend.h's
    // PortGsShadows): the volumes counted against the frame's depth and the frame darkened where they leave shadow
    // (Step::Kind::shadow, as the game's own are drawn: scn_shadow.h), the frame, its depth, scissor and offset from
    // `registers` (the front end's for the stretch's PRIM: context 1), the darkening from the colour and TEXA.
    void shadows(const GsPrim &registers, const PortGsShadows &shadows);
    // (--draw native; step 5b) A 2D record's primitives, which the front end is about to be given (its vertices as
    // its packet's register writes would come), until end_flat: drawn by the registers there, the colour's maths in
    // float. A textured one samples `texture` (model_texture's serial, or an animation's; 0: none) where its TEX0 is
    // `tex0`, the texture as it was bound (its place, width, format, size and palette), by the GPU's filter; else the
    // GS's (a picture the GS drew, the debug font).
    void begin_flat(uint64_t texture, uint64_t tex0);
    void end_flat();
    // A piece of VU1's clipper the front end is about to be given, until end_frame_piece: drawn in the game's own
    // frame only (PortGsRenderer::frame_piece)
    void begin_frame_piece();
    void end_frame_piece();
    // A packet of the world VU1 placed on the frame the front end is about to be given, until end_world_points
    // (PortGsRenderer::world_gif): its triangles kept in Scene::world_points, to be turned
    void begin_world_points();
    void end_world_points();
    // Whether the scene's frames are drawn again as pictures between (--frame-rate 60 and up): then a mesh triangle
    // wholly off the picture is kept, drawn in the pictures between only (off: left out, as the GS draws nothing)
    void set_pictures_between(bool on);

    // A vblank: the picture's buffers made ready (privileged: PMODE..BGCOLOR, a register every 16 bytes), the scene
    // handed over in `out` (which is cleared first) and a new one begun
    void vblank(const uint64_t *privileged, Scene &out, Scanout &scan);

    // Save states (port/include/port/savestate.h), between vblanks.
    // Saving, first: every block whose newest content only a surface holds spilled into the GPU's copy; the steps
    // that do it handed over in `out` (cleared first) after the vblank's work so far, for the drawer to run before
    // the GPU's copy is read back.
    void spill_for_state(Scene &out);
    // Then the state: the GS's 4 MB as its newest (the CPU's copy where in sync, else `gpu_copy`, the GPU's read
    // back), the CLUT and a transfer under way. Loading, into a fresh builder (gpu_copy empty): all of it put back,
    // the CPU's copy in sync with every block. False when the state is not one this builder can take.
    bool state(PortStateIo *io, std::span<const uint8_t> gpu_copy);

    // The surfaces' descriptions by number (for the drawer; a number is never used again)
    uint32_t scale_x() const;
    uint32_t scale_y() const;
    const BuildStats &stats() const;

private:
    struct State;
    std::unique_ptr<State> s_;
};

} // namespace scn
