// The developer menu's tabs (dev_menu_tabs.h, docs/DEV_MENU.md). Each tab is a function drawing its sections; the
// tabs table at the end is the tab bar's order. They read the port through its own interfaces (platform.h, input.h,
// audio_out.h, window.h, log_ring.h) and change it only through them.
//
// Game's thread only, at the vblank.
#include <cfloat>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>

#include "imgui.h"

#include "dev_menu_tabs.h"

extern "C" {
#include <port/auto_scale.h>
#include <port/audio_out.h>
#include <port/ee_heap.h>
#include <port/game_speed.h>
#include <port/input.h>
#include <port/log_ring.h>
#include <port/pacing.h>
#include <port/platform.h>
#include <port/png.h>
#include <port/problem_report.h>
#include <port/settings.h>
#include <port/teleport.h>
#include <port/volume.h>
#include <port/window.h>
}

namespace dev_menu {

namespace {

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

float button_width() {
    return ImGui::GetFontSize() * 9.0f;
}

bool button(const char *label, const char *help_text) {
    bool pressed = ImGui::Button(label, ImVec2(button_width(), 0.0f));
    help(help_text);
    return pressed;
}

// one of a few choices as a row of radio buttons; true when it changed
struct Choice {
    int value;
    const char *label;
};
bool choose(const char *id, const Choice *choices, int count, int &value) {
    bool changed = false;
    ImGui::PushID(id);
    for (int i = 0; i < count; i++) {
        if (i != 0) {
            ImGui::SameLine();
        }
        if (ImGui::RadioButton(choices[i].label, value == choices[i].value)) {
            changed = value != choices[i].value;
            value = choices[i].value;
        }
    }
    ImGui::PopID();
    return changed;
}

// ---- Run: the game's time --------------------------------------------------------------------------------------------
void run_tab(Session &s) {
    heading("Game Time");
    row_label("Pause");
    ImGui::Checkbox("##paused", &s.paused);
    help("The game stands still: no vblank, no sound, no input. The Pause key does the same, the menu open or not.");
    ImGui::SameLine();
    if (s.paused) {
        ImGui::TextColored(colour_title, "Paused");
    } else if (s.pause_while_open) {
        ImGui::TextColored(colour_dim, "Held while this menu is open");
    } else {
        ImGui::TextColored(colour_dim, "Running");
    }

    row_label("Step");
    ImGui::BeginDisabled(!s.paused && !s.pause_while_open);
    if (button("1 vblank", "Lets the paused game run one vblank (a 60th of a second), then holds it again.")) {
        s.step_vblanks += 1;
    }
    ImGui::SameLine();
    if (button("1 tick (3)", "Lets 3 vblanks through: about one of the game's 20 Hz ticks.")) {
        s.step_vblanks += 3;
    }
    ImGui::SameLine();
    if (button("1 second", "Lets 60 vblanks through.")) {
        s.step_vblanks += 60;
    }
    ImGui::EndDisabled();

    row_label("Pause While Open");
    ImGui::Checkbox("##pause_while_open", &s.pause_while_open);
    help("The game stands still while this menu is open. Off: it runs on under the menu, without input.");

    row_label("Fast");
    bool fast = port_options.fast != 0;
    if (ImGui::Checkbox("##fast", &fast)) {
        port_options.fast = fast ? 1 : 0;
    }
    help("The game runs as fast as the PC can instead of 59.94 vblanks a second (--fast).");

    heading("Timing");
    const uint64_t vblank = port_vblank_count();
    const double ee_seconds = (double)port_ee_cycles() / (double)EE_BUS_HZ;
    row_label("Vblank");
    ImGui::Text("%" PRIu64, vblank);
    ImGui::SameLine();
    ImGui::TextColored(colour_dim, "  %.1f s of the game's time", ee_seconds);
    help("Vblanks since the start (59.94 a second): --frames, --press and --event count in them.");

    const FrameTimes times = frame_times(s, Session::FRAME_RING);
    row_label("Pictures");
    ImGui::Text("%.1f a second", times.mean_ms > 0.0f ? 1000.0f / times.mean_ms : 0.0f);
    ImGui::SameLine();
    ImGui::TextColored(colour_dim, "  %.2f ms mean, %.2f ms worst", times.mean_ms, times.worst_ms);
    help("The window's pictures over the last 240: one a vblank while the game runs at full speed.");
    float ordered[Session::FRAME_RING];
    for (int i = 0; i < times.count; i++) {
        ordered[i] = s.frame_ms[(s.frame_next - times.count + i + Session::FRAME_RING) % Session::FRAME_RING];
    }
    char overlay[32];
    std::snprintf(overlay, sizeof overlay, "%.2f ms", times.mean_ms);
    ImGui::PlotLines("##frames", ordered, times.count, 0, overlay, 0.0f,
                     times.worst_ms > 1.0f ? times.worst_ms * 1.2f : 1.0f,
                     ImVec2(-FLT_MIN, ImGui::GetFontSize() * 3.0f));
    help("The time between pictures, oldest at the left. A spike is a picture that came late.");

    heading("Overlays");
    row_label("FPS Counter");
    ImGui::Checkbox("##show_fps", &s.show_fps);
    help("Pictures a second and the frame time in the window's top right corner, with the menu closed too.");

    heading("Report a Problem");
    row_label("Make a Report");
    if (ImGui::Button("Make a Report##report")) {
        port_report_start();
    }
    help("Saves a zip (the log, this PC's facts, the settings, the last picture, the saves) in the data folder's "
         "reports/, and opens GitHub's issue form, filled in, with that folder: drag the zip into the form. The "
         "names of your home folder, user and computer are taken out. The saves hold your character, and are "
         "posted with the issue.");
    const char *report_note = port_report_message();
    if (report_note[0] != '\0') {
        ImGui::TextWrapped("%s", report_note);
    }
}

// ---- Game: the player and the game's menus --------------------------------------------------------------------------
// the menu ids a map script may ask for (include/game/ui_types.h's MENU_*)
struct MenuId {
    int id;
    const char *name;
};
const MenuId menu_ids[] = {
    {10, "Save (a save point's)"}, {9, "Load"},           {19, "Pause menu"},       {20, "Status"},
    {21, "Items"},                 {22, "Equipment"},     {24, "Databook"},         {17, "Map sheet"},
    {31, "Merchant"},              {34, "Shop"},          {0x80, "Shop: heal"},     {0x81, "Shop: repair"},
    {13, "Options"},               {40, "Game over"},     {41, "Ending"},           {6, "Title"},
};

void game_tab(Session &) {
    const PortPlayerView player = port_dev_player_view();
    char label_buffer[32];

    heading("Player");
    if (!player.present) {
        ImGui::TextColored(colour_dim, "No player now (the title, a movie, a loading screen).");
    } else {
        row_label("Area");
        ImGui::Text("%u", (unsigned)player.area_id);
        help("The area the player stands in (player_area_id).");
        row_label("Position");
        ImGui::Text("%.0f  %.0f  %.0f", player.xyz[0], player.xyz[1], player.xyz[2]);
        help("The player's body's position, x y z, as --trace-player logs it.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy")) {
            char text[96];
            std::snprintf(text, sizeof text, "%.0f %.0f %.0f", player.xyz[0], player.xyz[1], player.xyz[2]);
            ImGui::SetClipboardText(text);
            report(true, "Copied %s", text);
        }
        help("Copies the position to the clipboard.");
        row_label("HP");
        ImGui::Text("%d", player.hp);
    }
    row_label("Trace Every");
    int every = (int)port_options.trace_player_every;
    ImGui::SetNextItemWidth(button_width() * 2.0f);
    if (ImGui::SliderInt("##trace_player", &every, 0, 600, every == 0 ? "Off" : "%d vblanks",
                         ImGuiSliderFlags_AlwaysClamp)) {
        port_options.trace_player_every = every;
    }
    help("Logs the player's position every N vblanks (--trace-player N); 0 is off. See the Log tab.");

