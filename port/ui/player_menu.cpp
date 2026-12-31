// The player menu (player_menu.hpp): Holyland's player UI (its port/ui/player_ui.cpp) on Citadel's overlays. The
// rows and their moving about are Holyland's (settings_rows.hpp, menu_model.hpp); this file gives them the keys,
// the controller and the mouse, and writes the page.
#include "player_menu.hpp"

#include <SDL3/SDL.h>

#include <RmlUi/Core.h>

#include <cstdint>
#include <string>

#include "key_glyphs.hpp"
#include "menu_hint.hpp"
#include "menu_model.hpp"
#include "pad_glyphs.hpp"
#include "rows_rml.hpp"
#include "settings_rows.hpp"
#include "setup_model.hpp"
#include "setup_pages.hpp"
#include "setup_view.hpp"

extern "C" {
#include "port/controls.h"
#include "port/input.h"
#include "port/menu_sounds.h"
#include "port/platform.h"
#include "port/settings.h"
#include "port/version.h"
}

namespace ui {
namespace {

constexpr uint64_t PAD_DELAY_MS = 400;  // a held direction repeats after this
constexpr uint64_t PAD_REPEAT_MS = 110; // and then this often
constexpr int STICK_HALF = 16384;       // the left stick past half way is a direction

int key_input(SDL_Scancode key, SDL_Keymod modifiers) {
    switch (key) {
    case SDL_SCANCODE_UP:
    case SDL_SCANCODE_W:
        return int(MenuInput::up);
    case SDL_SCANCODE_DOWN:
    case SDL_SCANCODE_S:
        return int(MenuInput::down);
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_A:
        return int(MenuInput::left);
    case SDL_SCANCODE_RIGHT:
    case SDL_SCANCODE_D:
        return int(MenuInput::right);
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_SPACE:
        return int(MenuInput::confirm);
    case SDL_SCANCODE_ESCAPE:
    case SDL_SCANCODE_BACKSPACE:
        return int(MenuInput::back);
    case SDL_SCANCODE_E:
    case SDL_SCANCODE_PAGEDOWN:
        return int(MenuInput::next_tab);
    case SDL_SCANCODE_Q:
    case SDL_SCANCODE_PAGEUP:
        return int(MenuInput::previous_tab);
    case SDL_SCANCODE_TAB:
        return int((modifiers & SDL_KMOD_SHIFT) != 0 ? MenuInput::previous_tab : MenuInput::next_tab);
    case SDL_SCANCODE_DELETE:
        return int(MenuInput::clear);
    default:
        return -1;
    }
}

int pad_input(Uint8 button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return int(MenuInput::up);
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return int(MenuInput::down);
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return int(MenuInput::left);
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return int(MenuInput::right);
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return int(MenuInput::confirm);
    case SDL_GAMEPAD_BUTTON_EAST:
        return int(MenuInput::back);
    case SDL_GAMEPAD_BUTTON_WEST:
        return int(MenuInput::clear);
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return int(MenuInput::previous_tab);
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return int(MenuInput::next_tab);
    default:
        return -1;
    }
}

bool repeats(int input) {
    return input == int(MenuInput::up) || input == int(MenuInput::down) || input == int(MenuInput::left) ||
           input == int(MenuInput::right);
}

bool is_input(Uint32 type) {
    switch (type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return true;
    default:
        return false;
    }
}

// The number in the attribute of the element or its nearest parent that has it
bool find_attribute(Rml::Element *element, const char *name, int &out) {
    for (; element != nullptr; element = element->GetParentNode()) {
        if (Rml::Variant *value = element->GetAttribute(name)) {
            out = value->Get<int>();
            return true;
        }
    }
    return false;
}

// A window's point as the context's pixel (the context is the renderer's output: SDL's points times the density)
float pixel(const SDL_Event &event, float point) {
    SDL_Window *window = SDL_GetWindowFromEvent(&event);
    const float density = window != nullptr ? SDL_GetWindowPixelDensity(window) : 1.0f;
    return point * (density > 0.0f ? density : 1.0f);
}

} // namespace

