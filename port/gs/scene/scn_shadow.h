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
// ShadowWatch sees the primitives go by and keeps the volumes, placed on the frame by the depth copy's sprite. At the
// stretch the builder draws the shadow itself (Step::Kind::shadow): the volumes counted at the frame's own size against
// its own depth, a volume counted only where it is clearly in front (ShadowPass::bias_z), and the frame darkened
// where the count says shadow, its edge softened. The game's own parts 1 and 2 still draw (they are small); its
// stretch does not. With --draw native (docs/plans/native-renderer.md, step 4d) the game draws none of the three: the
// volumes come placed from their records (Builder::shadows) and are drawn by the same shadow step.
//
// One thread: the game's (the builder's).
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "gs_front.h"
#include "scn_scene.h"

namespace scn {

// A shadow as found at its stretch
struct ShadowFound {
    uint64_t frame = 0;     // the stretch's FRAME: the buffer darkened
    uint64_t scissor = 0;   // ... and its SCISSOR
    uint32_t depth_base = 0, depth_width_64 = 0, depth_psm = 0; // the depth buffer the volumes were tested against
    std::vector<Vertex> volumes; // triangles in the frame's GS pixels, Z as the GS's; s: +1 adds, -1 subtracts
    float darken = 0;            // of the colour, what a pixel in shadow loses: 0 to 1
    float tint[3] = {};          // ... and the colour it is moved toward by as much (Cs): 0 to 1, black in most areas
    float offset[2] = {};        // the frame's XYOFFSET (the stretch's), pixels: a volume's x, y plus it are the GS's
                                 // primitive coordinates, as the frame's projection places them
};

// The stretch's colour and TEXA as what a pixel in shadow loses and the colour it moves toward (ShadowFound's darken
// and tint, set): the mask's texel in shadow is a count below 0 whose 5-bit colours are all but always 31 (248
// expanded), its alpha TEXA's TA1 times the colour's. false (found unchanged) where TEXA would leave the unshadowed
// pixels changed too (TA0 not 0, or AEM on): not the PC's to draw.
bool shadow_tone(uint32_t rgba, uint64_t texa, ShadowFound &found);

// Where a shadow's volumes darken the frame: their box, a GS pixel more each side for the softened edge and one for
// rounding, inside the scissor (x0, y0, x1, y1 inclusive, GS pixels) and at 0 or more. Empty (x0 > x1 or y0 > y1)
// when outside it. The builder's for what it claims, and the renderer's for each picture: in a picture between or one
// turned by instant mouse look, the volumes are not where the game drew them.
struct ShadowBox {
    int32_t x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    bool empty() const { return x0 > x1 || y0 > y1; }
};
ShadowBox shadow_box(std::span<const Vertex> volumes, const int32_t scissor[4]);

class ShadowWatch {
public:
    enum class Part { none, depth_copy, volume, stretch };

    // A primitive, before the builder draws it: which part of the game's shadow it is. At a stretch whose volumes
    // were seen, found() holds the shadow (until the next primitive is seen).
    Part see(const GsPrim &p);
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

    DepthCopy copy_;
    uint32_t count_base_ = 0;    // the volumes' buffer
    std::vector<Vertex> volumes_;
    ShadowFound found_;
};

} // namespace scn
