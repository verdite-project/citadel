// The 2D between two game frames (scn_ui_motion.h): pieces found again by name, or by picture and drawing order
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

#include "scn_scene.h"
#include "scn_ui_motion.h"

using namespace scn;

namespace {

int failures = 0;

void expect(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", what);
        ++failures;
    }
}

struct Frame {
    std::vector<UiInstance> instances;
    std::vector<Vertex> vertices;

    void piece(uint64_t identity, float picture, float x, float y, uint32_t rgba = 0x80808080u) {
        instances.push_back({identity, 9, static_cast<uint32_t>(vertices.size()), 3, 1});
        for (int i = 0; i < 3; ++i) {
            vertices.push_back({x, y, 0, rgba, picture, 0, 1, 255});
        }
    }
    void text(std::string_view letters, float x, float y) {
        for (char letter : letters) {
            piece(0, letter, x, y);
            x += 10;
        }
    }
    float x(size_t i) const { return vertices[3 * i].x; }
    float y(size_t i) const { return vertices[3 * i].y; }
};

// `current` as half way from `before`
Frame half_way(const Frame &before, Frame current) {
    const FrameUi history = keep_ui_motion(before.instances, before.vertices);
    const UiMotion motion = find_ui_motion(history, current.instances, current.vertices);
    apply_ui_motion(history, motion, current.instances, current.vertices, 0.5f);
    return current;
}

void named_pieces() {
    Frame a, b;
    a.piece(1, 5, 0, 0);
    a.piece(2, 5, 10, 0);
    b.piece(2, 5, 30, 0);
    b.piece(1, 5, 20, 0);
    Frame mid = half_way(a, b);
    expect(mid.x(0) == 20 && mid.x(1) == 10, "named pieces drawn in another order were not found");

    b.instances[1].identity = 2;
    mid = half_way(a, b);
    expect(mid.x(0) == 30 && mid.x(1) == 20, "a name used twice was paired");
}

void changed_pieces_stay() {
    Frame a, b;
    a.piece(1, 5, 0, 0);
    a.piece(2, 5, 0, 0);
    a.piece(3, 5, 0, 0);
    b.piece(1, 6, 20, 0);
    b.piece(2, 5, 350, 0);
    b.piece(3, 5, 20, 0);
    b.instances[2].texture = 8;
    const Frame mid = half_way(a, b);
    expect(mid.x(0) == 20, "a piece showing another picture moved");
    expect(mid.x(1) == 350, "a piece moved across the screen");
    expect(mid.x(2) == 20, "a piece of another texture moved");
}

void colours_blend() {
    Frame a, b;
    a.piece(0, 5, 0, 0, 0x00FF4020u);
    b.piece(0, 5, 0, 0, 0x80014020u);
    expect(half_way(a, b).vertices[0].rgba == 0x40804020u, "a fade was not blended channel by channel");
}

// A list a row further on: the first row gone, another come in at the end
void list_scrolls() {
    Frame a, b;
    a.text("SWORD", 0, 0);
    a.text("DAGGER", 0, 20);
    a.text("SHIELD", 0, 40);
    b.text("DAGGER", 0, 12);
    b.text("SHIELD", 0, 32);
    b.text("SWORD", 0, 52);
    const Frame mid = half_way(a, b);
    bool rows = true, entered = true;
    for (size_t i = 0; i < 12; ++i) {
        rows = rows && mid.y(i) == (i < 6 ? 16.0f : 36.0f) && mid.x(i) == b.x(i);
    }
    for (size_t i = 12; i < 17; ++i) {
        entered = entered && mid.y(i) == 56;
    }
    expect(rows, "a scrolled list's rows did not move with it");
    expect(entered, "a row that came in did not come with the list");
}

// Another word in the same place: its letters are not slid over from the old word's
void text_changes() {
    Frame a, b;
    a.text("SWORD", 0, 0);
    b.text("SHIELD", 0, 0);
    const Frame mid = half_way(a, b);
    for (size_t i = 0; i < b.instances.size(); ++i) {
        expect(mid.x(i) == b.x(i), "a changed text's letter was moved");
    }
}

// Lone digits on a turning ring: each goes its own way, nearly its neighbour's
void ring_turns() {
    Frame a, b;
    a.piece(0, '2', 100, 200);
    a.piece(0, '9', 104, 230);
    a.piece(0, '2', 108, 260);
    b.piece(0, '2', 112, 160);
    b.piece(0, '9', 119, 192);
    b.piece(0, '2', 126, 224);
    const Frame mid = half_way(a, b);
    expect(mid.y(0) == 180 && mid.y(1) == 211 && mid.y(2) == 242, "a ring's digits did not turn with it");
}