struct PlayerMenu::State final : Rml::EventListener {
    Rml::Context *context = nullptr;
    Rml::ElementDocument *document = nullptr;
    SettingsRows rows;
    MenuModel model{rows};
    bool open = false;
    bool pad_used = false; // the prompts: the controller's, once it was used, else the keyboard's
    PadFamily pad_family = PadFamily::xbox; // the controller last used (or the first open): whose pictures show
    int pad_held = -1;     // a held direction (MenuInput), repeated; -1 none
    uint64_t pad_next_ms = 0;
    bool l3 = false, r3 = false;
    int stick_x = 0, stick_y = 0, stick = -1;
    std::string shown_tabs, shown_heading, shown_rows, shown_help, shown_prompts;
    // The list's scrolling: it follows the focus after a key or a button, not after the pointer (the wheel's place is
    // kept), and starts from the top on another section or setup page
    bool follow_focus = false;
    int shown_page = -1;
    Rml::ElementDocument *hint_document = nullptr; // the "how to open" hint (menu_hint.hpp)
    MenuHint hint;
    bool hint_visible = false;
    std::string shown_hint;
    // the first-start setup (setup_model.hpp), in this window in place of the settings while it shows
    SetupFlow setup{find_setting_row};
    bool in_setup = false;
    bool body_setup = false; // the document's body.setup, as last set

    void ProcessEvent(Rml::Event &event) override;
    void press(MenuInput input);
    void set_open(bool now);
    void open_by_player(bool now);
    MenuCue step(MenuInput input);
    void hold(int input);
    bool chord(const SDL_Event &event);
    void stick_moved(const SDL_Event &event);
    void write();
    void scroll_rows(int page, const MenuModel &shown);
    void update_hint();
    PadFamily first_pad_family(bool &connected) const;
    void use_pad(SDL_JoystickID id);
    std::string button(PadButton pad, const char *key) const;
    std::string prompts_rml() const;
    void part(const char *id, std::string &shown, std::string now);
    void start_setup(SetupStart start);
    void end_setup();
    void setup_pointer(Rml::Element *target);
    std::string setup_prompts_rml() const;
    const MenuModel &shown_model() const { return in_setup ? setup.model() : model; }
};

namespace {

// The setup shows at this start: not gone through yet (or STA_SETUP=1), in a run that keeps settings (a test run
// keeps none, and its pictures stay as they were)
bool setup_due_now() {
    if (port_settings_active() == 0 || port_input_scripted() != 0) {
        return false;
    }
    const char *forced = SDL_getenv("STA_SETUP");
    return setup_due(port_options.setup_version, forced != nullptr && SDL_strcmp(forced, "1") == 0);
}

// The game's menu sound for what an input did (port/include/port/menu_sounds.h)
void play(MenuCue cue) {
    switch (cue) {
    case MenuCue::move:
        port_menu_sound(PORT_MENU_SOUND_MOVE);
        break;
    case MenuCue::confirm:
        port_menu_sound(PORT_MENU_SOUND_CONFIRM);
        break;
    case MenuCue::back:
        port_menu_sound(PORT_MENU_SOUND_BACK);
        break;
    case MenuCue::refused:
        port_menu_sound(PORT_MENU_SOUND_REFUSED);
        break;
    case MenuCue::none:
        break;
    }
}

} // namespace

// An input into the model, the menu closed when it asks; the sound it calls for (none when it closed the menu, which
// makes its own)
MenuCue PlayerMenu::State::step(MenuInput input) {
    follow_focus = true;
    if (in_setup) {
        const SetupResult result = setup.press(input);
        const MenuCue cue = setup.take_cue();
        if (result == SetupResult::done) {
            end_setup();
        }
        return cue;
    }
    if (model.press(input) == MenuResult::close) {
        (void)model.take_cue();
        open_by_player(false);
        return MenuCue::none;
    }
    return model.take_cue();
}

