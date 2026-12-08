// The books of who holds each block's newest content (scn_blocks.h).
#include "scn_blocks.h"

#include "scn_memory.h"

#include <algorithm>

namespace scn {

Blocks::Blocks() : version_(block_count, 1), writer_(block_count, cpu_holder) {
    // the CPU's copy starts in sync with every block (all zeros, as the GS's memory is taken to start)
    held_.resize(2);
    held_[cpu_holder].assign(block_count, 1);
    held_[gpu_holder].assign(block_count, 0);
    next_ = 2;
}

std::vector<uint32_t> &Blocks::held(Holder h) {
    if (h >= held_.size()) {
        held_.resize(h + 1);
    }
    if (held_[h].empty()) {
        held_[h].assign(block_count, 0);
    }
    return held_[h];
}

void Blocks::forget(Holder h) {
    changes_++;
    if (h < held_.size()) {
        held_[h].assign(block_count, 0);
    }
    for (uint32_t b = 0; b < block_count; b++) {
        if (writer_[b] == h) {
            writer_[b] = none_holder;
        }
    }
}

bool Blocks::in_sync(Holder h, uint32_t block) const {
    return h < held_.size() && !held_[h].empty() && held_[h][block % block_count] == version_[block % block_count];
}

bool Blocks::in_sync(Holder h, std::span<const uint32_t> blocks) const {
    for (uint32_t b : blocks) {
        if (!in_sync(h, b)) {
            return false;
        }
    }
    return true;
}

void Blocks::wrote(Holder h, uint32_t block) {
    block %= block_count;
    std::vector<uint32_t> &mine = held(h);

    // a surface writing again what only it holds changes nothing anyone else sees; the CPU's copy's writes always count
    // (what it holds is compared by version: textures, uploads skipped)
    if (h != cpu_holder && writer_[block] == h && mine[block] == version_[block]) {
        return;
    }
    version_[block] = ++next_;
    mine[block] = version_[block];
    changes_++;
    writer_[block] = h;
}

void Blocks::copied(Holder h, uint32_t block) {
    block %= block_count;
    std::vector<uint32_t> &mine = held(h);
    if (mine[block] != version_[block]) {
        mine[block] = version_[block];
        changes_++;
    }
    if (writer_[block] != h) {
        writer_[block] = none_holder; // two in sync now: the writer's next write must bump the version
    }
}

Holder Blocks::source(uint32_t block) const {
    block %= block_count;
    for (Holder h = 0; h < held_.size(); h++) {
        if (!held_[h].empty() && held_[h][block] == version_[block]) {
            return h;
        }
    }
    return none_holder;
}

uint32_t Blocks::newest(std::span<const uint32_t> blocks) const {
    uint32_t n = 0;

    for (uint32_t b : blocks) {
        n = std::max(n, version_[b % block_count]);
    }
    return n;
}

Holder Blocks::writer(uint32_t block) const {
    block %= block_count;
    Holder w = writer_[block];

    return w >= 2 && in_sync(w, block) ? w : none_holder;
}

} // namespace scn
