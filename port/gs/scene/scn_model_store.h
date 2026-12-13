// The scene renderer's copies of the models' vertices (--draw native; docs/plans/native-renderer.md, step 2c): each
// conversion of a batch's vertices (port/include/port/model_vertices.h) kept in one GPU buffer from when the game's
// thread hands it over until it is dropped, by its serial. These are the buffer's books: where each conversion is,
// and which parts are free. A part let go of is free again only once no picture still in flight can read it
// (held_vblanks after). No Vulkan here: the drawer writes the vertices where put says.
//
// One thread: the renderer's.
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <unordered_map>

namespace scn {

// Where a conversion is: its vertices in 64-byte units (scn_model.glsl's ModelVertex), then its morph targets in
// 16-byte units (vec4s), from the buffer's start
struct ModelPlace {
    uint32_t first_vertex = 0, vertex_count = 0;
    uint32_t first_target = 0, target_count = 0;
};

class ModelStore {
public:
    static constexpr uint32_t unit_bytes = 64;
    // vblanks a part let go of waits before it is used again: the pictures in flight and the frame kept for the
    // pictures between draw nothing older (a conversion is dropped 600 game frames after its last use)
    static constexpr uint64_t held_vblanks = 16;

    explicit ModelStore(uint64_t bytes);

    // Room for a conversion of vertex_count vertices and target_count targets: its place (kept by serial), or none
    // when there is no room or the serial is kept already
    std::optional<ModelPlace> put(uint64_t serial, uint32_t vertex_count, uint32_t target_count);
    // nullptr when the serial is not kept
    const ModelPlace *find(uint64_t serial) const;
    // The conversion let go of at `vblank`: its room used again from vblank + held_vblanks. An unknown serial is
    // ignored.
    void drop(uint64_t serial, uint64_t vblank);
    // The renderer is at `vblank`: rooms let go of long enough are free
    void vblank(uint64_t vblank);

    uint64_t bytes() const { return units_ * uint64_t{unit_bytes}; }
    uint64_t used_bytes() const { return used_units_ * uint64_t{unit_bytes}; }
    uint64_t most_used_bytes() const { return most_used_units_ * uint64_t{unit_bytes}; }
    uint64_t kept() const { return places_.size(); }
    uint64_t refused() const { return refused_; } // puts with no room

private:
    struct Held {
        uint64_t free_at;
        uint32_t first, count;
    };
    static uint32_t units_of(uint32_t vertex_count, uint32_t target_count);
    void free_room(uint32_t first, uint32_t count);

    uint32_t units_;
    std::map<uint32_t, uint32_t> free_; // first unit -> units, none touching another
    std::unordered_map<uint64_t, ModelPlace> places_;
    std::deque<Held> held_; // (in the order let go of: free_at rising)
    uint64_t used_units_ = 0, most_used_units_ = 0, refused_ = 0;
};

} // namespace scn