// The player's input: with its sound (--debug-at's presses step, without)
void PlayerMenu::State::press(MenuInput input) { play(step(input)); }

// Opened or closed by the player (F1, L3 + R3, Start, Back at the top): with the sound (--debug-at's: set_open)
void PlayerMenu::State::open_by_player(bool now) {
    if (now == open) {
        return;
    }
    set_open(now);
    if (open == now) {
        port_menu_sound(now ? PORT_MENU_SOUND_OPEN : PORT_MENU_SOUND_CLOSE);
    }
}

// A controller was used: the prompts show its buttons, in its family's pictures
void PlayerMenu::State::use_pad(SDL_JoystickID id) {
    pad_used = true;
    pad_family = ui::pad_family(SDL_GetGamepadTypeForID(id));
    rows.set_pad_family(pad_family);
}

// A prompt's button: the controller's picture once it was used, else the key's (SDL's name: "Return"; "Up" the
// up and down arrows, "Left" the left and right), as Holyland's
std::string PlayerMenu::State::button(PadButton pad, const char *key) const {
    if (pad_used) {
        return pad_glyph_rml(pad_family, pad);
    }
    const std::string_view name = key;
    if (name == "Up") {
        return key_glyph_rml("Up") + key_glyph_rml("Down");
    }
    if (name == "Left") {
        return key_glyph_rml("Left") + key_glyph_rml("Right");
    }
    return key_glyph_rml(name);
}

// The keys along the bottom, for what has the focus: a list, a key binding, a slot waiting, or any other row
std::string PlayerMenu::State::prompts_rml() const {
    if (port_controls_listening(nullptr, nullptr) != 0) {
        return "<p>Press the key or button " + key_glyph_rml("F1") + " Stop " + key_glyph_rml("Delete") + " Empty</p>";
    }
    if (model.list_open()) {
        return "<p>" + button(PadButton::dpad_vertical, "Up") + " Highlight " + button(PadButton::south, "Return") +
               " Choose " + button(PadButton::east, "Escape") + " Close the list</p>";
    }
    std::string out = "<p>" + button(PadButton::dpad_vertical, "Up") + " Move ";
    if (model.row() >= 0 && rows.shape(model.tab(), model.row()).kind == RowKind::binding) {
        out += button(PadButton::south, "Return") + " Set " + button(PadButton::west, "Delete") + " Empty ";
    } else {
        out += button(PadButton::south, "Return") + " Choose ";
    }
    out += button(PadButton::east, "Escape") + " Back " + button(PadButton::left_shoulder, "Q") +
           button(PadButton::right_shoulder, "E") + " Section " + button(PadButton::start, "F1") + " Close</p>";
    return out;
}

void PlayerMenu::State::set_open(bool now) {
    if (now == open || document == nullptr) {
        return;
    }
    open = now;
    if (open) {
        save_rows_opened();
    }
    pad_held = -1;
    if (open) {
        hint.found(); // (the menu was found: the hint has done its job for this run)
        int count = 0;
        SDL_JoystickID *pads = pad_used ? nullptr : SDL_GetGamepads(&count);
        if (pads != nullptr && count > 0) {
            // (the slots' buttons before any is pressed: the first controller open's; a pressed one sets its own)
            pad_family = ui::pad_family(SDL_GetGamepadTypeForID(pads[0]));
            rows.set_pad_family(pad_family);
        }
        SDL_free(pads);
        model.open_at(model.tab());
        shown_page = -1; // (from the top)
        document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        document->PullToFront(); // (over the profiler)
    } else {
        document->Hide();
    }
}

void PlayerMenu::State::hold(int input) {
    pad_held = repeats(input) ? input : -1;
    pad_next_ms = SDL_GetTicks() + PAD_DELAY_MS;
}