// Rows of one plate: the first turned to the chosen one's picture, or one more come in, the others are still themselves
void rows_alike() {
    Frame a, b;
    a.piece(0, 6, 0, 100); // (the chosen row's)
    a.piece(0, 5, 0, 130);
    a.piece(0, 5, 0, 160);
    b.piece(0, 5, 0, 110);
    b.piece(0, 5, 0, 140);
    b.piece(0, 5, 0, 170);
    b.piece(0, 5, 0, 200);
    const Frame mid = half_way(a, b);
    expect(mid.y(0) == 105 && mid.y(1) == 135 && mid.y(2) == 165 && mid.y(3) == 195, "a list's plates changed rows");
}

// Rows of a list on a curve, each going further than the one above
void list_on_a_curve() {
    Frame a, b;
    a.piece(0, 5, 323, 343);
    a.piece(0, 5, 292, 371);
    b.piece(0, 5, 304, 359);
    b.piece(0, 5, 272, 400);
    const Frame mid = half_way(a, b);
    expect(mid.y(0) == 351 && mid.y(1) == 385.5f, "rows on a curve did not move");
}

// A ring going further in a frame than its digits are apart, one more alike come in: not taken for their neighbours
void ring_turns_fast() {
    Frame a, b;
    a.text("59", 0, 300);
    a.piece(0, '1', 0, 340);
    a.piece(0, '1', 0, 380);
    a.piece(0, '7', 300, 20);
    b.text("59", 0, 225);
    b.piece(0, '1', 0, 265);
    b.piece(0, '1', 0, 305);
    b.piece(0, '1', 0, 345);
    b.piece(0, '7', 300, 20);
    const Frame mid = half_way(a, b);
    expect(mid.y(2) == 302.5f && mid.y(3) == 342.5f && mid.y(4) == 382.5f, "a fast ring's digits changed rows");
}

// The save wheel turned up: the game draws from another row on, each with the same plates, and the row that comes in
// passes a piece that stands still. Each row keeps its own plates, and the new one comes in whole.
void wheel_turns() {
    auto name = [](uint64_t row, uint64_t piece) { return 0xE1ull << 56 | row << 8 | piece; };
    Frame a, b;
    for (int row = 1; row <= 3; ++row) {
        a.piece(name(row, 1), 5, 0, 120.0f * row);
        a.piece(name(row, 2), 6, 200, 120.0f * row);
    }
    a.piece(0, 7, 200, 30);
    for (int row = 0; row <= 2; ++row) {
        b.piece(name(row, 1), 5, 0, 120.0f * row + 80);
        b.piece(name(row, 2), 6, 200, 120.0f * row + 80);
    }
    b.piece(0, 7, 200, 30);
    const Frame mid = half_way(a, b);
    for (size_t i = 0; i < 6; ++i) {
        expect(mid.y(i) == b.y(i) - 40, "a row of the wheel lost its plates");
    }
    expect(mid.y(6) == 30, "a still piece went with the wheel");
}

void many_pieces() { // (past the alignment's table: nothing moved, nothing broken)
    Frame a, b;
    for (int i = 0; i < 2000; ++i) {
        a.piece(0, static_cast<float>(i % 7), static_cast<float>(i), 0);
        b.piece(0, static_cast<float>(i % 5 + 1), static_cast<float>(i), 0);
    }
    expect(half_way(a, b).instances.size() == 2000, "a crowded picture");
}

void bad_ranges() {
    Frame a, b;
    a.piece(0, 5, 0, 0);
    b.piece(0, 5, 20, 0);
    b.instances.push_back({0, 9, 2, 3, 1});
    b.instances.push_back({0, 9, 0xFFFFFFFFu, 6, 1});
    expect(half_way(a, b).x(0) == 10, "a piece beside ones out of range was not moved");
}

} // namespace

int main() {
    named_pieces();
    changed_pieces_stay();
    colours_blend();
    list_scrolls();
    text_changes();
    ring_turns();
    rows_alike();
    list_on_a_curve();
    ring_turns_fast();
    wheel_turns();
    many_pieces();
    bad_ranges();
    return failures != 0;
}
