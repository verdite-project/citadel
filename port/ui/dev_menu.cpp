// The F1 developer menu's shell (port/include/port/dev_menu.h, docs/DEV_MENU.md): Dear ImGui (third_party/imgui) with
// its SDL3 platform backend and its SDL_Renderer backend, drawn into the window's renderer over the game's picture.
// The tabs are dev_menu_tabs.cpp's; this file opens and closes the menu, gives it the input, holds the game while it
// is paused, and draws the window around the tabs: the tab bar, the help line and the footer. Modelled on Zeptar's
// F1 menu (its port/ui/menu.cpp): the same looks, keys and layout.
//
// F1, or a controller's L3 + R3, opens and closes it; Escape, Start, or B with nothing open in the menu close it.
// While it is open the game sees no input and the mouse, the keyboard and the controller move through it (Dear
// ImGui's navigation: arrows / d-pad, Enter / A, Escape / B; Ctrl+Tab or L1 / R1 change tabs). The Pause key pauses
// and resumes the game, the menu open or not.
//
// Game's thread only, at the vblank, in the host's float mode.
#include <SDL3/SDL.h>

#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"
#include "imgui.h"
#include "imgui_internal.h" // (the context's windowing keys)

#include "dev_menu_tabs.h"

#include <port/dev_menu.h>

extern "C" {
#include <port/platform.h>
#include <port/png.h>
}