// L3 + R3 together open and close the menu; true when the event was one of them and the menu takes it
bool PlayerMenu::State::chord(const SDL_Event &event) {
    if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.type != SDL_EVENT_GAMEPAD_BUTTON_UP) {
        return false;
    }
    const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    if (event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
        l3 = down;
    } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
        r3 = down;
    } else {
        return false;
    }
    if (down && l3 && r3) {
        use_pad(event.gbutton.which);
        if (!in_setup) {
            open_by_player(!open);
        }
        return true;
    }
    return open;
}

// The left stick past half way is a direction, pressed once and held
void PlayerMenu::State::stick_moved(const SDL_Event &event) {
    if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) {
        stick_x = event.gaxis.value;
    } else if (event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
        stick_y = event.gaxis.value;
    } else {
        return;
    }
    int now = -1;
    if (stick_y < -STICK_HALF) {
        now = int(MenuInput::up);
    } else if (stick_y > STICK_HALF) {
        now = int(MenuInput::down);
    } else if (stick_x < -STICK_HALF) {
        now = int(MenuInput::left);
    } else if (stick_x > STICK_HALF) {
        now = int(MenuInput::right);
    }
    if (now == stick) {
        return;
    }
    stick = now;
    if (now >= 0) {
        use_pad(event.gaxis.which);
        press(MenuInput(now));
    }
    hold(now);
}

void PlayerMenu::State::ProcessEvent(Rml::Event &event) {
    Rml::Element *target = event.GetTargetElement();
    int value = 0;
    if (event.GetId() == Rml::EventId::Mouseover) {
        if (find_attribute(target, "data-row", value)) {
            if (in_setup) {
                setup.point_at_row(value);
            } else {
                model.point_at_row(value);
            }
        }
        return;
    }
    // (on the press, not the click: a page written again between press and release would lose the click)
    if (event.GetId() != Rml::EventId::Mousedown || event.GetParameter<int>("button", 0) != 0) {
        return;
    }
    pad_used = false;
    if (in_setup) {
        setup_pointer(target);
        return;
    }
    int row = 0;
    if (find_attribute(target, "data-tab", value)) {
        model.click_tab(value);
    } else if (find_attribute(target, "data-choice", value)) {
        model.click_choice(value);
    } else if (find_attribute(target, "data-slot", value) && find_attribute(target, "data-row", row)) {
        model.click_slot(row, value);
    } else if (find_attribute(target, "data-step", value) && find_attribute(target, "data-row", row)) {
        model.click_step(row, value);
    } else if (find_attribute(target, "data-row", value)) {
        model.click_row(value);
    } else {
        model.click_row(-1); // outside the rows: closes an open list
    }
    play(model.take_cue());
}

// One part of the page written again, if it changed
void PlayerMenu::State::part(const char *id, std::string &shown, std::string now) {
    if (now == shown) {
        return;
    }
    if (Rml::Element *element = document->GetElementById(id)) {
        element->SetInnerRML(now);
    }
    shown = std::move(now);
}

// The rows scrolled to what has the focus, once they are written. The new rows are laid out first: before that they
// have no place or size, and scrolling to one goes to the top
void PlayerMenu::State::scroll_rows(int page, const MenuModel &shown) {
    const bool turned = page != shown_page;
    shown_page = page;
    const bool follow = follow_focus || turned;
    follow_focus = false;
    if (!follow) {
        return;
    }
    document->UpdateDocument();
    if (Rml::Element *list = document->GetElementById("rows"); list != nullptr && turned) {
        list->SetScrollTop(0.0f);
    }
    if (shown.row() < 0) {
        return;
    }
    Rml::Element *element = shown.list_open()
                                ? document->QuerySelector("#rows choice.highlighted")
                                : document->GetElementById("row-" + std::to_string(shown.row()));
    if (element != nullptr) {
        element->ScrollIntoView(
            Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest));
    }
}

