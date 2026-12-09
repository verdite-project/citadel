// The "how to open" hint: menu_hint.hpp
#include "menu_hint.hpp"

#include "key_glyphs.hpp"

namespace ui {

void MenuHint::tick(uint64_t vblank, uint64_t now_ms, bool pad_connected, PadFamily family) {
    if (started_ || vblank < START_VBLANKS) {
        return;
    }
    started_ = true;
    until_ms_ = now_ms + SHOW_MS;
    pad_ = pad_connected;
    family_ = family;
}

void MenuHint::pad_connected(uint64_t now_ms, PadFamily family) {
    if (!started_) {
        return; // (the start's own showing looks for a controller itself)
    }
    until_ms_ = now_ms + AGAIN_MS;
    pad_ = true;
    family_ = family;
}

void MenuHint::used(bool pad, PadFamily family) {
    pad_ = pad;
    family_ = pad ? family : family_;
}

void MenuHint::found() { found_ = true; }

void MenuHint::disable() { disabled_ = true; }

bool MenuHint::shown(uint64_t now_ms) const { return started_ && !found_ && !disabled_ && now_ms < until_ms_; }

std::string MenuHint::rml() const {
    if (pad_) {
        return pad_glyph_rml(family_, PadButton::left_stick) + "<span class=\"plus\">+</span>" +
               pad_glyph_rml(family_, PadButton::right_stick) + " Settings";
    }
    return key_glyph_rml("F1") + " Settings";
}

} // namespace ui
