// The model store's books (scn_model_store.h): first fit over the free parts, kept apart from touching ones.
#include "scn_model_store.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace scn {

ModelStore::ModelStore(uint64_t bytes) {
    uint64_t units = bytes / unit_bytes;
    units_ = units > std::numeric_limits<uint32_t>::max() ? std::numeric_limits<uint32_t>::max()
                                                          : static_cast<uint32_t>(units);
    if (units_ != 0) {
        free_.emplace(0u, units_);
    }
}

uint32_t ModelStore::units_of(uint32_t vertex_count, uint32_t target_count) {
    constexpr uint32_t targets_a_unit = unit_bytes / 16;
    return vertex_count + (target_count + targets_a_unit - 1) / targets_a_unit;
}

std::optional<ModelPlace> ModelStore::put(uint64_t serial, uint32_t vertex_count, uint32_t target_count) {
    uint32_t units = units_of(vertex_count, target_count);
    if (places_.count(serial) != 0 || units == 0 || vertex_count > units_ || target_count / 4 > units_) {
        return std::nullopt;
    }
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->second < units) {
            continue;
        }
        uint32_t first = it->first, left = it->second - units;
        free_.erase(it);
        if (left != 0) {
            free_.emplace(first + units, left);
        }
        ModelPlace place;
        place.first_vertex = first;
        place.vertex_count = vertex_count;
        place.first_target = (first + vertex_count) * (unit_bytes / 16);
        place.target_count = target_count;
        places_.emplace(serial, place);
        used_units_ += units;
        most_used_units_ = std::max(most_used_units_, used_units_);
        return place;
    }
    refused_++;
    return std::nullopt;
}

const ModelPlace *ModelStore::find(uint64_t serial) const {
    auto it = places_.find(serial);
    return it != places_.end() ? &it->second : nullptr;
}

void ModelStore::drop(uint64_t serial, uint64_t vblank) {
    auto it = places_.find(serial);
    if (it == places_.end()) {
        return;
    }
    const ModelPlace &p = it->second;
    held_.push_back(Held{vblank + held_vblanks, p.first_vertex, units_of(p.vertex_count, p.target_count)});
    places_.erase(it);
}

void ModelStore::vblank(uint64_t vblank) {
    while (!held_.empty() && held_.front().free_at <= vblank) {
        free_room(held_.front().first, held_.front().count);
        used_units_ -= held_.front().count;
        held_.pop_front();
    }
}

void ModelStore::free_room(uint32_t first, uint32_t count) {
    auto next = free_.lower_bound(first);
    if (next != free_.end() && first + count == next->first) {
        count += next->second;
        next = free_.erase(next);
    }
    if (next != free_.begin()) {
        auto before = std::prev(next);
        if (before->first + before->second == first) {
            before->second += count;
            return;
        }
    }
    free_.emplace(first, count);
}

} // namespace scn