void PlayerMenu::State::write() {
    if (body_setup != in_setup) {
        document->SetClass("setup", in_setup); // (the document is the body: menu.rcss's body.setup)
        body_setup = in_setup;
    }
    if (in_setup) {
        part("tabs", shown_tabs, setup_steps_rml(setup));
        part("heading", shown_heading, setup_heading_rml(setup));
        part("rows", shown_rows, setup_rows_rml(setup));
        part("help", shown_help, setup_help_rml(setup, pad_family));
        part("prompts", shown_prompts, setup_prompts_rml());
        // (past the sections' numbers: a setup page and a section are never the same page)
        scroll_rows(rows.tab_count() + setup.page(), setup.model());
        return;
    }
    std::string tabs;
    for (int t = 0; t < rows.tab_count(); t++) {
        tabs += "<tab data-tab=\"" + std::to_string(t) + "\"" + (t == model.tab() ? " class=\"selected\">" : ">");
        rml_escaped(tabs, rows.tab(t).name);
        tabs += "</tab>";
    }
    part("tabs", shown_tabs, tabs);
    std::string heading;
    rml_escaped(heading, rows.tab(model.tab()).name);
    part("heading", shown_heading, heading);
    part("rows", shown_rows, rows_rml(rows, model));
    part("help", shown_help, help_rml(rows, model));
    part("prompts", shown_prompts, prompts_rml());
    scroll_rows(model.tab(), model);
}

// The setup, from its first page; again: from the menu (Cancel puts back what was there)
void PlayerMenu::State::start_setup(SetupStart start) {
    bool connected = false;
    (void)first_pad_family(connected);
    setup.open(start, port_settings_found() != 0, connected ? SetupDevice::pad : SetupDevice::keyboard);
    port_log("ui: setup opens (%s)", start == SetupStart::first ? "the first start" : "from the menu");
    in_setup = true;
    hint.found(); // (the setup's last page names the keys)
    set_open(true);
}

// The setup gone through (or skipped, or cancelled): not shown again until its version is raised
void PlayerMenu::State::end_setup() {
    port_log("ui: setup done: settings.json's setup_version %d", SETUP_VERSION);
    in_setup = false;
    port_options.setup_version = SETUP_VERSION;
    model.open_at(0);
    set_open(false);
}

// A press of the pointer on the setup's page: a step in the sidebar, a list's choice, an arrow, a row
void PlayerMenu::State::setup_pointer(Rml::Element *target) {
    int value = 0, row = 0;
    if (find_attribute(target, "data-page", value)) {
        setup.click_page(value);
    } else if (find_attribute(target, "data-choice", value)) {
        setup.click_choice(value);
    } else if (find_attribute(target, "data-step", value) && find_attribute(target, "data-row", row)) {
        setup.click_step(row, value);
    } else if (setup.click_row(find_attribute(target, "data-row", value) ? value : -1) == SetupResult::done) {
        play(setup.take_cue());
        end_setup();
        return;
    }
    play(setup.take_cue());
}

// The setup's keys: moving, changing, going on and back a page
std::string PlayerMenu::State::setup_prompts_rml() const {
    const std::string move = button(PadButton::dpad_vertical, "Up") + " Move ";
    const std::string choose = button(PadButton::south, "Return");
    const std::string back = button(PadButton::east, "Escape");
    if (setup.model().list_open()) {
        return "<p>" + button(PadButton::dpad_vertical, "Up") + " Highlight " + choose + " Choose " + back +
               " Close the list</p>";
    }
    if (setup.page() == 0) {
        return "<p>" + move + choose + " Choose" + (setup.again() ? " " + back + " Cancel" : std::string()) + "</p>";
    }
    const bool last = setup.page() + 1 == int(setup_pages().size());
    std::string out = "<p>" + move + choose + (last ? " Finish " : " Choose ");
    if (!last) {
        out += button(PadButton::start, "E") + " Next ";
    }
    return out + back + " Back</p>";
}

PlayerMenu::PlayerMenu() : state_(std::make_unique<State>()) {}

PlayerMenu::~PlayerMenu() = default;

