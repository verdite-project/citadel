// A vblank's own picture shown again (docs/SCENE_RENDERER.md, "A vblank shown again"; Holyland's scanout_unchanged,
// its docs/plans/scene-slice5-results.md): a vblank whose scene sends nothing and whose PCRTC reads out what the last
// vblank's own picture read is that picture again. The renderer hands the last picture's slot out once more, with no
// GPU work. At 30 a second that is the second vblank of every game frame (the game draws the next frame into the other
// buffer, and sends nothing between); in menus and pauses, every vblank with nothing new.
//
// Citadel's builder makes a scene a vblank, so "nothing met what the scanout read" is whole-scene: no steps (draws,
// copies, uploads, fills), no surface made, no texture decoded. Holyland tracks it per rectangle; a scene that draws
// only elsewhere is made again here (none seen in Citadel at 30: its frames draw into the buffer shown next).
//
// Header only, no state.
#pragma once

#include <algorithm>

#include "scn_build.h"

namespace scn {

// The last vblank's own picture made (none: not valid): what its PCRTC read out
struct LastPicture {
    bool valid = false;
    Scanout scan;
};

inline bool same_circuit(const Scanout::Circuit &a, const Scanout::Circuit &b) {
    return a.enabled == b.enabled && a.surface == b.surface && a.dbx == b.dbx && a.dby == b.dby &&
           a.out_x == b.out_x && a.out_y == b.out_y && a.y_shift == b.y_shift && a.ct24 == b.ct24 && a.ct16 == b.ct16;
}

// The same read-out: the same buffers at the same places, the same size, the same mixing and background
inline bool same_read_out(const Scanout &a, const Scanout &b) {
    return a.width == b.width && a.height == b.height && a.pmode == b.pmode && a.bgcolor == b.bgcolor &&
           same_circuit(a.c[0], b.c[0]) && same_circuit(a.c[1], b.c[1]);
}

// Whether the vblank's own picture is `last`'s again: its scene (built for this vblank) changes nothing the PCRTC
// reads, it lets go of no buffer it reads out, and it reads out the same
inline bool shows_again(const LastPicture &last, const Scene &scene, const Scanout &scan) {
    if (!last.valid || scan.width == 0 || scan.height == 0 || !scene.steps.empty() || !scene.surfaces_made.empty() ||
        !scene.textures.empty()) {
        return false;
    }
    for (const Scanout::Circuit &c : scan.c) {
        if (c.enabled && std::find(scene.surfaces_dropped.begin(), scene.surfaces_dropped.end(), c.surface) !=
                             scene.surfaces_dropped.end()) {
            return false;
        }
    }
    return same_read_out(last.scan, scan);
}

} // namespace scn
