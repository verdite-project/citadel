// One row of the player menu's settings, whatever holds it (settings_rows.hpp): Holyland's port/ui/setting_row.cpp,
// less its pictures. No settings code: only the row's own functions.
#include "settings_rows.hpp"

#include <cstdio>

#include "port/controls.h"

namespace ui {

int row_choice_index(const SettingRow &row, int value) {
    for (size_t i = 0; i < row.choices.size(); i++) {
        if (row.choices[i].value == value) {
            return int(i);
        }
    }
    return -1;
}

RowShape row_shape(const SettingRow &r) {
    RowShape shape = {r.kind, r.enabled == nullptr || r.enabled(), int(r.choices.size()), 0};
    if (r.kind == RowKind::binding) {
        shape.choice_count = BINDING_SLOTS;
        shape.current = -1;
    }
    if ((r.kind == RowKind::choice || r.kind == RowKind::toggle) && r.get != nullptr) {
        shape.current = row_choice_index(r, r.get());
    }
    return shape;
}

bool row_choice_enabled(const SettingRow &r, int choice) {
    if (choice < 0 || size_t(choice) >= r.choices.size()) {
        return false;
    }
    const Choice &c = r.choices[size_t(choice)];
    return c.enabled == nullptr || c.enabled();
}

void row_choose(const SettingRow &r, int choice) {
    if (row_choice_enabled(r, choice) && r.set != nullptr) {
        r.set(r.choices[size_t(choice)].value);
    }
}

void row_step(const SettingRow &r, int delta) {
    if (r.kind != RowKind::number || r.set == nullptr || r.get == nullptr || r.range.step <= 0) {
        return;
    }
    // to the next whole step, so a value between steps (from settings.json) lands on one
    const int value = r.get();
    const int below = (value - r.range.min) % r.range.step != 0 ? 0 : -1;
    const int steps = (value - r.range.min) / r.range.step + (delta > 0 ? 1 : below);
    int next = r.range.min + steps * r.range.step;
    const int top = row_range_max(r);
    next = next < r.range.min ? r.range.min : next > top ? top : next;
    if (next != value) {
        r.set(next);
    }
}

void row_activate(const SettingRow &r) {
    if (r.act != nullptr) {
        r.act();
    }
}

std::string row_value_text(const SettingRow &r) {
    char text[96] = "";
    switch (r.kind) {
    case RowKind::choice:
    case RowKind::toggle: {
        if (r.get == nullptr) {
            return text;
        }
        // the row's own text when it gives one ("The Screen's (120)"), else the chosen choice's label
        const int value = r.get();
        if (r.describe != nullptr) {
            r.describe(value, text, sizeof(text));
        }
        const int at = row_choice_index(r, value);
        if (text[0] == 0 && at >= 0) {
            return r.choices[size_t(at)].label;
        }
        return text;
    }
    case RowKind::number:
        if (r.get == nullptr) {
            return text;
        }
        if (r.describe != nullptr) {
            r.describe(r.get(), text, sizeof(text));
        } else {
            std::snprintf(text, sizeof(text), "%d", r.get());
        }
        return text;
    case RowKind::action:
    case RowKind::heading:
    case RowKind::binding:
        break;
    }
    return text;
}

namespace {

bool is_slot(const SettingRow &r, int slot) {
    return r.kind == RowKind::binding && r.action >= 0 && r.action < ACTION_COUNT && slot >= 0 && slot < BINDING_SLOTS;
}

} // namespace

std::string row_slot_text(const SettingRow &r, int slot) {
    if (!is_slot(r, slot)) {
        return {};
    }
    char text[64] = "";
    port_controls_binding_label(port_controls()->bindings[r.action][slot], text, sizeof(text));
    return text;
}

bool row_slot_listening(const SettingRow &r, int slot) {
    int action = -1, waiting = -1;
    return is_slot(r, slot) && port_controls_listening(&action, &waiting) != 0 && action == r.action && waiting == slot;
}

int row_range_max(const SettingRow &r) { return r.range_max != nullptr ? r.range_max() : r.range.max; }

float row_number_fraction(const SettingRow &r) {
    const int top = row_range_max(r);
    if (r.kind != RowKind::number || top <= r.range.min || r.get == nullptr) {
        return 0.0f;
    }
    const float f = float(r.get() - r.range.min) / float(top - r.range.min);
    return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}

} // namespace ui