// The first controller open's family, and whether there is one
PadFamily PlayerMenu::State::first_pad_family(bool &connected) const {
    int count = 0;
    SDL_JoystickID *pads = SDL_GetGamepads(&count);
    connected = pads != nullptr && count > 0;
    const PadFamily family = connected ? ui::pad_family(SDL_GetGamepadTypeForID(pads[0])) : PadFamily::xbox;
    SDL_free(pads);
    return family;
}

// The hint shown or hidden, and written again when its keys changed
void PlayerMenu::State::update_hint() {
    if (hint_document == nullptr) {
        return;
    }
    const uint64_t now_ms = SDL_GetTicks();
    if (hint.waiting()) {
        bool connected = false;
        const PadFamily family = first_pad_family(connected);
        hint.tick(port_vblank_count(), now_ms, connected, family);
        if (!hint.waiting() && setup_due_now()) {
            start_setup(SetupStart::first); // (in place of the hint: the setup's last page names the keys)
        }
    }
    const bool show = hint.shown(now_ms);
    if (show) {
        const std::string now = hint.rml();
        if (now != shown_hint) {
            if (Rml::Element *element = hint_document->GetElementById("hint")) {
                element->SetInnerRML(now);
            }
            shown_hint = now;
        }
    }
    if (show != hint_visible) {
        hint_visible = show;
        if (show) {
            hint_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            hint_document->Hide();
        }
    }
}

bool PlayerMenu::load(Rml::Context &context) {
    State &s = *state_;
    s.context = &context;
    s.hint_document = context.LoadDocument("hint.rml");
    if (s.hint_document != nullptr) {
        s.hint_document->Hide();
    }
    if (port_input_scripted() != 0) {
        s.hint.disable(); // (test runs' pictures stay as they were)
    }
    s.document = context.LoadDocument("menu.rml");
    if (s.document == nullptr) {
        return false;
    }
    s.document->AddEventListener(Rml::EventId::Mouseover, &s);
    s.document->AddEventListener(Rml::EventId::Mousedown, &s);
    if (Rml::Element *version = s.document->GetElementById("version")) {
        std::string text = "Citadel ";
        rml_escaped(text, port_version[0] != 0 ? port_version : port_build_rev);
        version->SetInnerRML(text);
    }
    s.document->Hide();
    // the first-start setup's tables against the menu's rows (setup_pages.hpp)
    const std::string problems = setup_problems(find_setting_row);
    if (!problems.empty()) {
        port_log("ui: setup: %s", problems.c_str());
    }
    return true;
}

