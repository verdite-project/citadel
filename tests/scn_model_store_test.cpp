// The model store's books (port/gs/scene/scn_model_store.h): places by serial, room used again only after the
// vblanks held, free parts joined, a full store refusing.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "scn_model_store.h"

namespace {

int failures = 0;

void check(bool ok, const char *what, int line) {
    if (!ok) {
        std::fprintf(stderr, "scn_model_store_test:%d: %s\n", line, what);
        failures++;
    }
}
#define CHECK(x) check((x), #x, __LINE__)

void places() {
    scn::ModelStore store(uint64_t{64} * 100);
    auto a = store.put(1, 10, 0);
    auto b = store.put(2, 5, 6); // 6 targets: two more units
    CHECK(a && a->first_vertex == 0 && a->vertex_count == 10);
    CHECK(b && b->first_vertex == 10 && b->first_target == 15 * 4 && b->target_count == 6);
    CHECK(!store.put(1, 3, 0)); // (kept already)
    CHECK(store.find(2) != nullptr && store.find(2)->first_vertex == 10);
    CHECK(store.find(3) == nullptr);
    CHECK(store.used_bytes() == uint64_t{17} * 64 && store.kept() == 2);
}

void held_then_free() {
    scn::ModelStore store(uint64_t{64} * 20);
    CHECK(store.put(1, 10, 0).has_value());
    CHECK(store.put(2, 10, 0).has_value());
    CHECK(!store.put(3, 1, 0)); // full
    CHECK(store.refused() == 1);
    store.drop(1, 100);
    CHECK(store.find(1) == nullptr);
    store.vblank(100 + scn::ModelStore::held_vblanks - 1);
    CHECK(!store.put(3, 1, 0)); // (still held: a picture in flight may read it)
    store.vblank(100 + scn::ModelStore::held_vblanks);
    auto c = store.put(3, 10, 0);
    CHECK(c && c->first_vertex == 0);
    store.drop(99, 0); // (unknown: ignored)
    CHECK(store.kept() == 2);
}

void joined() {
    scn::ModelStore store(uint64_t{64} * 30);
    for (uint64_t i = 0; i < 3; i++) {
        CHECK(store.put(i, 10, 0).has_value());
    }
    store.drop(0, 0);
    store.drop(2, 0);
    store.drop(1, 0);
    store.vblank(scn::ModelStore::held_vblanks);
    CHECK(store.used_bytes() == 0);
    auto all = store.put(7, 30, 0); // (the three parts joined into one)
    CHECK(all && all->first_vertex == 0);
}

} // namespace

int main() {
    places();
    held_then_free();
    joined();
    if (failures != 0) {
        return EXIT_FAILURE;
    }
    std::printf("scn_model_store_test: all passed\n");
    return EXIT_SUCCESS;
}