    heading("Teleport");
    ImGui::TextColored(colour_dim, "Puts the player at a map's start, keeping the game's progress (a quick load).");
    static int map_index;
    row_label("Map");
    ImGui::SetNextItemWidth(button_width() * 2.0f);
    std::snprintf(label_buffer, sizeof label_buffer, "%d", port_teleport_map(map_index));
    if (ImGui::BeginCombo("##teleport_map", label_buffer)) {
        for (int i = 0; i < port_teleport_map_count(); i++) {
            std::snprintf(label_buffer, sizeof label_buffer, "%d", port_teleport_map(i));
            if (ImGui::Selectable(label_buffer, i == map_index)) {
                map_index = i;
            }
            if (i == map_index) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    help("The map files on the disc (--teleport MAP). Area id / 10 is the region.");
    ImGui::SameLine();
    if (button("Go", "Asks for it: taken once the player is in control (close this menu or let the game run).")) {
        const int map = port_teleport_map(map_index);
        report(port_teleport_request(map) != 0, "Teleport to map %d asked", map);
    }

    heading("Open a Game Menu");
    ImGui::TextColored(colour_dim, "As a map script asks for one (--event): the game refuses while it is busy.");
    static int chosen;
    row_label("Menu");
    ImGui::SetNextItemWidth(-FLT_MIN);
    char label[64];
    std::snprintf(label, sizeof label, "%s  (%d)", menu_ids[chosen].name, menu_ids[chosen].id);
    if (ImGui::BeginCombo("##menu_id", label)) {
        for (int i = 0; i < COUNT(menu_ids); i++) {
            std::snprintf(label, sizeof label, "%s  (%d)", menu_ids[i].name, menu_ids[i].id);
            if (ImGui::Selectable(label, i == chosen)) {
                chosen = i;
            }
            if (i == chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    help("The game's menu ids (include/game/ui_types.h, MENU_*).");
    row_label("");
    if (button("Request", "Asks for the menu now. It opens at the game's next update: close this menu or step.")) {
        int id = menu_ids[chosen].id;
        if (port_dev_event_request(id)) {
            report(true, "Menu %d requested", id);
        } else {
            report(false, "Menu %d refused: the game is busy", id);
        }
    }
}

// ---- Input: the pad ------------------------------------------------------------------------------------------------
struct ButtonName {
    uint16_t bit;
    const char *name;
};
const ButtonName pad_buttons[] = {
    {PAD_UP, "Up"},         {PAD_DOWN, "Down"},   {PAD_LEFT, "Left"},       {PAD_RIGHT, "Right"},
    {PAD_TRIANGLE, "Tri"},  {PAD_CIRCLE, "Circ"}, {PAD_CROSS, "Cross"},     {PAD_SQUARE, "Sq"},
    {PAD_L1, "L1"},         {PAD_R1, "R1"},       {PAD_L2, "L2"},           {PAD_R2, "R2"},
    {PAD_L3, "L3"},         {PAD_R3, "R3"},       {PAD_SELECT, "Select"},   {PAD_START, "Start"},
};

// a stick as a circle with its position
void draw_stick(const char *id, uint8_t x, uint8_t y) {
    const float side = ImGui::GetFontSize() * 3.2f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(side, side));
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const ImVec2 centre(at.x + side * 0.5f, at.y + side * 0.5f);
    const float radius = side * 0.45f;
    draw->AddCircle(centre, radius, ImGui::GetColorU32(colour_dim), 32, 1.5f);
    const ImVec2 dot(centre.x + ((float)x - 128.0f) / 128.0f * radius, centre.y + ((float)y - 128.0f) / 128.0f * radius);
    draw->AddCircleFilled(dot, side * 0.08f, ImGui::GetColorU32(colour_title));
}

void draw_pad(const char *id, const PortPadState &pad) {
    ImGui::PushID(id);
    for (int i = 0; i < COUNT(pad_buttons); i++) {
        const bool held = (pad.buttons & pad_buttons[i].bit) != 0;
        if (i % 4 != 0) {
            ImGui::SameLine();
        }
        ImGui::PushStyleColor(ImGuiCol_Button, held ? ImVec4(0.75f, 0.55f, 0.2f, 1.0f) : ImVec4(0.2f, 0.2f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_Button));
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true); // (looks, not controls)
        ImGui::Button(pad_buttons[i].name, ImVec2(ImGui::GetFontSize() * 4.0f, 0.0f));
        ImGui::PopItemFlag();
        ImGui::PopStyleColor(3);
    }
    draw_stick("left", pad.lx, pad.ly);
    ImGui::SameLine();
    draw_stick("right", pad.rx, pad.ry);
    ImGui::SameLine();
    ImGui::TextColored(colour_dim, "left %02X %02X\nright %02X %02X", pad.lx, pad.ly, pad.rx, pad.ry);
    ImGui::PopID();
}

void input_tab(Session &) {
    heading("The Keyboard and Controller Now");
    ImGui::TextColored(colour_dim, "What they hold, the menu open or not (keys also move through this menu).");
    draw_pad("devices", port_input_devices());

    heading("The Pad as the Game Last Read It");
    ImGui::TextColored(colour_dim, "With --press's buttons; nothing while this menu is open.");
    draw_pad("game", port_input_last());
}

// ---- Audio: the output's lines, at the player's volumes (port/include/port/volume.h) --------------------------------
const char *const line_names[AUDIO_LINES] = {"Music and Movies", "Sound Effects", "Area Music", "Menu Sounds"};
const char *const line_helps[AUDIO_LINES] = {
    "The streamed music and the movies' sound (port/audio/music_stream.c). The player menu's Sound > Music and Movies.",
    "The sound effects (port/audio/se_player.c). The player menu's Sound > Sound Effects.",
    "The areas' music (port/audio/bgm_player.c). The player menu's Sound > Area Music.",
    "The player menu's sounds (se_player_start_menu), heard while the menu holds the game. Its Sound > Menu Sounds.",
};

// a volume's slider and its Mute (to 0, and back to 100)
void volume_row(int volume, const char *help_text) {
    row_label("Volume");
    int percent = port_volumes.percent[volume];
    ImGui::SetNextItemWidth(button_width() * 2.0f);
    if (ImGui::SliderInt("##volume", &percent, 0, PORT_VOLUME_MOST, "%d%%", ImGuiSliderFlags_AlwaysClamp)) {
        port_volume_set(volume, percent);
    }
    help(help_text);
    ImGui::SameLine();
    if (ImGui::SmallButton(percent == 0 ? "Unmute" : "Mute")) {
        port_volume_set(volume, percent == 0 ? PORT_VOLUME_MOST : 0);
    }
}

void audio_tab(Session &) {
    heading("Output");
    if (!port_audio_out_is_open()) {
        ImGui::TextColored(colour_dim, "No sound output in this run.");
        return;
    }
    ImGui::TextColored(colour_dim, "48 kHz stereo. The volumes are the player menu's Sound section's: settings.json "
                                   "keeps them (not in a test run).");
    heading("Master");
    ImGui::PushID("master");
    volume_row(PORT_VOLUME_MASTER, "Over every line below, the menu's sounds and the movies too. The player menu's "
                                   "Sound > Master Volume.");
    row_label("Muted");
    bool muted = port_volumes.mute != 0;
    if (ImGui::Checkbox("##mute", &muted)) {
        port_volume_set_mute(muted);
    }
    help("The player menu's Sound > Mute: nothing heard, the volumes kept.");
    ImGui::PopID();
    for (int i = 0; i < AUDIO_LINES; i++) {
        const AudioLine line = (AudioLine)i;
        heading(line_names[i]);
        ImGui::PushID(i);
        volume_row(PORT_VOLUME_LINE(line), line_helps[i]);
        row_label("Queued");
        const double queued_ms = (double)port_audio_out_queued_frames(line) * 1000.0 / AUDIO_OUT_RATE_HZ;
        ImGui::Text("%.0f ms", queued_ms);
        help("The sound queued on the line and not played yet.");
        ImGui::PopID();
    }
}

// ---- Kernel: the EE threads and memory -------------------------------------------------------------------------------
void kernel_tab(Session &) {
    heading("EE Threads");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("threads", 6, flags)) {
        ImGui::TableSetupColumn("Id");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Priority");
        ImGui::TableSetupColumn("Waits For");
        ImGui::TableSetupColumn("Wakeups");
        ImGui::TableSetupColumn("Stack", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (int id = 1; id < PORT_KERNEL_THREAD_IDS; id++) {
            const PortThreadView t = port_kernel_thread_view(id);
            if (t.status == nullptr) {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", id);
            ImGui::TableNextColumn();
            ImGui::TextColored(std::strcmp(t.status, "running") == 0 ? colour_good : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                               "%s", t.status);
            ImGui::TableNextColumn();
            ImGui::Text("%d", t.priority);
            ImGui::TableNextColumn();
            if (t.wait_id != 0) {
                ImGui::Text("%s %d", t.wait, t.wait_id);
            } else {
                ImGui::TextUnformatted(t.wait);
            }
            ImGui::TableNextColumn();
            ImGui::Text("%d", t.wakeups);
            ImGui::TableNextColumn();
            ImGui::Text("%zu KB", t.stack_bytes / 1024);
        }
        ImGui::EndTable();
    }
    ImGui::TextColored(colour_dim, "The vblank comes while the threads wait or poll, so none may show as running.");

    heading("VU1");
    row_label("Programs");
    static const Choice vu1_modes[] = {
        {PORT_VU1_C, "C"}, {PORT_VU1_INTERP, "Interpreted"}, {PORT_VU1_CHECK, "Both, compared"}};
    int mode = port_options.vu1;
    if (choose("vu1", vu1_modes, COUNT(vu1_modes), mode)) {
        port_options.vu1 = mode;
    }
    help("--vu1 c|interp|check: VU1's programs in C (fast), interpreted, or both, each run compared (slow; "
         "differences go to the Log). Interpreted and compared draw no native meshes, so no pictures between.");
    if (port_options.vu1 == PORT_VU1_CHECK) {
        ImGui::SameLine();
        ImGui::TextColored(colour_dim, "  %llu runs, %llu differed", (unsigned long long)port_vu1_check_runs,
                           (unsigned long long)port_vu1_check_differ);
    }

    heading("EE Memory");
    row_label("Clock");
    ImGui::Text("%" PRIu64 " bus cycles", port_ee_cycles());
    help("The EE's bus clock (147.456 MHz) as the kernel counts it: it moves only at waits and polls.");
    row_label("Heap");
    const double largest_mb = (double)ee_heap_largest_free() / (1024.0 * 1024.0);
    const double heap_mb = (double)(EE_HEAP_END - EE_HEAP_START) / (1024.0 * 1024.0);
    ImGui::Text("%.2f MB largest free block, of %.2f MB", largest_mb, heap_mb);
    help("The game's C heap in game RAM (port/platform/ee_heap.c): its largest free run.");
}

// ---- Picture: the renderer and the window ----------------------------------------------------------------------------
const char *renderer_name() {
    if (port_options.compare_renderers) {
        return port_options.renderer == PORT_RENDERER_SCENE ? "Scene, compared with paraLLEl-GS"
                                                            : "Native, compared with paraLLEl-GS";
    }
    switch (port_options.renderer) {
    case PORT_RENDERER_NATIVE:
        return "Native (Vulkan 1.1 compute)";
    case PORT_RENDERER_SCENE:
        return "Scene (Vulkan 1.3 rasteriser)";
    case PORT_RENDERER_GS:
        return "paraLLEl-GS (the reference)";
    default:
        return "None";
    }
}

void write_screenshot() {
    const PortGsFrame *picture = port_window_picture(); // (read back from the GPU when it was shown from there)
    if (picture == nullptr) {
        report(false, "No picture yet");
        return;
    }
    char path[64];
    std::snprintf(path, sizeof path, "citadel_%06" PRIu64 ".png", port_vblank_count());
    if (port_png_write(path, picture->rgba, picture->width, picture->height)) {
        report(true, "Wrote %s (%ux%u)", path, picture->width, picture->height);
    } else {
        report(false, "Could not write %s", path);
    }
}

const Choice renderers[] = {{PORT_RENDERER_SCENE, "Scene"}, {PORT_RENDERER_NATIVE, "Native"},
                             {PORT_RENDERER_GS, "paraLLEl-GS"}};
const Choice scales[] = {{PORT_SCALE_AUTO, "automatic"}, {1, "1x"}, {2, "2x"}, {3, "3x"}, {4, "4x"}, {5, "5x"}, {6, "6x"}};
const Choice frame_rates[] = {{30, "30 (as the PS2)"}, {40, "40"}, {45, "45"}, {60, "60"},  {120, "120"}, {144, "144"},
                              {180, "180"},           {240, "240"}, {PORT_PACING_SCREEN, "the screen's"}};
const Choice game_speeds[] = {{4, "1x (the PS2's)"}, {5, "1.25x"}, {6, "1.5x"}, {7, "1.75x"}, {8, "2x"}};

void picture_tab(Session &s) {
    const bool scene = port_options.renderer == PORT_RENDERER_SCENE;

    heading("Renderer");
    ImGui::TextColored(colour_dim, "Chosen at the start: settings.json, then the command line.");
    row_label("Renderer");
    ImGui::TextUnformatted(renderer_name());
    help("--renderer scene|native|gs (scene is the default); --compare-renderers draws with paraLLEl-GS too.");
    row_label("Scale");
    if (scene && port_gs_scales_live()) {
        int scale = port_gs_scale_chosen();
        if (choose("scale", scales, COUNT(scales), scale)) {
            port_gs_set_scale(scale);
        }
    } else if (scene) {
        ImGui::Text("%dx", port_options.scale);
    } else {
        ImGui::TextColored(colour_dim, "1x (the scene renderer only)");
    }
    help("--scale 1-6: the scene renderer draws at 1 to 6 times the PS2's size; auto: as large as the window shows it; changed here from the next vblank.");
    row_label("Next Start");
    ImGui::BeginDisabled(port_settings_active() == 0);
    int next_renderer = port_settings_next_renderer(), next_scale = port_settings_next_scale();
    bool renderer_chosen = choose("next_renderer", renderers, COUNT(renderers), next_renderer);
    ImGui::SameLine();
    bool scale_chosen = choose("next_scale", scales, COUNT(scales), next_scale);
    if (renderer_chosen || scale_chosen) {
        port_settings_set_next_start(next_renderer, next_scale);
    }
    ImGui::EndDisabled();
    help("The renderer and scale the next start takes, kept in settings.json (the command line still wins). A test's "
         "run (--press, --headless, ...) keeps no settings.");
    row_label("Picture");
    if (s.picture.width != 0) {
        ImGui::Text("%u x %u", s.picture.width, s.picture.height);
    } else {
        ImGui::TextColored(colour_dim, "none yet");
    }
    help("The size of the picture the GS scans out (the game's display mode).");
    row_label("Frame Dumps");
    if (port_options.dump_frames != nullptr) {
        ImGui::Text("%s, every %lld from vblank %lld", port_options.dump_frames, port_options.dump_every,
                    port_options.dump_from);
    } else {
        ImGui::TextColored(colour_dim, "off (--dump-frames DIR)");
    }

    heading("Motion");
    row_label("Frame Rate");
    const bool between = port_gs_makes_pictures_between() != 0;
    ImGui::BeginDisabled(!between);
    int rate = port_options.frame_rate;
    if (choose("frame_rate", frame_rates, COUNT(frame_rates), rate)) {
        port_gs_set_frame_rate(rate);
    }
    ImGui::EndDisabled();
    help("--frame-rate 30|60-360|screen, kept in settings.json. The game draws 30 frames a second; at 60 the scene renderer draws a picture "
         "between each two, the 3D moved half way (no added lag); above 60 more pictures between, as many as the "
         "game's thread and the GPU have time for. Needs Native Draws.");
    if (!between) {
        ImGui::SameLine();
        ImGui::TextColored(colour_dim, scene ? "(not while compared)" : "(the scene renderer only)");
    } else if (rate >= 60 && !port_options.native_draw && !port_options.draw_native) {
        ImGui::SameLine();
        ImGui::TextColored(colour_bad, "needs Native Draws");
    }
    row_label("Game Speed");
    int speed_q = port_options.game_speed_q;
    if (choose("game_speed", game_speeds, COUNT(game_speeds), speed_q)) {
        port_options.game_speed_q = speed_q;
    }
    help("--game-speed 1-2, kept in settings.json: the game's clock in play, the player in control. Pauses, messages, "
         "menus and movies, the music and the sounds keep the PS2's 1x. The pictures stay at the host's rate.");
    row_label("Native Draws");
    bool native = port_options.draw_native || port_options.native_draw;
    ImGui::BeginDisabled(!scene || port_options.draw_native);
    if (ImGui::Checkbox("##native_draw", &native)) {
        port_options.native_draw = native ? 1 : 0;
    }
    ImGui::EndDisabled();
    if (port_options.draw_native) {
        help("Drawing from model records. Restart with --draw ps2 to use the VU1 path.");
    } else {
        help("--native-draw on|off selects GPU placement of VU1 meshes. The strip path has no pictures between.");
    }
    row_label("PS2 Scanout");
    bool ps2 = port_options.ps2_scanout != 0;
    if (ImGui::Checkbox("##ps2_scanout", &ps2)) {
        port_options.ps2_scanout = ps2 ? 1 : 0;
    }
    help("--ps2-scanout: the frame before shifted over the even lines as the view turns, for an interlaced TV. On a PC "
         "screen it shows as hatching.");
    row_label("Flicker Filter");
    bool flicker = port_options.flicker_filter != 0;
    if (ImGui::Checkbox("##flicker_filter", &flicker)) {
        port_options.flicker_filter = flicker ? 1 : 0;
    }
    help("--flicker-filter: the game's flicker filter, the frame blended over itself half a pixel each way and a row "
         "lower. On a PC screen it blurs; always on with PS2 Scanout.");

    heading("Window");
    row_label("Fullscreen");
    bool fullscreen = port_window_fullscreen() != 0;
    if (ImGui::Checkbox("##fullscreen", &fullscreen)) {
        port_window_set_fullscreen(fullscreen ? 1 : 0);
    }
    help("The window over the whole screen, the picture 4:3 in it. F11 does the same.");
    row_label("Sharp Pixels");
    bool sharp = port_window_sharp() != 0;
    if (ImGui::Checkbox("##sharp", &sharp)) {
        port_window_set_sharp(sharp ? 1 : 0);
    }
    help("The picture scaled to the window with each pixel a block. Off: smoothed (bilinear).");
    row_label("Screenshot");
    if (button("Save PNG", "Writes the last picture, as the GS scanned it out (no menu), to citadel_VBLANK.png in "
                           "the working folder.")) {
        write_screenshot();
    }
}

// ---- Log: port_log's lines ---------------------------------------------------------------------------------------
void log_tab(Session &) {
    static ImGuiTextFilter filter;
    static bool follow = true;
    static uint64_t seen_total;

    filter.Draw("##filter", ImGui::GetFontSize() * 14.0f);
    help("Shows only the lines with this text (a,b: either; -a: without a).");
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &follow);
    help("Scrolls to each new line.");
    ImGui::SameLine();
    if (ImGui::Button("Copy")) {
        std::string all;
        for (size_t i = 0; i < log_ring_count(); i++) {
            const char *line = log_ring_line(i);
            if (filter.PassFilter(line)) {
                all += line;
                all += '\n';
            }
        }
        ImGui::SetClipboardText(all.c_str());
        report(true, "Copied the shown lines");
    }
    help("Copies the lines shown to the clipboard.");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        log_ring_clear();
    }
    help("Forgets the lines kept (stderr has them all).");

    const ImGuiWindowFlags flags = ImGuiWindowFlags_HorizontalScrollbar;
    if (ImGui::BeginChild("log", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders, flags)) {
        if (filter.IsActive()) {
            for (size_t i = 0; i < log_ring_count(); i++) {
                const char *line = log_ring_line(i);
                if (filter.PassFilter(line)) {
                    ImGui::TextUnformatted(line);
                }
            }
        } else {
            ImGuiListClipper clipper;
            clipper.Begin((int)log_ring_count());
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
                    ImGui::TextUnformatted(log_ring_line((size_t)i));
                }
            }
        }
        if (follow && log_ring_total() != seen_total) {
            ImGui::SetScrollHereY(1.0f);
        }
        seen_total = log_ring_total();
    }
    ImGui::EndChild();
}

} // namespace

const Tab tabs[] = {
    {"Run", run_tab},       {"Game", game_tab},       {"Input", input_tab}, {"Audio", audio_tab},
    {"Kernel", kernel_tab}, {"Picture", picture_tab}, {"Log", log_tab},
};
const int tab_count = COUNT(tabs);

} // namespace dev_menu
