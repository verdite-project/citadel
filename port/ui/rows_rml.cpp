// A page's rows and help as RML (rows_rml.hpp): Holyland's port/ui/rows_rml.cpp, less the key bindings' slots and
// the choices' pictures, which Citadel's rows do not have yet
#include "rows_rml.hpp"

#include <cstdio>

namespace ui {

void rml_escaped(std::string &out, std::string_view text) {
    for (char c : text) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            out += c;
        }
    }
}

namespace {

// The ends a choice or toggle can be stepped to: whether the current is the first, or the last, that can be chosen
void choice_ends(const RowSource &rows, int tab, int row, const RowShape &shape, bool &first, bool &last) {
    first = last = shape.current >= 0;
    for (int c = 0; shape.current >= 0 && c < shape.choice_count; c++) {
        if (rows.choice_enabled(tab, row, c)) {
            first = first && !(c < shape.current);
            last = last && !(c > shape.current);
        }
    }
}

// A row's value: the arrows either side on the focused row (dim at the ends), a number's bar under it
void value_rml(std::string &out, const RowSource &rows, int tab, int row, const RowShape &shape, bool focused) {
    out += shape.kind == RowKind::toggle && shape.current == 0 ? "<value class=\"off\">" : "<value>";
    const bool arrows = focused && shape.enabled;
    bool first = false, last = false;
    if (shape.kind == RowKind::choice || shape.kind == RowKind::toggle) {
        choice_ends(rows, tab, row, shape, first, last);
    } else if (shape.kind == RowKind::number) {
        const float f = rows.number_fraction(tab, row);
        first = f <= 0.0f;
        last = f >= 1.0f;
        char width[32];
        std::snprintf(width, sizeof(width), "%.1f%%", double(f) * 100.0);
        out += std::string("<bar><fill style=\"width: ") + width + "\"></fill></bar>";
    }
    if (arrows) {
        out += first ? "<arrow class=\"end\">&lt;</arrow>" : "<arrow data-step=\"-1\">&lt;</arrow>";
    }
    rml_escaped(out, rows.value_text(tab, row));
    if (arrows) {
        out += last ? "<arrow class=\"end\">&gt;</arrow>" : "<arrow data-step=\"1\">&gt;</arrow>";
    }
    out += "</value>";
}

// A binding's slots: the chosen one marked on the focused row, the one waiting for its key marked
void slots_rml(std::string &out, const RowSource &rows, const MenuModel &model, int tab, int row, const RowShape &shape,
               bool focused) {
    out += "<value class=\"slots\">";
    for (int slot = 0; slot < shape.choice_count; slot++) {
        out += "<slot data-row=\"" + std::to_string(row) + "\" data-slot=\"" + std::to_string(slot) + "\" class=\"";
        out += focused && slot == model.slot() ? "chosen " : "";
        out += rows.slot_listening(tab, row, slot) ? "listening" : "";
        out += "\">";
        const std::string picture = rows.slot_rml(tab, row, slot);
        if (rows.slot_listening(tab, row, slot)) {
            out += "...";
        } else if (!picture.empty()) {
            out += picture;
        } else {
            rml_escaped(out, rows.slot_text(tab, row, slot));
        }
        out += "</slot>";
    }
    out += "</value>";
}

// An open list's choices: the highlighted, the chosen and the dimmed marked
void list_rml(std::string &out, const RowSource &rows, const MenuModel &model, int tab, int row,
              const RowShape &shape) {
    const SettingRow &r = rows.row(tab, row);
    out += "<list>";
    for (int c = 0; c < shape.choice_count; c++) {
        out += "<choice data-choice=\"" + std::to_string(c) + "\" class=\"";
        out += c == model.list_choice() ? "highlighted " : "";
        out += c == shape.current ? "chosen " : "";
        out += rows.choice_enabled(tab, row, c) ? "" : "dimmed";
        out += "\">";
        rml_escaped(out, r.choices[size_t(c)].label);
        out += "</choice>";
    }
    out += "</list>";
}

} // namespace

std::string rows_rml(const RowSource &rows, const MenuModel &model) {
    std::string out;
    const int tab = model.tab();
    for (int row = 0; row < rows.row_count(tab); row++) {
        const RowShape shape = rows.shape(tab, row);
        const SettingRow &r = rows.row(tab, row);
        if (shape.kind == RowKind::heading) {
            out += row == 0 ? "<row class=\"heading first\"><label>" : "<row class=\"heading\"><label>";
            rml_escaped(out, r.label);
            out += "</label></row>";
            continue;
        }
        const bool focused = row == model.row();
        const bool open = focused && model.list_open();
        out += "<row id=\"row-" + std::to_string(row) + "\" data-row=\"" + std::to_string(row) + "\" class=\"";
        out += focused ? "focused " : "";
        out += shape.enabled ? "" : "disabled ";
        out += shape.kind == RowKind::action ? "action " : "";
        out += shape.kind == RowKind::binding ? "binding " : "";
        out += open ? "open " : "";
        out += rows.row_classes(tab, row);
        out += "\"><label>";
        rml_escaped(out, r.label);
        out += "</label>";
        if (shape.kind == RowKind::action) {
            out += focused && shape.enabled ? "<value>Enter</value>" : "";
        } else if (shape.kind == RowKind::binding) {
            slots_rml(out, rows, model, tab, row, shape, focused);
        } else {
            value_rml(out, rows, tab, row, shape, focused);
        }
        out += "</row>";
        if (open) {
            list_rml(out, rows, model, tab, row, shape);
        }
    }
    return out;
}

std::string help_rml(const RowSource &rows, const MenuModel &model) {
    const int tab = model.tab(), row = model.row();
    if (row < 0) {
        return "";
    }
    const SettingRow &r = rows.row(tab, row);
    std::string out = "<h2>";
    rml_escaped(out, r.label);
    out += "</h2>";
    std::string_view help = r.help;
    while (!help.empty()) {
        const size_t end = help.find('\n');
        out += "<p>";
        rml_escaped(out, help.substr(0, end));
        out += "</p>";
        help = end == std::string_view::npos ? std::string_view() : help.substr(end + 1);
    }
    if (!rows.shape(tab, row).enabled) {
        out += "<p class=\"note\">Not available with the other settings as they are.</p>";
    }
    if (r.note != nullptr && r.note() != nullptr && r.note()[0] != 0) {
        out += "<p class=\"note\">";
        rml_escaped(out, r.note());
        out += "</p>";
    }
    return out;
}

} // namespace ui