namespace dev_menu {

const ImVec4 colour_title(0.95f, 0.8f, 0.45f, 1.0f);
const ImVec4 colour_dim(0.62f, 0.62f, 0.62f, 1.0f);
const ImVec4 colour_good(0.55f, 0.85f, 0.55f, 1.0f);
const ImVec4 colour_bad(0.95f, 0.45f, 0.4f, 1.0f);

namespace {

// ---- State ------------------------------------------------------------------------------------------------------
SDL_Window *window;
SDL_Renderer *renderer;
bool ready;
bool is_open;
bool drew;                 // the last dev_menu_draw drew the menu (ImGui's draw data is its)
Session session = {false, true, 0, false, {0, 0, nullptr, 0, {}, 0}, {}, 0, 0};
int tab_now;               // the tab shown
int tab_request = -1;      // a tab to select at the next frame (L1 / R1, Ctrl+Tab)
bool focus_request;        // the window takes the keyboard and controller focus at the next frame
bool popup_was_open;       // a combo was open at the last frame (its Escape / B closes it, not the menu)
uint16_t held_at_close;    // the pad's buttons held as the menu closed: the game sees them once let go
bool cursor_was_shown, relative_was_on; // the mouse as it was before the menu opened
float style_scale;         // the scale the style was made with
const char *help_text;     // the help line: the widget hovered or focused this frame
const char *help_shown;    // the line shown (last frame's)
char status[256];          // report()'s line
bool status_good;
Uint64 status_until_ns;
Uint64 last_draw_ns;

const float LABEL_EMS = 11.0f; // the label column's width, in font heights

// ---- --dev-menu-shot ------------------------------------------------------------------------------------------------
struct Shot {
    int tab;
    uint64_t vblank;
};
const int MAX_SHOTS = 16;
const int SHOT_SETTLE = 4; // pictures drawn before it is written (the window's size settles in two)
Shot shots[MAX_SHOTS];
int shot_count, shot_next;
int shot_draws = -1; // pictures drawn since shots[shot_next] opened the menu; -1: none open

int tab_index(const char *name) {
    for (int i = 0; i < tab_count; i++) {
        if (SDL_strcasecmp(tabs[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

// ---- Looks ------------------------------------------------------------------------------------------------------
void load_font() {
    ImGuiIO &io = ImGui::GetIO();
    static const char *const candidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    };
    for (const char *path : candidates) {
        if (FILE *file = std::fopen(path, "rb")) {
            std::fclose(file);
            if (io.Fonts->AddFontFromFileTTF(path, 18.0f) != nullptr) {
                return;
            }
        }
    }
    io.Fonts->AddFontDefault();
}

// the display's scaling (150% is 1.5)
float wanted_scale() {
    float display = SDL_GetWindowDisplayScale(window);
    return display > 0.5f ? display : 1.0f;
}

void apply_style(float scale) {
    ImGuiStyle &style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsDark();
    style.WindowRounding = 6.0f;
    style.FrameRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
    style.WindowBorderSize = 1.0f;
    style.DisabledAlpha = 0.4f;
    style.Colors[ImGuiCol_WindowBg].w = 0.94f;
    style.ScaleAllSizes(scale);
    style.FontScaleMain = scale;
    style_scale = scale;
}

// ---- Opening and closing ------------------------------------------------------------------------------------------
void set_open(bool want) {
    if (want == is_open) {
        return;
    }
    is_open = want;
    ImGuiIO &io = ImGui::GetIO();
    if (is_open) {
        io.ClearInputKeys();
        io.ClearInputMouse();
        focus_request = true;
        cursor_was_shown = SDL_CursorVisible();
        relative_was_on = SDL_GetWindowRelativeMouseMode(window);
        if (!SDL_SetWindowRelativeMouseMode(window, false) || !SDL_ShowCursor()) {
            port_log("dev menu: %s", SDL_GetError());
        }
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        port_log("dev menu: open (vblank %llu)", (unsigned long long)port_vblank_count());
        return;
    }
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    if (!SDL_SetCursor(SDL_GetDefaultCursor()) || (!cursor_was_shown && !SDL_HideCursor()) ||
        !SDL_SetWindowRelativeMouseMode(window, relative_was_on)) {
        port_log("dev menu: %s", SDL_GetError());
    }
    port_log("dev menu: closed (vblank %llu)", (unsigned long long)port_vblank_count());
}

void set_paused(bool want) {
    if (want == session.paused) {
        return;
    }
    session.paused = want;
    session.step_vblanks = 0;
    port_log("dev menu: game %s (vblank %llu)", want ? "paused" : "resumed", (unsigned long long)port_vblank_count());
}

bool is_input_event(Uint32 type) {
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

// L3 pressed with R3 held, or R3 with L3
bool is_sticks_chord(const SDL_Event &e) {
    if (e.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        return false;
    }
    SDL_GamepadButton other;
    if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
        other = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
        other = SDL_GAMEPAD_BUTTON_LEFT_STICK;
    } else {
        return false;
    }
    SDL_Gamepad *pad = SDL_GetGamepadFromID(e.gbutton.which);
    return pad != nullptr && SDL_GetGamepadButton(pad, other);
}

// ---- The window -------------------------------------------------------------------------------------------------
// Escape, B or Start: closed; L1 / R1, Ctrl+Tab: another tab. False: the menu closed.
bool take_menu_keys() {
    if (!popup_was_open && !ImGui::IsAnyItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        set_open(false);
        return false;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false)) {
        set_open(false);
        return false;
    }
    if (popup_was_open) {
        return true;
    }
    const ImGuiIO &io = ImGui::GetIO();
    int step = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) {
        step = -1;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) {
        step = 1;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
        step = io.KeyShift ? -1 : 1;
    }
    if (step != 0) {
        tab_request = (tab_now + step + tab_count) % tab_count;
    }
    return true;
}

void draw_tabs(float footer_height) {
    if (!ImGui::BeginTabBar("tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        return;
    }
    static int tab_last = -1;
    for (int i = 0; i < tab_count; i++) {
        ImGuiTabItemFlags flags = tab_request == i ? ImGuiTabItemFlags_SetSelected : 0;
        if (!ImGui::BeginTabItem(tabs[i].name, nullptr, flags)) {
            continue;
        }
        // a tab opened or changed to: the keyboard's and controller's focus on its first row
        bool tab_changed = tab_last != i || focus_request;
        tab_last = i;
        tab_now = i;
        if (tab_changed) {
            help_shown = nullptr; // (not the last tab's help)
        }
        if (ImGui::BeginChild("rows", ImVec2(0.0f, -footer_height), ImGuiChildFlags_NavFlattened)) {
            // (on the window navigation runs in: the rows' child is flattened into the menu's window; asked there,
            // the first row submitted after this is the one chosen)
            ImGuiWindow *nav_window = ImGui::GetCurrentWindow()->RootWindowForNav;
            if (tab_changed && nav_window == ImGui::GetCurrentContext()->NavWindow) {
                ImGui::NavInitWindow(nav_window, true);
            }
            tabs[i].draw(session);
        }
        ImGui::EndChild();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

// the help of the widget under the mouse or the focus, then report()'s line or the keys
void draw_footer() {
    const float em = ImGui::GetFontSize();
    ImGui::Separator();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(colour_dim, "%s", help_shown != nullptr ? help_shown : "");
    ImGui::PopTextWrapPos();
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - em * 1.6f);
    if (status[0] != 0 && SDL_GetTicksNS() < status_until_ns) {
        ImGui::TextColored(status_good ? colour_good : colour_bad, "%s", status);
    } else {
        ImGui::TextColored(colour_dim, "F1 / Esc / Start: close    L1 / R1, Ctrl+Tab: tabs    Pause: pause the game");
    }
}

void draw_menu() {
    if (!take_menu_keys()) {
        return;
    }
    const ImGuiIO &io = ImGui::GetIO();
    const float em = ImGui::GetFontSize();
    // first at the left, as large as fits; then where it is moved and sized (the game shows beside it)
    ImVec2 size(em * 38.0f, em * 32.0f);
    size.x = size.x < io.DisplaySize.x - em ? size.x : io.DisplaySize.x - em;
    size.y = size.y < io.DisplaySize.y - em ? size.y : io.DisplaySize.y - em;
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(em * 0.5f, em * 0.5f), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(em * 24.0f, em * 16.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (focus_request) {
        ImGui::SetNextWindowFocus();
    }
    bool keep = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Citadel  -  Developer Menu (F1)", &keep, flags)) {
        draw_tabs(em * 3.6f);
        draw_footer();
    }
    tab_request = -1;
    focus_request = false;
    popup_was_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    ImGui::End();
    if (!keep) {
        set_open(false);
    }
}

// a line of text in a dark box at a corner of the window: right, or left
void draw_badge(const char *text, bool right, ImU32 colour) {
    ImDrawList *draw = ImGui::GetForegroundDrawList();
    ImFont *font = ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const float x = right ? ImGui::GetIO().DisplaySize.x - extent.x - size * 0.6f : size * 0.6f;
    const ImVec2 at(x, size * 0.4f);
    draw->AddRectFilled(ImVec2(at.x - size * 0.3f, at.y - size * 0.1f),
                        ImVec2(at.x + extent.x + size * 0.3f, at.y + extent.y + size * 0.1f), IM_COL32(0, 0, 0, 150),
                        size * 0.2f);
    draw->AddText(font, size, at, colour, text);
}

void draw_fps_counter() {
    const FrameTimes times = frame_times(session, 30);
    char text[64];
    std::snprintf(text, sizeof text, "%.0f fps  %.2f ms", times.mean_ms > 0.0f ? 1000.0f / times.mean_ms : 0.0f,
                  times.mean_ms);
    draw_badge(text, true, IM_COL32(255, 235, 170, 255));
}

// the paused game's badge, at the left with the menu closed (the menu sits there when open)
void draw_pause_badge() {
    if (session.paused && !is_open) {
        draw_badge("Paused  (Pause: resume, F1: menu)", false, IM_COL32(255, 200, 120, 255));
    }
}

void set_open(bool want);

// the shot due opens the menu on its tab
void shot_begin() {
    if (shot_draws >= 0 || shot_next >= shot_count || port_vblank_count() < shots[shot_next].vblank) {
        return;
    }
    tab_request = shots[shot_next].tab;
    set_open(true);
    shot_draws = 0;
}

// the window's picture as drawn so far, as dev_TAB_VBLANK.png
void shot_write() {
    char path[96];
    std::snprintf(path, sizeof path, "dev_%s_%06llu.png", tabs[shots[shot_next].tab].name,
                  (unsigned long long)shots[shot_next].vblank);
    SDL_Surface *read = SDL_RenderReadPixels(renderer, nullptr);
    SDL_Surface *rgba = read != nullptr ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (rgba == nullptr) {
        port_log("dev menu: %s not written: %s", path, SDL_GetError());
        SDL_DestroySurface(read);
        return;
    }
    std::vector<uint32_t> pixels((size_t)rgba->w * (size_t)rgba->h);
    for (int y = 0; y < rgba->h; y++) {
        std::memcpy(&pixels[(size_t)y * (size_t)rgba->w], static_cast<const uint8_t *>(rgba->pixels) + (size_t)y * (size_t)rgba->pitch,
                    (size_t)rgba->w * 4);
    }
    if (port_png_write(path, pixels.data(), (uint32_t)rgba->w, (uint32_t)rgba->h)) {
        port_log("dev menu: %dx%d, %s", rgba->w, rgba->h, path);
    } else {
        port_log("dev menu: %s not written", path);
    }
    SDL_DestroySurface(rgba);
    SDL_DestroySurface(read);
}

// after a picture with the menu: the shot written once it settled, the menu closed unless the next one is due
void shot_end() {
    if (shot_draws < 0 || ++shot_draws < SHOT_SETTLE) {
        return;
    }
    shot_write();
    shot_draws = -1;
    shot_next++;
    if (shot_next >= shot_count || shots[shot_next].vblank > port_vblank_count()) {
        set_open(false);
    }
}

void time_picture() {
    const Uint64 now = SDL_GetTicksNS();
    if (last_draw_ns != 0) {
        session.frame_ms[session.frame_next] = (float)((double)(now - last_draw_ns) / 1e6);
        session.frame_next = (session.frame_next + 1) % Session::FRAME_RING;
        session.frame_count++;
    }
    last_draw_ns = now;
}

} // namespace

// ---- What the tabs use (dev_menu_tabs.h) ----------------------------------------------------------------------------
void heading(const char *title) {
    ImGui::PushStyleColor(ImGuiCol_Text, colour_title);
    ImGui::SeparatorText(title);
    ImGui::PopStyleColor();
}

void row_label(const char *label) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(ImGui::GetFontSize() * LABEL_EMS);
}

void help(const char *text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || ImGui::IsItemFocused()) {
        help_text = text;
    }
}

void report(bool good, const char *format, ...) {
    va_list args;
    va_start(args, format);
    std::vsnprintf(status, sizeof status, format, args);
    va_end(args);
    status_good = good;
    status_until_ns = SDL_GetTicksNS() + 4000000000ull;
    port_log("dev menu: %s", status);
}

FrameTimes frame_times(const Session &s, int count) {
    FrameTimes times = {0, 0.0f, 0.0f};
    int available = s.frame_count < Session::FRAME_RING ? s.frame_count : Session::FRAME_RING;
    times.count = count < available ? count : available;
    float sum = 0.0f;
    for (int i = 0; i < times.count; i++) {
        float ms = s.frame_ms[(s.frame_next - 1 - i + Session::FRAME_RING) % Session::FRAME_RING];
        sum += ms;
        times.worst_ms = ms > times.worst_ms ? ms : times.worst_ms;
    }
    times.mean_ms = times.count > 0 ? sum / (float)times.count : 0.0f;
    return times;
}

} // namespace dev_menu

// ---- The window's side (port/include/port/dev_menu.h) -----------------------------------------------------------------
using namespace dev_menu;

extern "C" int dev_menu_add_shots(const char *spec) {
    char text[512];
    std::snprintf(text, sizeof text, "%s", spec);
    for (char *item = std::strtok(text, ","); item != nullptr; item = std::strtok(nullptr, ",")) {
        char *at = std::strchr(item, '@');
        if (at == nullptr || shot_count == MAX_SHOTS) {
            return 0;
        }
        *at = 0;
        char *end;
        unsigned long long vblank = std::strtoull(at + 1, &end, 10);
        int tab = tab_index(item);
        if (tab < 0 || end == at + 1 || *end != 0) {
            return 0;
        }
        shots[shot_count].tab = tab;
        shots[shot_count].vblank = vblank;
        shot_count++;
    }
    return 1;
}

extern "C" int dev_menu_init(void *sdl_window, void *sdl_renderer) {
    if (ready) {
        return 0;
    }
    window = static_cast<SDL_Window *>(sdl_window);
    renderer = static_cast<SDL_Renderer *>(sdl_renderer);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; // (nothing kept between runs)
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad |
                      ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::GetCurrentContext()->ConfigNavWindowingKeyNext = 0; // (Ctrl+Tab changes tabs: take_menu_keys)
    ImGui::GetCurrentContext()->ConfigNavWindowingKeyPrev = 0;
    ImGui::GetCurrentContext()->ConfigNavWindowingWithGamepad = false;
    load_font();
    apply_style(wanted_scale());
    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
        port_log("dev menu: Dear ImGui's SDL3 backend did not start");
        ImGui::DestroyContext();
        return -1;
    }
    if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
        port_log("dev menu: Dear ImGui's SDL_Renderer backend did not start");
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        return -1;
    }
    ready = true;
    return 0;
}

