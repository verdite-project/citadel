// Where the newest content of each of the GS's 16,384 blocks is (docs/SCENE_RENDERER.md, "Holders"): the scene
// renderer keeps the GS's memory in several places at once (holders): the CPU's copy (scn::Memory), the GPU's copy (a
// buffer in the GS's layout) and the surfaces, images that frame and depth buffers are drawn into. Each block has a
// version, bumped whenever its content changes; a holder is in sync with a block when it holds that version.
//
// A holder that writes a block bumps its version and is then its only holder in sync. A holder that must read a block
// it is not in sync with takes it from one that is (the renderer decides how: scn_build.cpp). This class only keeps
// the books; it moves no data.
//
// One thread: the game's.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace scn {

// A holder: the CPU's copy, the GPU's copy, or a surface (surface_holder(n), n from 0)
using Holder = uint32_t;
inline constexpr Holder cpu_holder = 0;
inline constexpr Holder gpu_holder = 1;
inline constexpr Holder surface_holder(uint32_t n) { return 2 + n; }

class Blocks {
public:
    Blocks();

    // A new holder (a surface's) or one let go: in sync with nothing
    void forget(Holder h);

    bool in_sync(Holder h, uint32_t block) const;
    // Every block of the list in sync with h
    bool in_sync(Holder h, std::span<const uint32_t> blocks) const;

    // h wrote the block: its version bumped, unless h is a surface that wrote it last and is in sync (then no one else
    // is, and nothing compares its versions)
    void wrote(Holder h, uint32_t block);
    // h was given the block's content (a copy from a holder in sync): in sync now, no version bumped (and whoever
    // wrote it last no longer its only holder)
    void copied(Holder h, uint32_t block);

    // A holder in sync with the block: the CPU's copy first, then the GPU's, then a surface; none_holder when none is
    // (every block starts with the CPU's copy in sync, all zeros)
    static constexpr Holder none_holder = 0xFFFFFFFFu;
    Holder source(uint32_t block) const;
    // The newest version among the blocks (it changes whenever any of them does)
    uint32_t newest(std::span<const uint32_t> blocks) const;
    // The surface that wrote the block last, if it is its only holder in sync (none_holder otherwise)
    Holder writer(uint32_t block) const;
    // A count of the changes to the books: the same while no block's version or holders change
    uint64_t changes() const { return changes_; }

private:
    std::vector<uint32_t> version_;            // a block's
    std::vector<Holder> writer_;               // who bumped it last
    std::vector<std::vector<uint32_t>> held_;  // a holder's version of each block (0: none)
    std::vector<uint32_t> &held(Holder h);
    uint32_t next_ = 1;
    uint64_t changes_ = 0;
};

} // namespace scn
