// The keys' pictures (port/ui/key_pictures.h, key_letters.h, key_glyphs.hpp), as Holyland's button_pictures_test's
// key parts: widths as a real keyboard's, the labels, the letters' ink; and the overlays' side: a key's name to its
// image source and back, other sources refused, the image premultiplied.
#include <cstdio>
#include <string>
#include <string_view>

#include "key_glyphs.hpp"
#include "key_letters.h"
#include "key_pictures.h"

using namespace pcr;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

uint32_t channel(uint32_t colour, uint32_t c) { return (colour >> (8 * c)) & 0xFF; }

void test_key_widths() {
    CHECK(key_width_u("F") == 1.0f);
    CHECK(key_width_u("Tab") == 1.5f);
    CHECK(key_width_u("Return") == 2.25f);
    CHECK(key_width_u("Right Shift") == 2.75f);
    CHECK(key_width_u("Space") == 3.0f);
    KeyPicture one = key_picture("F", 2), enter = key_picture("Return", 2);
    CHECK(one.width == uint32_t(key_unit) * 2 && one.height == uint32_t(key_unit) * 2);
    CHECK(enter.height == one.height && enter.width >= one.width * 2);
    CHECK(one.texels.size() == size_t(one.width) * one.height);
    CHECK(channel(one.texels[0], 3) == 0); // (clear round the key)
    CHECK(channel(one.texels[size_t(one.height / 3) * one.width + one.width / 4], 3) == 255);
}

// The keys' letters: ink where a letter's stroke is, none beside it, wider text for more letters
void test_key_text() {
    const LetterText bar(key_font(), "I", 50.0f, 50.0f, 20.0f);
    CHECK(bar.ink(50.0f, 50.0f) > 0.9f);
    CHECK(bar.ink(50.0f, 75.0f) == 0.0f);
    CHECK(bar.ink(70.0f, 50.0f) == 0.0f);
    const LetterText up(key_font(), std::string(1, arrow_up), 50.0f, 50.0f, 20.0f);
    CHECK(up.ink(50.0f, 50.0f) > 0.9f);
    CHECK(LetterText::width_for(key_font(), "SHIFT", 10.0f) > LetterText::width_for(key_font(), "F", 10.0f) * 3);
    CHECK(LetterText::width_for(key_font(), "", 10.0f) == 0.0f);
}

void test_key_label_text() {
    CHECK(key_label_text("F") == "F");
    CHECK(key_label_text("Escape") == "ESC");
    CHECK(key_label_text("Left Shift") == "SHIFT");
    CHECK(key_label_text("Up") == std::string(1, arrow_up));
    CHECK(key_label_text("Mouse left") == "LMB");
    CHECK(key_label_text("Mouse wheel up") == std::string("WH") + arrow_up);
    CHECK(key_label_text("Keypad 5") == "5");
    CHECK(key_label_text("a") == "A");
    CHECK(key_label_text("ScrollLock").size() == 5);
    CHECK(key_label_text("").empty());
}

// The RML names the key's image; the overlays load it from that name alone
void test_glyph_sources() {
    const std::string rml = ui::key_glyph_rml("F1");
    CHECK(rml == "<keycap><img src=\"keycap/4631.tex\"/></keycap>");
    CHECK(ui::is_key_glyph_source("keycap/4631.tex"));
    CHECK(!ui::is_key_glyph_source("keycap/463.tex"));  // (an odd count of digits)
    CHECK(!ui::is_key_glyph_source("keycap/46zz.tex")); // (not hex)
    CHECK(!ui::is_key_glyph_source("keycap/.tex"));
    CHECK(!ui::is_key_glyph_source("other/4631.tex"));
    CHECK(!ui::is_key_glyph_source("keycap/4631.png"));
    CHECK(!ui::load_key_glyph("logo.alpha").has_value());
    // (the escaping: a name with a quote stays inside its attribute)
    CHECK(ui::key_glyph_rml("\"").find("keycap/22.tex") != std::string::npos);

    const std::optional<ui::TextureUpload> upload = ui::load_key_glyph("keycap/4631.tex");
    CHECK(upload.has_value());
    if (upload) {
        CHECK(upload->width > 0 && upload->height > 0);
        CHECK(upload->rgba.size() == size_t(upload->width) * size_t(upload->height) * 4);
        bool premultiplied = true;
        for (size_t i = 0; i < upload->rgba.size(); i += 4) {
            for (size_t c = 0; c < 3; c++) {
                premultiplied = premultiplied && upload->rgba[i + c] <= upload->rgba[i + 3];
            }
        }
        CHECK(premultiplied);
    }
}

} // namespace

int main() {
    test_key_widths();
    test_key_text();
    test_key_label_text();
    test_glyph_sources();
    if (failures != 0) {
        std::printf("ui_key_glyphs: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_key_glyphs: all passed\n");
    return 0;
}
