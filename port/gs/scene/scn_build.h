// The scene renderer's builder (docs/SCENE_RENDERER.md): the GS's work as the front end hands it
// (port/gs/native/gs_front.h's GsBackEnd: primitives with their registers, transfers, copies, CLUT loads) turned into a
// scn::Scene in the stream's order. It keeps the CPU's copy of the GS's memory, the books of who holds each block
// (scn::Blocks), the surfaces and the texture store, and decides how each primitive is drawn. No Vulkan here.
//
// Owned by the rendering thread when the scene renderer is threaded.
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
    uint64_t model_textures = 0, model_fallback = 0, model_images = 0, model_mismatches = 0;
    // GS read traffic in 256-byte block units, exact entry widths for palettes.
    uint64_t gif_primitives = 0, texture_bytes = 0, palette_bytes = 0, fill_bytes = 0, transfer_bytes = 0,
             local_bytes = 0, screen_copies = 0;
    uint64_t materials[4]{}, material_fallback[4]{}, material_mismatches[4]{};
    uint64_t shadows_native = 0; // the game's shadows drawn the PC's way (scn_shadow.h)
    uint64_t inexact_blend = 0, date = 0, fbmsk = 0, region_wrap = 0, lines_points = 0, clut_stale = 0;
};

class Builder {
public:
    // scale_x, scale_y: the surfaces' size against the GS's across and down (1: the GS's own)
    Builder(uint32_t scale_x, uint32_t scale_y, bool native = false);
    ~Builder();
    Builder(const Builder &) = delete;
    Builder &operator=(const Builder &) = delete;

    // The front end's calls (GsBackEnd's)
    void draw(const GsPrim &prim, const ModelPacket *model = nullptr);
    void screen_layer(UiPacket &ui);
    void ui(const UiPacket &ui, const GsPrim &state);
    void shadow_volume(const PortGsShadow &shadow, const GsPrim &state);
    void upload(const GsUpload &u);
    void copy(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    void load_clut(uint64_t tex0, uint64_t texclut);

    // A mesh batch whose strip the front end is about to be given (port/include/port/gs_backend.h's PortGsMesh):
    // the triangles it hands over until end_mesh are drawn from the mesh's vertices, placed by the GPU. first_serial:
    // the serial the strip's first vertex gets (gs_front_vertex_serial). The mesh is the caller's until end_mesh.
    void begin_mesh(const PortGsMesh &mesh, uint32_t first_serial);
    void end_mesh();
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
    bool frame_resources(PortStateIo *io, Scene &frame);
    // Then the state: the GS's 4 MB as its newest (the CPU's copy where in sync, else `gpu_copy`, the GPU's read
    // back), the CLUT and a transfer under way. Loading, into a fresh builder (gpu_copy empty): all of it put back,
    // the CPU's copy in sync with every block. False when the state is not one this builder can take.
    bool state(PortStateIo *io, std::span<const uint8_t> gpu_copy);

    // The surfaces' descriptions by number (for the drawer; a number is never used again)
    uint32_t scale_x() const;
    uint32_t scale_y() const;
    const BuildStats &stats() const;

private:
    void draw_primitive(const GsPrim &prim, const ModelPacket *model, const UiPacket *ui,
                        std::span<const Vertex> ui_vertices);
    struct State;
    std::unique_ptr<State> s_;
};

} // namespace scn
