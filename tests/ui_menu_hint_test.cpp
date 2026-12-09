// The "how to open" hint (port/ui/menu_hint.hpp): when it shows, for how long, with which keys
#include "key_glyphs.hpp"
#include "menu_hint.hpp"

#include <cstdio>
#include <string>

using namespace ui;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

bool contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

void start() {
    MenuHint hint;
    hint.tick(MenuHint::START_VBLANKS - 1, 1000, false, PadFamily::xbox);
    CHECK(!hint.shown(1000) && hint.waiting()); // (before the start of play)
    hint.tick(MenuHint::START_VBLANKS, 2000, false, PadFamily::xbox);
    CHECK(hint.shown(2000) && !hint.waiting());
    CHECK(hint.rml() == key_glyph_rml("F1") + " Settings");
    hint.tick(MenuHint::START_VBLANKS + 600, 9000, true, PadFamily::playstation); // (started: ticks change nothing)
    CHECK(hint.rml() == key_glyph_rml("F1") + " Settings");
    CHECK(hint.shown(2000 + MenuHint::SHOW_MS - 1) && !hint.shown(2000 + MenuHint::SHOW_MS));
    hint.pad_connected(20000, PadFamily::playstation); // a controller later: 5 s, its keys
    CHECK(hint.shown(20000 + MenuHint::AGAIN_MS - 1) && !hint.shown(20000 + MenuHint::AGAIN_MS));
    CHECK(contains(hint.rml(), "class=\"playstation\"") && contains(hint.rml(), "Settings"));
    hint.used(false, PadFamily::xbox); // a key pressed: F1 again
    CHECK(hint.rml() == key_glyph_rml("F1") + " Settings");
    hint.found(); // the menu opened: never again
    CHECK(!hint.shown(20001));
    hint.pad_connected(30000, PadFamily::xbox);
    CHECK(!hint.shown(30001));
}

void connected_at_start() {
    MenuHint hint;
    hint.pad_connected(500, PadFamily::nintendo); // (before the start: the start looks for itself)
    CHECK(!hint.shown(500));
    hint.tick(MenuHint::START_VBLANKS, 1000, true, PadFamily::nintendo);
    CHECK(hint.shown(1000) && contains(hint.rml(), "class=\"nintendo\""));
}

void scripted() {
    MenuHint hint;
    hint.disable();
    CHECK(!hint.waiting());
    hint.tick(MenuHint::START_VBLANKS, 1000, false, PadFamily::xbox);
    CHECK(!hint.shown(1000));
}

} // namespace

int main() {
    start();
    connected_at_start();
    scripted();
    if (failures != 0) {
        std::printf("ui_menu_hint: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_menu_hint: all passed\n");
    return 0;
}
