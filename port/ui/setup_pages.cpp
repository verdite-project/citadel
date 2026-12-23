// The first-start setup as data (port/ui/setup_pages.hpp), as Holyland's. The rows named here are the player menu's
// (port/ui/settings_rows.cpp), by their section's id and their label; setup_problems names any that are not found.
#include "setup_pages.hpp"

#include <cstdio>
#include <iterator>

extern "C" {
#include "port/antialias.h"
#include "port/pacing.h"
#include "port/widescreen.h"
}

namespace ui {

namespace {

using enum SetupDevice;

constexpr SetupRowRef own(SetupOwn row) noexcept {
    SetupRowRef ref;
    ref.own = row;
    return ref;
}

// ---- The pages ----------------------------------------------------------------------------------------------------
// (Holyland's Gameplay and Quick Slots pages are King's Field IV's options; as in Holyland, the map and HUD options
// and the game's speed are left to F1)
constexpr SetupRowRef welcome_rows[] = {
    own(SetupOwn::card_ps2),  own(SetupOwn::card_balanced), own(SetupOwn::card_modern),
    own(SetupOwn::card_keep), own(SetupOwn::skip),          own(SetupOwn::cancel),
};

constexpr SetupRowRef controls_rows[] = {
    own(SetupOwn::device),
    {"bindings", "Control Preset"},
    {"controls", "Invert Right Stick X", pad},
    {"controls", "Invert Right Stick Y", pad},
    {"controls", "Mouse Look", keyboard},
    {"controls", "Mouse Sensitivity", keyboard},
    {"controls", "Invert Y Axis", keyboard},
    own(SetupOwn::next),
};

constexpr SetupRowRef picture_rows[] = {
    {"graphics", "Frame Rate"},   {"display", "Widescreen"},     {"display", "HUD Placement"},
    {"display", "Field of View"}, {"graphics", "Anti-Aliasing"}, {"gameplay", "Game Language"},
    own(SetupOwn::next),
};

constexpr SetupRowRef ready_rows[] = {own(SetupOwn::finish)};

const SetupPage pages[] = {
    {"welcome", "Welcome", "Choose a preset. You can change individual settings on the next pages.", welcome_rows,
     PreviewKind::none},
    {"controls", "Controls",
     "Keyboard, mouse and controller always work. The input device only filters the settings shown.", controls_rows,
     PreviewKind::controls},
    {"picture", "Display and Language", "Changes preview live in the background.", picture_rows, PreviewKind::screen},
    {"ready", "Finish", "Press F1, or L3 + R3 on a controller, to open settings at any time.", ready_rows,
     PreviewKind::summary},
};

// ---- The presets: Original, Balanced, Modern ----------------------------------------------------------------------
const PresetValue presets[] = {
    {"graphics", "Frame Rate", {30, PORT_PACING_SCREEN, PORT_PACING_SCREEN}},
    {"display", "Widescreen", {PORT_SHAPE_4_3, PORT_SHAPE_4_3, PORT_SHAPE_FILL}},
    {"graphics", "Anti-Aliasing", {PORT_AA_FXAA, PORT_AA_SMAA, PORT_AA_SMAA}}, // (no SMAA T2x here: SMAA)
    {"display", "Field of View", {75, 75, 75}},                                // (the game's: the player opts in)
};

// ---- Every player's, never asked ----------------------------------------------------------------------------------
const GrantedValue granted[] = {
    {"display", "Fullscreen", 1, false}, // (at the screen's own size)
    {"graphics", "VSync", 1, false},
    {"graphics", "Anisotropic Filtering", 16, false},
};

// ---- The setup's own rows -----------------------------------------------------------------------------------------
const char ps2_text[] = "30 FPS and 4:3, as the PS2 showed it, with FXAA.";
const char balanced_text[] = "Your display's refresh rate, 4:3 and SMAA.";
const char modern_text[] = "Balanced, filling a widescreen display.";
const Choice devices[] = {{"Keyboard & Mouse", 0}, {"Controller", 1}};

struct OwnRow {
    SetupOwn own;
    SettingRow row;
};
const OwnRow own_rows[] = {
    {SetupOwn::none, {"", "", RowKind::heading}},
    {SetupOwn::card_ps2, {"Original", ps2_text, RowKind::action}},
    {SetupOwn::card_balanced, {"Balanced", balanced_text, RowKind::action}},
    {SetupOwn::card_modern, {"Modern", modern_text, RowKind::action}},
    {SetupOwn::card_keep, {"Current Settings", "Start from your current settings.", RowKind::action}},
    {SetupOwn::skip,
     {"Skip", "Start the game with display settings for this monitor. Other settings stay as they are.",
      RowKind::action}},
    {SetupOwn::cancel, {"Cancel", "Discard changes and restore your previous settings.", RowKind::action}},
    {SetupOwn::device,
     {"Input Device", "Filters the settings shown. All devices work at any time.", RowKind::choice, devices}},
    {SetupOwn::next, {"Next", "", RowKind::action}},
    {SetupOwn::finish, {"Finish", "Apply these settings and start the game.", RowKind::action}},
};

void problem(std::string &out, const char *tab_id, const char *label, const char *what) {
    char line[160];
    std::snprintf(line, sizeof(line), "%s%s / %s: %s", out.empty() ? "" : "; ", tab_id, label, what);
    out += line;
}

// The value is one the row can hold: one of its choices, or in its range
bool holds(const SettingRow &row, int value) {
    if (row.kind == RowKind::number) {
        return value >= row.range.min && value <= row_range_max(row);
    }
    return row_choice_index(row, value) >= 0;
}

void check_value(std::string &out, RowFinder find, const char *tab_id, const char *label, int value) {
    const SettingRow *row = find(tab_id, label);
    if (row == nullptr) {
        problem(out, tab_id, label, "no such row");
    } else if (row->set == nullptr) {
        problem(out, tab_id, label, "the row sets nothing");
    } else if (!holds(*row, value)) {
        problem(out, tab_id, label, "a value the row cannot hold");
    }
}

} // namespace

std::span<const SetupPage> setup_pages() { return pages; }

std::span<const PresetValue> preset_values() { return presets; }

std::span<const GrantedValue> granted_values() { return granted; }

const char *preset_name(Preset preset) {
    switch (preset) {
    case Preset::ps2:
        return "Original";
    case Preset::balanced:
        return "Balanced";
    case Preset::modern:
        return "Modern";
    }
    return "";
}

const char *preset_text(Preset preset) {
    switch (preset) {
    case Preset::ps2:
        return ps2_text;
    case Preset::balanced:
        return balanced_text;
    case Preset::modern:
        return modern_text;
    }
    return "";
}

const SettingRow &setup_own_row(SetupOwn own) {
    for (const OwnRow &row : own_rows) {
        if (row.own == own) {
            return row.row;
        }
    }
    return own_rows[0].row;
}

std::string setup_problems(RowFinder find) {
    std::string out;
    for (const SetupPage &page : pages) {
        for (const SetupRowRef &ref : page.rows) {
            if (ref.own == SetupOwn::none && find(ref.tab_id, ref.label) == nullptr) {
                problem(out, ref.tab_id, ref.label, "no such row");
            }
        }
    }
    for (const PresetValue &preset : presets) {
        for (int value : preset.value) {
            check_value(out, find, preset.tab_id, preset.label, value);
        }
    }
    for (const GrantedValue &value : granted) {
        check_value(out, find, value.tab_id, value.label, value.value);
    }
    return out;
}

} // namespace ui