extern "C" void dev_menu_shutdown(void) {
    if (!ready) {
        return;
    }
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    ready = false;
    is_open = false;
}

extern "C" int dev_menu_event(const void *sdl_event) {
    const SDL_Event *e = static_cast<const SDL_Event *>(sdl_event);
    if (!ready) {
        return 0;
    }
    // (ImGui keeps its own list of controllers; the window opens the game's)
    if (e->type == SDL_EVENT_GAMEPAD_ADDED || e->type == SDL_EVENT_GAMEPAD_REMOVED) {
        ImGui_ImplSDL3_ProcessEvent(e);
        return 0;
    }
    const bool key = e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP;
    if (key && e->key.scancode == SDL_SCANCODE_F1) {
        if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
            set_open(!is_open);
        }
        return 1;
    }
    if (key && e->key.scancode == SDL_SCANCODE_PAUSE) {
        if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) {
            set_paused(!session.paused);
        }
        return 1;
    }
    if (is_sticks_chord(*e)) {
        set_open(!is_open);
        return 1;
    }
    if (!is_open) {
        return 0;
    }
    ImGui_ImplSDL3_ProcessEvent(e);
    return is_input_event(e->type) ? 1 : 0;
}

extern "C" uint16_t dev_menu_pad_filter(uint16_t held) {
    if (is_open) {
        held_at_close = held; // (what is still held as it closes)
        return 0;
    }
    held_at_close &= held; // (a button let go is the game's again)
    return (uint16_t)(held & ~held_at_close);
}

extern "C" int dev_menu_holds_input(void) {
    return is_open ? 1 : 0;
}

extern "C" int dev_menu_holds_game(void) {
    const bool held = session.paused || (is_open && session.pause_while_open);
    if (!held) {
        session.step_vblanks = 0;
        return 0;
    }
    if (session.step_vblanks > 0) {
        session.step_vblanks--;
        return 0;
    }
    return 1;
}

extern "C" void dev_menu_draw(const PortGsFrame *picture) {
    if (!ready) {
        return;
    }
    time_picture();
    session.picture = *picture;
    shot_begin();
    drew = false;
    if (!is_open && !session.show_fps && !session.paused) {
        return;
    }
    const float scale = wanted_scale();
    if (scale != style_scale) {
        apply_style(scale);
    }
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    help_text = nullptr;
    if (is_open) {
        draw_menu();
    }
    if (help_text != nullptr || !is_open) {
        help_shown = help_text;
    }
    if (session.show_fps) {
        draw_fps_counter();
    }
    draw_pause_badge();
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    drew = true;
    shot_end();
}

extern "C" void dev_menu_draw_again(void) {
    if (!ready) {
        return;
    }
    time_picture();
    if (drew && ImGui::GetDrawData() != nullptr) {
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    }
}
