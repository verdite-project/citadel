// The first-start setup's page as RML (port/ui/setup_view.hpp), as Holyland's. The previews are boxes the style sheet
// draws (menu.rcss: preview, monitor, picture, mark): a 16:9 screen with the game's picture in it at its shape, and
// on it the gauges where the HUD's placement puts them; what the keys or the sticks do; each page's choices.
#include "setup_view.hpp"

#include <initializer_list>
#include <algorithm>
#include <cstdio>
#include <optional>
#include <span>

#include "key_glyphs.hpp"
#include "rows_rml.hpp"

extern "C" {
#include "port/controls.h"
#include "port/platform.h"
#include "port/widescreen.h"
}

namespace ui {

namespace {

// a box placed in its parent, in percent of it
std::string placed(const char *element, const char *classes, float left, float top, float width, float height,
                   const std::string &inner = {}) {
    char style[160];
    std::snprintf(style, sizeof(style), "left: %.2f%%; top: %.2f%%; width: %.2f%%; height: %.2f%%;", double(left),
                  double(top), double(width), double(height));
    return std::string("<") + element + " class=\"" + classes + "\" style=\"" + style + "\">" + inner + "</" + element +
           ">";
}

std::string caption(const char *text) {
    std::string out = "<caption>";
    rml_escaped(out, text);
    return out + "</caption>";
}

float aspect(PortShape shape) { return shape.down > 0 ? float(shape.across) / float(shape.down) : 4.0f / 3.0f; }

// The game's picture in a 16:9 screen, in percent of the screen: as wide as its shape, centred (a shape wider than
// 16:9 shown whole across)
struct Picture {
    float left, width;
};
Picture picture() {
    const float width = std::min(100.0f, 100.0f * aspect(port_picture_shape()) * 9.0f / 16.0f);
    return Picture{(100.0f - width) / 2.0f, width};
}

// The gauges' place: the picture's top left, or the HUD area's (centred in the picture) with another placement
std::string gauges() {
    const Picture p = picture();
    float area = 1.0f; // (the HUD area's width, a share of the picture's)
    const PortHudArea *hud = port_hud_area(port_options.widescreen_hud);
    if (hud != nullptr && hud->shape.down > 0) {
        area = std::min(1.0f, aspect(hud->shape) / aspect(port_picture_shape()));
    }
    const float left = p.left + p.width * (1.0f - area) / 2.0f + 3.0f;
    return placed("mark", "gauges", left, 4.0f, 22.0f, 5.0f);
}

std::string screen_preview() {
    const Picture p = picture();
    const char *text = port_options.widescreen != PORT_SHAPE_4_3
                           ? "Shows more at the sides. Menus and messages stay 4:3."
                           : "4:3 with black bars at the sides.";
    return "<preview><monitor>" + placed("picture", "", p.left, 0.0f, p.width, 100.0f, gauges()) + "</monitor>" +
           caption(text) + "</preview>";
}

// The keys bound to some actions (each one's first slot) as their pictures; a dash when none is
std::string keys_of(std::initializer_list<int> actions) {
    std::string out;
    for (int action : actions) {
        const int binding = port_controls()->bindings[action][0];
        if (binding != BINDING_NONE) {
            char text[32] = "";
            port_controls_binding_label(binding, text, sizeof(text));
            out += key_glyph_rml(text);
        }
    }
    return out.empty() ? "-" : out;
}

void line(std::string &out, const std::string &keys, const char *what) {
    out += "<legend>" + keys + "<what>";
    rml_escaped(out, what);
    out += "</what></legend>";
}

// What a controller's stick does under the play actions' bindings ("Move and Turn", "Look and Turn"), or empty
std::string stick_does(int first_half) {
    static const struct {
        const char *what;
        int actions[4];
    } kinds[] = {
        {"Move", {ACTION_WALK_FORWARD, ACTION_WALK_BACK, ACTION_STRAFE_LEFT, ACTION_STRAFE_RIGHT}},
        {"Look", {ACTION_LOOK_UP, ACTION_LOOK_DOWN, -1, -1}},
        {"Turn", {ACTION_TURN_LEFT, ACTION_TURN_RIGHT, -1, -1}},
        {"Attack", {ACTION_ATTACK_UP, ACTION_ATTACK_DOWN, ACTION_ATTACK_LEFT, ACTION_ATTACK_RIGHT}},
    };
    const PortControls *controls = port_controls();
    std::string out;
    for (const auto &kind : kinds) {
        bool on_stick = false;
        for (int action : kind.actions) {
            for (int slot = 0; action >= 0 && slot < BINDING_SLOTS; slot++) {
                const int binding = controls->bindings[action][slot];
                on_stick = on_stick || (BINDING_KIND(binding) == BINDING_STICK && BINDING_CODE(binding) >= first_half &&
                                        BINDING_CODE(binding) < first_half + 4);
            }
        }
        if (on_stick) {
            out += out.empty() ? kind.what : std::string(" and ") + kind.what;
        }
    }
    return out;
}

// The controller's button of an action's first controller slot as its picture; a dash when none is
std::string pad_button_of(int action, PadFamily family) {
    for (int slot = BINDING_PAD_SLOT; slot < BINDING_SLOTS; slot++) {
        const std::optional<PadButton> button = pad_button_of_binding(port_controls()->bindings[action][slot]);
        if (button) {
            return pad_glyph_rml(family, *button);
        }
    }
    return "-";
}

// What the sticks or the keys do, with the choices on the page (the play actions' bindings, port/include/port/
// play_controls.h)
std::string controls_preview(const SetupFlow &flow, PadFamily family) {
    std::string out = "<preview class=\"legend\">";
    if (flow.device() == SetupDevice::pad) {
        const std::string left = stick_does(STICK_HALF_LEFT_UP);
        const std::string right = stick_does(STICK_HALF_RIGHT_UP);
        if (!left.empty()) {
            line(out, pad_glyph_rml(family, PadButton::left_stick), left.c_str());
        }
        if (!right.empty()) {
            line(out, pad_glyph_rml(family, PadButton::right_stick), right.c_str());
        }
        line(out, pad_button_of(ACTION_INTERACT, family), "Interact and Confirm");
    } else {
        line(out,
             keys_of({ACTION_WALK_FORWARD, ACTION_TURN_LEFT, ACTION_STRAFE_LEFT, ACTION_WALK_BACK, ACTION_TURN_RIGHT,
                      ACTION_STRAFE_RIGHT}),
             "Move");
        line(out,
             port_controls()->mouse_look != 0
                 ? key_glyph_rml("Mouse")
                 : keys_of({ACTION_LOOK_UP, ACTION_TURN_LEFT, ACTION_LOOK_DOWN, ACTION_TURN_RIGHT}),
             "Look and Turn");
        line(out, keys_of({ACTION_INTERACT}), "Interact and Confirm");
    }
    out += caption("Change the preset or any key and button in F1 > Key Bindings.");
    return out + "</preview>";
}

// Each page's choices, as they are now
std::string summary(const SetupFlow &flow) {
    std::string out = "<preview class=\"summary\">";
    const std::span<const SetupPage> pages = setup_pages();
    const SetupRows &rows = flow.rows();
    for (int page = 1; page + 1 < int(pages.size()); page++) {
        std::string lines;
        for (int row = 0; row < rows.row_count(page); row++) {
            const RowKind kind = rows.shape(page, row).kind;
            if (kind == RowKind::action || kind == RowKind::heading) {
                continue;
            }
            lines += "<line><label>";
            rml_escaped(lines, rows.row(page, row).label);
            lines += "</label><value>";
            rml_escaped(lines, rows.value_text(page, row));
            lines += "</value></line>";
        }
        if (lines.empty()) {
            continue;
        }
        out += "<h3>";
        rml_escaped(out, pages[size_t(page)].title);
        out += "</h3>" + lines;
    }
    return out + "</preview>";
}

std::string preview(const SetupFlow &flow, PadFamily family) {
    switch (setup_pages()[size_t(flow.page())].preview) {
    case PreviewKind::controls:
        return controls_preview(flow, family);
    case PreviewKind::screen:
        return screen_preview();
    case PreviewKind::summary:
        return summary(flow);
    case PreviewKind::none:
        break;
    }
    return {};
}

} // namespace

std::string setup_steps_rml(const SetupFlow &flow) {
    std::string out;
    const std::span<const SetupPage> pages = setup_pages();
    for (int page = 0; page < int(pages.size()); page++) {
        out += "<tab data-page=\"" + std::to_string(page) + "\" class=\"step";
        out += page == flow.page() ? " selected" : "";
        out += page <= flow.pages_reached() ? " reached" : "";
        out += "\">";
        rml_escaped(out, pages[size_t(page)].title);
        out += "</tab>";
    }
    return out;
}

std::string setup_heading_rml(const SetupFlow &flow) {
    const SetupPage &page = setup_pages()[size_t(flow.page())];
    std::string out;
    rml_escaped(out, page.title);
    out += "<intro>";
    rml_escaped(out, page.intro);
    return out + "</intro>";
}

std::string setup_rows_rml(const SetupFlow &flow) { return rows_rml(flow.rows(), flow.model()); }

std::string setup_help_rml(const SetupFlow &flow, PadFamily family) {
    return preview(flow, family) + help_rml(flow.rows(), flow.model());
}

} // namespace ui