bool PlayerMenu::event(const SDL_Event &event) {
    State &s = *state_;
    if (s.document == nullptr) {
        return false;
    }
    // (the hint follows the input in use, and shows again for a controller connected)
    if (event.type == SDL_EVENT_KEY_DOWN) {
        s.hint.used(false, s.pad_family);
    } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        s.hint.used(true, ui::pad_family(SDL_GetGamepadTypeForID(event.gbutton.which)));
    } else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        s.hint.pad_connected(SDL_GetTicks(), ui::pad_family(SDL_GetGamepadTypeForID(event.gdevice.which)));
    }
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_F1 &&
        (event.key.mod & SDL_KMOD_SHIFT) == 0) {
        if (!event.key.repeat && !s.in_setup) { // (the setup closes from its own pages only)
            s.pad_used = false;
            s.open_by_player(!s.open);
        }
        return true;
    }
    if (s.chord(event)) {
        return true;
    }
    if (!s.open) {
        return false;
    }
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN: {
        if (event.key.scancode == SDL_SCANCODE_F11) {
            return false; // (full screen: the window's key, the menu open or not)
        }
        const int input = key_input(event.key.scancode, event.key.mod);
        if (input >= 0 && (!event.key.repeat || repeats(input))) {
            s.pad_used = false;
            s.press(MenuInput(input));
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        s.use_pad(event.gbutton.which);

        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
            if (s.in_setup) {
                s.press(MenuInput::next_tab); // (the setup's next page)
            } else {
                s.open_by_player(false);
            }
            break;
        }
        const int input = pad_input(event.gbutton.button);
        if (input >= 0) {
            s.press(MenuInput(input));
            s.hold(input);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (pad_input(event.gbutton.button) == s.pad_held) {
            s.pad_held = -1;
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        s.stick_moved(event);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        s.context->ProcessMouseMove(int(pixel(event, event.motion.x)), int(pixel(event, event.motion.y)), 0);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        s.context->ProcessMouseMove(int(pixel(event, event.button.x)), int(pixel(event, event.button.y)), 0);
        if (event.button.button == SDL_BUTTON_RIGHT) {
            s.press(MenuInput::back);
        } else if (event.button.button == SDL_BUTTON_LEFT) {
            s.context->ProcessMouseButtonDown(0, 0);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button == SDL_BUTTON_LEFT) {
            s.context->ProcessMouseButtonUp(0, 0);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        s.context->ProcessMouseWheel(Rml::Vector2f(0.0f, -event.wheel.y), 0);
        break;
    default:
        break;
    }
    return is_input(event.type);
}

void PlayerMenu::open(const char *tab_id) {
    State &s = *state_;
    if (tab_id != nullptr) {
        const int tab = s.rows.tab_of(tab_id);
        if (tab >= 0) {
            s.model.click_tab(tab);
        }
    }
    s.set_open(true);
}

void PlayerMenu::close() { state_->set_open(false); }

bool PlayerMenu::press(std::string_view input) {
    static constexpr struct {
        std::string_view name;
        MenuInput input;
    } inputs[] = {{"up", MenuInput::up},
                  {"down", MenuInput::down},
                  {"left", MenuInput::left},
                  {"right", MenuInput::right},
                  {"confirm", MenuInput::confirm},
                  {"back", MenuInput::back},
                  {"next_tab", MenuInput::next_tab},
                  {"previous_tab", MenuInput::previous_tab}};
    // (and as if that controller, or the keyboard, were used last: whose buttons the prompts show)
    static constexpr struct {
        std::string_view name;
        PadFamily family;
    } pads[] = {{"pad-xbox", PadFamily::xbox},
                {"pad-playstation", PadFamily::playstation},
                {"pad-nintendo", PadFamily::nintendo}};
    State &s = *state_;
    for (const auto &pad : pads) {
        if (pad.name == input) {
            s.pad_used = true;
            s.pad_family = pad.family;
            s.rows.set_pad_family(pad.family);
            return true;
        }
    }
    if (input == "keyboard") {
        s.pad_used = false;
        return true;
    }
    for (const auto &named : inputs) {
        if (named.name == input && s.open) {
            (void)s.step(named.input); // (the test pictures' presses make no sound)
            return true;
        }
    }
    return false;
}

bool PlayerMenu::shown() const { return state_->open; }

bool PlayerMenu::in_setup() const { return state_->in_setup; }

void PlayerMenu::run_setup() { state_->start_setup(SetupStart::first); }

bool PlayerMenu::update_hint() {
    state_->update_hint();
    return state_->hint_visible;
}

void PlayerMenu::update() {
    State &s = *state_;
    if (!s.open) {
        return;
    }
    const uint64_t now = SDL_GetTicks();
    if (s.pad_held >= 0 && now >= s.pad_next_ms) {
        s.pad_next_ms = now + PAD_REPEAT_MS;
        s.press(MenuInput(s.pad_held));
    }
    if (!s.in_setup && take_setup_request()) {
        s.start_setup(SetupStart::again); // (Display's Run Setup Again, its press done)
    }
    if (s.in_setup) {
        s.setup.model().rows_changed();
    } else {
        s.model.rows_changed(); // (a row may have gone dim or come back: a setting changed elsewhere)
    }
    if (s.open) {
        s.write();
    }
}

} // namespace ui
