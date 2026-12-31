// Shadow Tower Abyss's shadows drawn the PC's way (docs/SCENE_RENDERER.md, "Shadows").
//
// The game draws its shadows in three parts, every game frame:
//   1. the depth copy: a sprite reading the frame's depth buffer as a texture (a Z format) and writing it, smaller
//      (640x448 to 256x256), into a buffer of its own;
//   2. the volumes: triangles counted into a 16-bit buffer the size of that copy, tested against it (ZTST greater or
//      equal): those facing one way add (Cs * FIX + Cd), the others subtract (Cd - Cs * FIX); where more subtract
//      than add, the pixel is in shadow. A few sprites then turn the count into a mask;
//   3. the stretch: the mask, a 16-bit texture whose stored alpha bit marks the shadow, stretched bilinear over the
//      frame, darkening it ((Cs - Cd) * As + Cd, Cs the vertex's colour times the mask's: black).
// At 256x256 against a copied 16-bit depth the shadow is blocky, and where a volume meets the body that casts it the
// count is decided by a level of Z either way: blotches over the characters.
//
// Native draws bracket the volumes explicitly, bypassing the copy, mask and
// stretch. For old packets ShadowWatch infers those boundaries from sprites.
// Both feed Step::Kind::shadow at frame resolution, with ShadowPass::bias_z
// against near-ties and a softened edge on the darkened region.
//
// The count is of the faces BEHIND the frame's depth (a closed volume's faces add up to 0 along a line, so those behind
// say as much as those in front). The faces near the eye then never matter: where the light comes from behind a body
// its shadow runs toward the eye and past it, and a volume cut open there turned whole bodies light and dark and threw
// sheets of shadow over the walls (2026-12-30).
//
// Owned by the scene builder on the rendering thread.
#pragma once

#include <cstdint>
#include <span>
#include <map>
#include <vector>

#include "gs_front.h"
#include "port/gs_backend.h"
#include "scn_scene.h"

namespace scn {

// A shadow as found at its stretch
struct ShadowFound {
    uint64_t frame = 0;     // the stretch's FRAME: the buffer darkened
    uint64_t scissor = 0;   // ... and its SCISSOR
    uint32_t depth_base = 0, depth_width_64 = 0, depth_psm = 0; // the depth buffer the volumes were tested against
    std::vector<ShadowPrism> prisms;
    // Triangles: x, y the frame's GS pixels, z the GS's, each times q, the point's w. s: +1 adds, -1 subtracts; 0 (the
    // native prisms): by the way the face is turned in the picture drawn, all being wound alike
    std::vector<Vertex> volumes;
    float darken = 0;            // of the colour, what a pixel in shadow loses: 0 to 1
    float tint[3] = {};          // ... and the colour it is moved toward by as much (Cs): 0 to 1, black in most areas
    float offset[2] = {};        // the frame's XYOFFSET (the stretch's), pixels: a volume's x, y plus it are the GS's
                                 // primitive coordinates, as the frame's projection places them
};

// Where a shadow's volumes darken the frame: their box, a GS pixel more each side for the softened edge and one for
// rounding, inside the scissor (x0, y0, x1, y1 inclusive, GS pixels) and at 0 or more. Empty (x0 > x1 or y0 > y1)
// when outside it. What is nearer than w = 1 (the game's near plane) is left out. The builder's for what it claims, and the renderer's for each picture: in a picture between or one
// turned by instant mouse look, the volumes are not where the game drew them.
struct ShadowBox {
    int32_t x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    bool empty() const { return x0 > x1 || y0 > y1; }
};
ShadowBox shadow_box(std::span<const Vertex> volumes, const int32_t scissor[4]);

// A prism's 24 vertices, its eight triangles wound alike
void write_prism(const ShadowPrism::Points &points, std::span<Vertex> out);

// The frame's Z as the count takes it (scn_shadow_depth.frag has the same sum): nearer by the bias, so that a volume's
// face counts as behind it when it is less than the bias in front. No Z is so near that there is none nearer: infinity,
// everything behind it.
float shadow_nearer_z(float z, float bias_z, float bias_ref);

class ShadowWatch {
public:
    enum class Part { none, depth_copy, volume, stretch };

    // A primitive, before the builder draws it: which part of the game's shadow it is. At a stretch whose volumes
    // were seen, found() holds the shadow (until the next primitive is seen).
    Part see(const GsPrim &p);
    void begin(const PortGsShadowPass &pass, const GsPrim &state);
    bool end(const PortGsShadowPass &pass, const GsPrim &state);
    void volume(const PortGsShadow &shadow, const GsPrim &state);
    const ShadowFound &found() const { return found_; }

private:
    struct DepthCopy {
        bool valid = false;
        uint32_t target_base = 0;            // the copy's buffer (the volumes' ZBUF)
        uint32_t depth_base = 0, depth_width_64 = 0, depth_psm = 0; // the frame's depth read
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the sprite: the copy's pixels ...
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // ... and the depth's texels they read
    };

    bool depth_copy(const GsPrim &p);
    bool volume(const GsPrim &p);
    bool stretch(const GsPrim &p);
    void finish(const GsPrim &p, uint32_t rgba, uint32_t ta1);

    DepthCopy copy_;
    bool explicit_pass_ = false;
    uint32_t count_base_ = 0;    // the volumes' buffer
    std::vector<Vertex> volumes_;
    std::vector<ShadowPrism> prisms_;
    ShadowFound found_;
};

// Find the old positions by the casting triangle, independent of pass order.
// Earlier packets with no identity keep their existing fallback in the drawer.
class ShadowHistory {
    struct Known {
        ShadowPrism::Points points;
        uint32_t twice; // the same face placed twice in the frame: which is which is not known
    };
    std::map<std::array<uint64_t, 4>, Known> known_;
public:
    void capture(const Scene &scene);
    // Where the prism was, null when it was not there (or twice)
    const ShadowPrism::Points *previous(const ShadowPrism &prism) const;
    bool state(PortStateIo *io);
    bool empty() const { return known_.empty(); }
    void clear() { known_.clear(); }
};

} // namespace scn
