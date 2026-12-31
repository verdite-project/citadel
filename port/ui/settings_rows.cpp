// The player menu's settings (settings_rows.hpp): Citadel's tabs and rows, and the shown tabs' shown rows (one row's
// functions: setting_row.cpp)
#include "settings_rows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "automap_draw.hpp"
#include "key_glyphs.hpp"

extern "C" {
#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/automap.h"
#include "port/auto_scale.h"
#include "port/cheats.h"
#include "port/controls.h"
#include "port/crosshair.h"
#include "port/difficulty.h"
#include "port/fov.h"
#include "port/game_speed.h"
#include "port/hud_fade.h"
#include "port/language.h"
#include "port/pacing.h"
#include "port/platform.h"
#include "port/play_controls.h"
#include "port/problem_report.h"
#include "port/quicksave.h"
#include "port/save_slots.h"
#include "port/screen_shader.h"
#include "port/stats.h"
#include "port/teleport.h"
#include "port/volume.h"
#include "port/widescreen.h"
#include "port/window.h"
}

namespace ui {
namespace {

// ---- The choices ----------------------------------------------------------------------------------------------------

constexpr Choice off_on[] = {{"Off", 0}, {"On", 1}};
void describe_percent(int percent, char *out, size_t size) { std::snprintf(out, size, "%d%%", percent); }

// a table's labels in its enum's order (each table is the option's own: port/include/port/*.h)
template <int Count, typename Entry> std::array<Choice, Count> labelled(Entry (*entry)(int)) noexcept {
    std::array<Choice, Count> choices{};
    for (int i = 0; i < Count; i++) {
        choices[size_t(i)] = {entry(i)->label, i};
    }
    return choices;
}

const PortShapeChoice *shape_entry(int i) { return port_shape_choice(i); }
const PortHudArea *hud_entry(int i) { return port_hud_area(i); }
const PortMenusChoice *menus_entry(int i) { return port_menus_choice(i); }
const PortAntiAlias *antialias_entry(int i) { return port_antialias(i); }
const PortScreenShader *screen_entry(int i) { return port_screen_shader(i); }
const PortHudFadeChoice *hud_fade_entry(int i) { return port_hud_fade_choice(i); }
const PortDifficultyChoice *difficulty_entry(int i) { return port_difficulty_choice(i); }
const PortCrosshairChoice *crosshair_entry(int i) { return port_crosshair_choice(i); }

const auto shapes = labelled<PORT_SHAPE_COUNT>(shape_entry);
const auto hud_areas = labelled<PORT_HUD_COUNT>(hud_entry);
const auto menu_layouts = labelled<PORT_MENUS_COUNT>(menus_entry);
const auto antialias_methods = labelled<PORT_AA_COUNT>(antialias_entry);
const auto screen_shaders = labelled<PORT_SCREEN_COUNT>(screen_entry);
const auto hud_fades = labelled<PORT_HUD_FADE_COUNT>(hud_fade_entry);
const auto difficulties = labelled<PORT_DIFFICULTY_COUNT>(difficulty_entry);
const auto crosshairs = labelled<PORT_CROSSHAIR_COUNT>(crosshair_entry);

constexpr Choice scales[] = {{"Automatic", PORT_SCALE_AUTO},
                             {"1x (640 x 448)", 1},   {"2x (1280 x 896)", 2},  {"3x (1920 x 1344)", 3},
                             {"4x (2560 x 1792)", 4}, {"5x (3200 x 2240)", 5}, {"6x (3840 x 2688)", 6}};
static_assert(std::size(scales) == PORT_GS_SCALE_MOST + 1);
constexpr Choice anisotropy_taps[] = {{"Off", 1}, {"2x", 2}, {"4x", 4}, {"8x", 8}, {"16x", 16}};
constexpr Choice frame_rates[] = {{"30 (the PS2's)", 30},
                                  {"40", 40},
                                  {"45", 45},
                                  {"60", 60},
                                  {"120", 120},
                                  {"144", 144},
                                  {"180", 180},
                                  {"240", 240},
                                  {"The Screen's", PORT_PACING_SCREEN}};
constexpr Choice game_speeds[] = {{"1x (the PS2's)", 4}, {"1.25x", 5}, {"1.5x", 6}, {"1.75x", 7}, {"2x", 8}};

// ---- Display --------------------------------------------------------------------------------------------------------

int get_fullscreen() { return port_window_fullscreen(); }
void set_fullscreen(int on) { port_window_set_fullscreen(on); }
int get_widescreen() { return port_options.widescreen; }
void set_widescreen(int shape) { port_options.widescreen = shape; }
int get_hud() { return port_options.widescreen_hud; }
void set_hud(int area) { port_options.widescreen_hud = area; }
int get_menus() { return port_options.widescreen_menus; }
void set_menus(int menus) { port_options.widescreen_menus = menus; }
bool widescreen_on() { return port_options.widescreen != PORT_SHAPE_4_3; }
int get_fov() { return port_options.fov; }
void set_fov(int degrees) { port_options.fov = degrees; }
void describe_fov(int degrees, char *out, size_t size) {
    std::snprintf(out, size, degrees == PORT_FOV_GAME ? "%d (the game's)" : "%d", degrees);
}
int get_sharp() { return port_window_sharp(); }
void set_sharp(int on) { port_window_set_sharp(on); }

// Run Setup Again: the player menu opens the setup once the press is done (take_setup_request)
bool setup_asked = false;
void ask_for_setup() { setup_asked = true; }

const SettingRow display_rows[] = {
    {"Fullscreen",
     "The window over the whole screen.\nF11 does the same.",
     RowKind::toggle,
     off_on,
     {},
     get_fullscreen,
     set_fullscreen},
    {"Widescreen",
     "The 3D drawn wider than the PS2's 4:3, its sides seen.\nFill Screen takes the window's own shape.",
     RowKind::choice,
     shapes,
     {},
     get_widescreen,
     set_widescreen},
    {"HUD Placement",
     "Where the gauges sit in a wide picture: at its edges, or in a narrower middle.",
     RowKind::choice,
     hud_areas,
     {},
     get_hud,
     set_hud,
     nullptr,
     nullptr,
     nullptr,
     widescreen_on},
    {"Menus in Widescreen",
     "Where the game's own menus sit when the picture is wider than 4:3: spread out, the stats at the left and the "
     "lists at the right, or in the 4:3 middle as the PS2 lays them out.\nOn a picture wider than 21:9 they spread "
     "over its 21:9 middle.",
     RowKind::choice,
     menu_layouts,
     {},
     get_menus,
     set_menus,
     nullptr,
     nullptr,
     nullptr,
     widescreen_on},
    {"Field of View",
     "How wide the 3D view is across a 4:3 picture, in degrees.\nThe game's own is 75.",
     RowKind::number,
     {},
     {PORT_FOV_LEAST, PORT_FOV_MOST, 5},
     get_fov,
     set_fov,
     nullptr,
     describe_fov},
    {"Sharp Pixels",
     "The picture scaled to the window with each pixel a block.\nOff: smoothed.",
     RowKind::toggle,
     off_on,
     {},
     get_sharp,
     set_sharp},
    {"Setup", "", RowKind::heading},
    {"Run Setup Again",
     "Opens the first-start setup. Cancel on its first page restores your previous settings.",
     RowKind::action,
     {},
     {},
     nullptr,
     nullptr,
     ask_for_setup},
};

// ---- Graphics -------------------------------------------------------------------------------------------------------

bool scene_renderer() { return port_gs_makes_pictures_between() != 0; }
bool between_pictures() { return scene_renderer() && (port_options.draw_native || port_options.native_draw); }
bool scales_live() { return port_gs_scales_live() != 0; }
int get_scale() { return port_gs_scale_chosen(); }
void describe_scale(int scale, char *out, size_t size) {
    if (scale == PORT_SCALE_AUTO) {
        std::snprintf(out, size, "Automatic (%dx)", port_options.scale);
    }
}
void set_scale(int scale) { port_gs_set_scale(scale); }
int get_frame_rate() { return port_options.frame_rate; }
void set_frame_rate(int rate) { port_gs_set_frame_rate(rate); }
void describe_frame_rate(int rate, char *out, size_t size) {
    if (rate == PORT_PACING_SCREEN) {
        std::snprintf(out, size, "The Screen's (%d)", port_gs_frame_rate());
    }
}
int get_ps2_scanout() { return port_options.ps2_scanout; }
void set_ps2_scanout(int on) { port_options.ps2_scanout = on != 0 ? 1 : 0; }
int get_flicker_filter() { return port_options.flicker_filter; }
void set_flicker_filter(int on) { port_options.flicker_filter = on != 0 ? 1 : 0; }
int get_vsync() { return port_options.vsync; }
void set_vsync(int on) { port_window_set_vsync(on); }
int get_adaptive_sync() { return port_options.adaptive_sync; }
void set_adaptive_sync(int on) {
    port_options.adaptive_sync = on;
    port_window_set_vsync(port_options.vsync);       // (adaptive sync waits for the screen too)
    port_gs_set_frame_rate(port_options.frame_rate); // (and keeps the rate under the screen's top)
}
int get_antialias() { return port_options.antialias; }
void set_antialias(int method) { port_gs_set_antialias(method); }
int get_anisotropy() { return port_options.anisotropy; }
void set_anisotropy(int taps) { port_gs_set_anisotropy(taps); }
int get_screen_shader() { return port_options.screen_shader; }
void set_screen_shader(int shader) { port_gs_set_screen_shader(shader); }

// ---- The screen shader's own settings (PORT_LOOK_*, port/include/port/screen_shader.h), as Holyland's rows ----
// A row's value is the look's as settings.json keeps it; a change hands the renderer the whole look again.

template <int Look> int get_look() { return port_options.screen_look.value[Look]; }
template <int Look> void set_look(int value) {
    port_options.screen_look.value[Look] = value;
    port_gs_set_screen_shader(port_options.screen_shader);
}
bool hyllian_shown() { return scene_renderer() && port_options.screen_shader == PORT_SCREEN_CRT_HYLLIAN; }
bool retro_shown() { return scene_renderer() && port_options.screen_shader == PORT_SCREEN_RETRO; }

constexpr Choice crt_masks[] = {
    {"None", PORT_CRT_MASK_NONE},
    {"Aperture Grille", PORT_CRT_MASK_APERTURE},
    {"Aperture Grille 4K", PORT_CRT_MASK_APERTURE_4K},
    {"Slot Mask", PORT_CRT_MASK_SLOT},
    {"Slot Mask 4K", PORT_CRT_MASK_SLOT_4K},
    {"Dot Mask", PORT_CRT_MASK_DOT},
    {"Dot Mask 4K", PORT_CRT_MASK_DOT_4K},
    {"TV", PORT_CRT_MASK_TV},
};
constexpr Choice retro_depths[] = {
    {"2 (1 bit)", 1},   {"4 (2 bits)", 2},  {"8 (3 bits)", 3},   {"16 (4 bits)", 4},
    {"32 (5 bits)", 5}, {"64 (6 bits)", 6}, {"128 (7 bits)", 7}, {"256 (8 bits)", 8},
};
constexpr Choice retro_dithers[] = {
    {"None", PORT_RETRO_DITHER_NONE},        {"Bayer 2x2", PORT_RETRO_DITHER_BAYER2},
    {"Bayer 4x4", PORT_RETRO_DITHER_BAYER4}, {"Bayer 8x8", PORT_RETRO_DITHER_BAYER8},
    {"Noise", PORT_RETRO_DITHER_NOISE},
};
constexpr Choice retro_tints[] = {
    {"None", PORT_RETRO_TINT_NONE},   {"Sepia", PORT_RETRO_TINT_SEPIA}, {"Green", PORT_RETRO_TINT_GREEN},
    {"Amber", PORT_RETRO_TINT_AMBER}, {"Cold", PORT_RETRO_TINT_COLD},   {"Purple", PORT_RETRO_TINT_PURPLE},
    {"Blue", PORT_RETRO_TINT_BLUE},   {"Red", PORT_RETRO_TINT_RED},     {"Pink", PORT_RETRO_TINT_PINK},
};

// The presets, Holyland's: a whole retro look at once, which the rows then change. Each says every retro setting
// (0: that tape's fault off), so none keeps what the last look left. In PORT_LOOK_RETRO_PIXELS' order onwards.
constexpr int RETRO_LOOKS = PORT_LOOK_COUNT - PORT_LOOK_RETRO_PIXELS;
struct RetroPreset {
    const char *label;
    int value[RETRO_LOOKS];
};
constexpr RetroPreset retro_presets[] = {
    {"Custom", {}}, // (nothing: the rows as they are)
    {"CRT", {1, 6, PORT_RETRO_DITHER_BAYER4, 100, 0, PORT_RETRO_TINT_NONE, 110, 105, 105, 65, 1, 25, 112}},
    {"VHS",
     {1, 7, PORT_RETRO_DITHER_BAYER4, 35, 0, PORT_RETRO_TINT_NONE, 105, 102, 105, 20, 0, 10, 100, 3, 60, 45, 60, 30,
      40}},
    {"PS1", {1, 5, PORT_RETRO_DITHER_BAYER4, 55, 0, PORT_RETRO_TINT_NONE, 100, 100, 100, 0, 0, 0, 100}},
    {"Game Boy", {1, 2, PORT_RETRO_DITHER_BAYER8, 100, 1, PORT_RETRO_TINT_GREEN, 140, 105, 100, 0, 0, 0, 110}},
    {"Amber Terminal", {1, 2, PORT_RETRO_DITHER_BAYER8, 100, 1, PORT_RETRO_TINT_AMBER, 140, 110, 100, 0, 0, 10, 110}},
    {"1-Bit", {1, 1, PORT_RETRO_DITHER_BAYER8, 100, 1, PORT_RETRO_TINT_NONE, 110, 115, 100, 0, 0, 0, 100}},
};
int get_retro_preset() {
    const int *now = &port_options.screen_look.value[PORT_LOOK_RETRO_PIXELS];
    for (size_t i = 1; i < std::size(retro_presets); i++) {
        if (std::memcmp(now, retro_presets[i].value, sizeof(retro_presets[i].value)) == 0) {
            return int(i);
        }
    }
    return 0;
}
void set_retro_preset(int preset) {
    if (preset <= 0 || size_t(preset) >= std::size(retro_presets)) {
        return; // (Custom: the rows as they are)
    }
    std::memcpy(&port_options.screen_look.value[PORT_LOOK_RETRO_PIXELS], retro_presets[preset].value,
                sizeof(retro_presets[preset].value));
    port_gs_set_screen_shader(port_options.screen_shader);
}
constexpr std::array<Choice, std::size(retro_presets)> retro_preset_choices = [] {
    std::array<Choice, std::size(retro_presets)> choices{};
    for (size_t i = 0; i < choices.size(); i++) {
        choices[i] = {retro_presets[i].label, int(i)};
    }
    return choices;
}();

const SettingRow graphics_rows[] = {
    {"Resolution",
     "A multiple of the PS2's 640 x 448 the 3D is drawn at, then fitted to the window. Higher is sharper and asks more "
     "of the graphics card.\nAutomatic: as large as the window shows it.",
     RowKind::choice,
     scales,
     {},
     get_scale,
     set_scale,
     nullptr,
     describe_scale,
     nullptr,
     scales_live},
    {"Frame Rate",
     "Pictures a second in play. Above 30, pictures are drawn between the game's own, its 3D moved part of the way.\n"
     "The Screen's: as many as the screen shows. 40 is even on a 120 Hz screen, 45 on a 90 Hz one.",
     RowKind::choice,
     frame_rates,
     {},
     get_frame_rate,
     set_frame_rate,
     nullptr,
     describe_frame_rate,
     nullptr,
     between_pictures},
    {"VSync",
     "Each picture waits for the screen's refresh: no tearing.",
     RowKind::toggle,
     off_on,
     {},
     get_vsync,
     set_vsync},
    {"Adaptive Sync",
     "For a FreeSync or G-Sync screen: VSync, the frame rate kept under the top of its range.",
     RowKind::toggle,
     off_on,
     {},
     get_adaptive_sync,
     set_adaptive_sync},
    {"Anti-Aliasing",
     "Smooths the 3D's jagged edges.\nFXAA is the lightest; SMAA keeps more detail.",
     RowKind::choice,
     antialias_methods,
     {},
     get_antialias,
     set_antialias,
     nullptr,
     nullptr,
     nullptr,
     scene_renderer},
    {"Anisotropic Filtering",
     "Keeps the floors' and walls' textures sharp at a slant.",
     RowKind::choice,
     anisotropy_taps,
     {},
     get_anisotropy,
     set_anisotropy,
     nullptr,
     nullptr,
     nullptr,
     scene_renderer},
    {"PS2 Scanout",
     "The picture made for an interlaced TV, as the PS2 did: as the view turns, the last frame shows on every other "
     "line. On a PC screen it looks like hatching.",
     RowKind::toggle,
     off_on,
     {},
     get_ps2_scanout,
     set_ps2_scanout},
    {"PS2 Flicker Filter",
     "The game's own softening for an interlaced TV: each frame blended over itself a little off. On a PC screen it "
     "only blurs the picture. Always on with PS2 Scanout.",
     RowKind::toggle,
     off_on,
     {},
     get_flicker_filter,
     set_flicker_filter},
    {"Screen Shader",
     "The picture as an old screen would show it: scanlines, a CRT's mask, or a tape's look.",
     RowKind::choice,
     screen_shaders,
     {},
     get_screen_shader,
     set_screen_shader,
     nullptr,
     nullptr,
     nullptr,
     scene_renderer},
    {"CRT", "", RowKind::heading, {}, {}, nullptr, nullptr, nullptr, nullptr, hyllian_shown},
    {"Phosphor Mask",
     "The pattern of red, green and blue dots on the screen. The 4K masks are larger, for 4K screens.",
     RowKind::choice,
     crt_masks,
     {},
     get_look<PORT_LOOK_CRT_MASK>,
     set_look<PORT_LOOK_CRT_MASK>,
     nullptr,
     nullptr,
     hyllian_shown},
    {"Curvature",
     "A rounded screen with dark corners.",
     RowKind::toggle,
     off_on,
     {},
     get_look<PORT_LOOK_CRT_CURVATURE>,
     set_look<PORT_LOOK_CRT_CURVATURE>,
     nullptr,
     nullptr,
     hyllian_shown},
    {"Scanline Strength",
     "How dark the gaps between lines are.",
     RowKind::number,
     {},
     {0, 100, 4},
     get_look<PORT_LOOK_CRT_SCANLINES>,
     set_look<PORT_LOOK_CRT_SCANLINES>,
     nullptr,
     describe_percent,
     hyllian_shown},
    {"Brightness",
     "Light added back for what the mask and scanlines take away.",
     RowKind::number,
     {},
     {100, 200, 5},
     get_look<PORT_LOOK_CRT_BRIGHTNESS>,
     set_look<PORT_LOOK_CRT_BRIGHTNESS>,
     nullptr,
     describe_percent,
     hyllian_shown},
    {"Retro", "", RowKind::heading, {}, {}, nullptr, nullptr, nullptr, nullptr, retro_shown},
    {"Preset",
     "A whole look at once. Change any row below after.",
     RowKind::choice,
     retro_preset_choices,
     {},
     get_retro_preset,
     set_retro_preset,
     nullptr,
     nullptr,
     retro_shown},
    {"Pixel Size",
     "How many of the game's pixels a block is. 1: the game's own pixels, as the PS2 drew them; 2 and up: coarser, "
     "for a smaller screen's look.",
     RowKind::number,
     {},
     {1, 8, 1},
     get_look<PORT_LOOK_RETRO_PIXELS>,
     set_look<PORT_LOOK_RETRO_PIXELS>,
     nullptr,
     nullptr,
     retro_shown},
    {"Colour Depth",
     "The levels each colour channel has, from 2 (1 bit) to 256 (8 bits, the picture's own).",
     RowKind::choice,
     retro_depths,
     {},
     get_look<PORT_LOOK_RETRO_BITS>,
     set_look<PORT_LOOK_RETRO_BITS>,
     nullptr,
     nullptr,
     retro_shown},
    {"Dithering",
     "How the shades between two levels are split between them.\nBayer: a grid of dots, the classic look.\nNoise: a "
     "grain instead, with no grid.",
     RowKind::choice,
     retro_dithers,
     {},
     get_look<PORT_LOOK_RETRO_DITHER>,
     set_look<PORT_LOOK_RETRO_DITHER>,
     nullptr,
     nullptr,
     retro_shown},
    {"Dither Strength",
     "How much of the dither pattern; less is a cleaner, more banded picture.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_DITHER_AMOUNT>,
     set_look<PORT_LOOK_RETRO_DITHER_AMOUNT>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Grayscale",
     "Black and white, before the tint.",
     RowKind::toggle,
     off_on,
     {},
     get_look<PORT_LOOK_RETRO_GRAY>,
     set_look<PORT_LOOK_RETRO_GRAY>,
     nullptr,
     nullptr,
     retro_shown},
    {"Tint",
     "A colour laid over the picture: a sepia photograph, a green or amber monitor, a cold night, or a purple, blue, "
     "red or pink one.",
     RowKind::choice,
     retro_tints,
     {},
     get_look<PORT_LOOK_RETRO_TINT>,
     set_look<PORT_LOOK_RETRO_TINT>,
     nullptr,
     nullptr,
     retro_shown},
    {"Contrast",
     "More contrast pushes the shades apart; less draws them together.",
     RowKind::number,
     {},
     {50, 200, 5},
     get_look<PORT_LOOK_RETRO_CONTRAST>,
     set_look<PORT_LOOK_RETRO_CONTRAST>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Gamma",
     "Above 100% brightens the middle shades; below darkens them.",
     RowKind::number,
     {},
     {50, 200, 5},
     get_look<PORT_LOOK_RETRO_GAMMA>,
     set_look<PORT_LOOK_RETRO_GAMMA>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Colour",
     "How much colour the picture keeps: 0 grey, 100 the picture's own, 200 twice.",
     RowKind::number,
     {},
     {0, 200, 5},
     get_look<PORT_LOOK_RETRO_SATURATION>,
     set_look<PORT_LOOK_RETRO_SATURATION>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Scanlines",
     "The dark gaps between the game's lines.",
     RowKind::number,
     {},
     {0, 100, 4},
     get_look<PORT_LOOK_RETRO_SCANLINES>,
     set_look<PORT_LOOK_RETRO_SCANLINES>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Curvature",
     "A rounded screen with dark corners.",
     RowKind::toggle,
     off_on,
     {},
     get_look<PORT_LOOK_RETRO_CURVATURE>,
     set_look<PORT_LOOK_RETRO_CURVATURE>,
     nullptr,
     nullptr,
     retro_shown},
    {"Vignette",
     "Dark corners.",
     RowKind::number,
     {},
     {0, 100, 4},
     get_look<PORT_LOOK_RETRO_VIGNETTE>,
     set_look<PORT_LOOK_RETRO_VIGNETTE>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Brightness",
     "Light added back for what the dither and scanlines take away.",
     RowKind::number,
     {},
     {100, 200, 5},
     get_look<PORT_LOOK_RETRO_BRIGHTNESS>,
     set_look<PORT_LOOK_RETRO_BRIGHTNESS>,
     nullptr,
     describe_percent,
     retro_shown},
    {"VHS", "", RowKind::heading, {}, {}, nullptr, nullptr, nullptr, nullptr, retro_shown},
    {"Chroma Shift",
     "How far the colour comes apart from the picture at its edges, in game pixels: red one way, blue the other.",
     RowKind::number,
     {},
     {0, 8, 1},
     get_look<PORT_LOOK_RETRO_VHS_CHROMA>,
     set_look<PORT_LOOK_RETRO_VHS_CHROMA>,
     nullptr,
     nullptr,
     retro_shown},
    {"Wobble",
     "A slow wave down the picture, swaying it sideways, as a tape's track does.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_VHS_WOBBLE>,
     set_look<PORT_LOOK_RETRO_VHS_WOBBLE>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Tape Noise",
     "The bright dashes and streaks of a worn tape, over the picture.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_VHS_NOISE>,
     set_look<PORT_LOOK_RETRO_VHS_NOISE>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Tracking",
     "A band of tracking noise that drifts up the picture, its lines pulled sideways.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_VHS_CUT>,
     set_look<PORT_LOOK_RETRO_VHS_CUT>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Slip",
     "How far the picture jumps up now and then, as a cassette's picture does.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_VHS_SLIP>,
     set_look<PORT_LOOK_RETRO_VHS_SLIP>,
     nullptr,
     describe_percent,
     retro_shown},
    {"Head Switch",
     "The ragged strip of noise along the bottom, where the head changes over.",
     RowKind::number,
     {},
     {0, 100, 5},
     get_look<PORT_LOOK_RETRO_VHS_BARS>,
     set_look<PORT_LOOK_RETRO_VHS_BARS>,
     nullptr,
     describe_percent,
     retro_shown},
};

// ---- Gameplay -------------------------------------------------------------------------------------------------------

int get_game_speed() { return port_options.game_speed_q; }
void set_game_speed(int quarters) { port_options.game_speed_q = quarters; }

int get_pause_when_open() { return port_options.pause_when_open; }
void set_pause_when_open(int on) { port_options.pause_when_open = on; }

// ---- Save slots (port/include/port/save_slots.h), as Zeptar's rows --------------------------------------------------

struct Slot {
    int number = 0;
    std::string name;
    int saves = 0;
    PortQuickInfo newest{}, quick{}; // of all its saves, and of its quick saves (time 0: none)
};

// As last read: files, so read as the menu opens (save_rows_opened), not at each picture
std::vector<Slot> slots;
int slot_chosen = 0; // in slots

PortQuickInfo newest_info(const PortSave *list, int count, int kind) {
    const int newest = port_save_newest(list, count, kind);
    return newest >= 0 ? list[newest].info : PortQuickInfo{};
}

Slot read_slot(int number) {
    Slot slot;
    char name[64];
    PortSave *list = nullptr;
    port_save_slot_name(number, name, sizeof(name));
    slot.number = number;
    slot.name = name;
    slot.saves = port_save_list(number, PORT_SAVE_ANY, &list);
    slot.newest = newest_info(list, slot.saves, PORT_SAVE_ANY);
    slot.quick = newest_info(list, slot.saves, PORT_SAVE_QUICK);
    std::free(list);
    return slot;
}

void read_slots() {
    std::vector<int> numbers(PORT_SAVE_SLOT_MOST);
    numbers.resize(size_t(port_save_slot_list(numbers.data(), PORT_SAVE_SLOT_MOST)));
    const int current = port_save_slot();
    std::erase_if(numbers, [&](int slot) { return slot != current && port_save_slot_has_saves(slot) == 0; });
    if (std::ranges::find(numbers, current) == numbers.end()) {
        numbers.push_back(current); // (even before anything is saved in it)
        std::ranges::sort(numbers);
    }
    slots.clear();
    for (const int number : numbers) {
        slots.push_back(read_slot(number));
    }
    slot_chosen = int(std::ranges::find(numbers, current) - numbers.begin());
    // a new one after them, unless the current slot is still empty itself
    if (slots[size_t(slot_chosen)].saves > 0) {
        Slot fresh;
        fresh.number = port_save_slot_fresh();
        fresh.name = "New Slot";
        slots.push_back(fresh);
    }
}

const Slot &slot_now() {
    if (slots.empty()) {
        read_slots();
    }
    return slots[size_t(slot_chosen)];
}
bool is_current(const Slot &slot) { return slot.number == port_save_slot(); }
int get_slot() {
    slot_now();
    return slot_chosen;
}
void set_slot(int index) { slot_chosen = std::clamp(index, 0, int(slots.size()) - 1); }
int slot_top() {
    slot_now();
    return int(slots.size()) - 1;
}
void describe_slot(int index, char *out, size_t size) {
    slot_now();
    const Slot &slot = slots[size_t(std::clamp(index, 0, int(slots.size()) - 1))];
    std::snprintf(out, size, "%s%s", slot.name.c_str(), is_current(slot) ? " (Current)" : "");
}

// how long ago it was saved, by the computer's clock: "just now", "12 min ago", "2 h 5 min ago", "3 days ago"
std::string how_long_ago(int64_t time) {
    constexpr long long HOUR = 60, DAY = 24 * HOUR;
    const long long minutes = std::max(0LL, (long long)(std::time(nullptr) - time) / 60);
    if (minutes < 1) {
        return "just now";
    }
    if (minutes < HOUR) {
        return std::to_string(minutes) + " min ago";
    }
    if (minutes < DAY) {
        const std::string rest = minutes % HOUR == 0 ? "" : " " + std::to_string(minutes % HOUR) + " min";
        return std::to_string(minutes / HOUR) + " h" + rest + " ago";
    }
    return minutes < 2 * DAY ? "1 day ago" : std::to_string(minutes / DAY) + " days ago";
}
std::string save_text(const PortQuickInfo &info) {
    char text[128];
    const unsigned played = info.play_seconds;
    std::snprintf(text, sizeof(text), "%s, HP %d/%d, %u:%02u:%02u played.", how_long_ago(info.time).c_str(),
                  int(info.hp), int(info.hp_max), played / 3600, played / 60 % 60, played % 60);
    return text;
}

// (a row's note is asked for each picture: kept until the next)
const char *slot_note() {
    static std::string text;
    const Slot &slot = slot_now();
    text = slot.saves == 0         ? "No saves."
           : slot.newest.time == 0 ? "Its saves are damaged."
                                   : "Newest save: " + save_text(slot.newest);
    return text.c_str();
}

// (the current slot, or one nobody plays in: a quick save among another playthrough's would push its oldest out)
bool can_quick_save() { return is_current(slot_now()) || slot_now().saves == 0; }
void quick_save() { port_quick_request_save(slot_now().number); }
const char *quick_save_note() {
    static std::string text;
    const Slot &slot = slot_now();
    text = !can_quick_save()  ? slot.name + " holds another playthrough. Load it first, or choose New Slot."
           : is_current(slot) ? ""
                              : "Starts a new slot and switches to it.";
    return text.c_str();
}
bool can_quick_load() { return slot_now().quick.time != 0; }
void quick_load() { port_quick_request_load(slot_now().number); }
const char *quick_load_note() {
    static std::string text;
    const Slot &slot = slot_now();
    text = !can_quick_load()  ? "No quick save in this slot."
           : is_current(slot) ? "Saved " + save_text(slot.quick)
                              : "Saved " + save_text(slot.quick) + " Switches to " + slot.name + ".";
    return text.c_str();
}
void open_saves_folder() {
    std::string url = std::string("file:///") + port_saves_root();
    std::ranges::replace(url, '\\', '/');
    port_window_open_url(url.c_str());
}

int get_difficulty() { return port_options.difficulty; }
void set_difficulty(int difficulty) { port_options.difficulty = difficulty; }

int get_even_diagonals() { return port_options.even_diagonals; }
void set_even_diagonals(int on) { port_options.even_diagonals = on; }

int get_modern_gun_view() { return port_options.modern_gun_view; }
void set_modern_gun_view(int on) { port_options.modern_gun_view = on; }

const Choice languages[] = {{"Japanese", 0}, {"English", 1}};
const SettingRow gameplay_rows[] = {
    {"Game Language",
     "Switch game text, dialogue and movie subtitles on the original Japanese disc.\n"
     "English translation by Mord of Swoonlight.",
     RowKind::toggle,
     languages,
     {},
     port_english,
     [](int english) {
         if (!port_options.english_disc) {
             port_options.english = english;
         }
     },
     nullptr,
     [](int, char *out, size_t size) {
         if (port_options.english_disc) {
             std::snprintf(out, size, "English (patched disc)");
         }
     },
     nullptr,
     [] { return !port_options.english_disc; }},
    {"Difficulty",
     "Original: the PS2's balance, made for its slow turning and aiming.\nCitadel: harder, and fair with a mouse or a "
     "modern controller. Each kill raises Stamina, Vitality, Strength and Dexterity three quarters as much; magic "
     "stats, creatures, items and Soul Pots are unchanged. Change it at any time: your stats follow. Kills in saves "
     "from before Citadel kept count of them stay as they are.",
     RowKind::choice,
     difficulties,
     {},
     get_difficulty,
     set_difficulty},
    {"Even Diagonal Movement",
     "Moving forward and sideways at once goes evenly both ways, as in King's Field IV. Off: mostly forward, as on the "
     "PS2.",
     RowKind::toggle,
     off_on,
     {},
     get_even_diagonals,
     set_even_diagonals},
    {"Modern Gun View",
     "A raised gun is held at the right of the picture, or at the left in the left hand. Off: in the middle, as on the "
     "PS2. Shots go to the middle either way.",
     RowKind::toggle,
     off_on,
     {},
     get_modern_gun_view,
     set_modern_gun_view},
    {"Game Speed",
     "The game's clock while you are in control: everything moves that much faster.\nPauses, menus and "
     "movies, the music and the sounds keep their own speed.",
     RowKind::choice,
     game_speeds,
     {},
     get_game_speed,
     set_game_speed},
    {"Saves", "", RowKind::heading},
    {"Save Slot",
     "A slot is one playthrough: its save points' saves and its last three quick saves. Choosing one here is for the "
     "rows below. The quick save keys (F2 and F4, unless changed) and the save points use the current slot.",
     RowKind::number,
     {},
     {0, 0, 1},
     get_slot,
     set_slot,
     nullptr,
     describe_slot,
     nullptr,
     nullptr,
     slot_note,
     -1,
     slot_top},
    {"Quick Save",
     "Saves into the slot above when the menu closes (in play, not in menus, messages or events), over its oldest "
     "quick save once it has three.",
     RowKind::action,
     {},
     {},
     nullptr,
     nullptr,
     quick_save,
     nullptr,
     nullptr,
     can_quick_save,
     quick_save_note},
    {"Quick Load",
     "Loads the slot's newest quick save when the menu closes, wherever you are (in a movie or after dying too). Its "
     "other saves are on the game's own Load screen.",
     RowKind::action,
     {},
     {},
     nullptr,
     nullptr,
     quick_load,
     nullptr,
     nullptr,
     can_quick_load,
     quick_load_note},
    {"Open Saves Folder",
     "Opens the save slots' folders in the file manager.",
     RowKind::action,
     {},
     {},
     nullptr,
     nullptr,
     open_saves_folder},
    {"Menu", "", RowKind::heading},
    {"Pause While Open",
     "The game holds still while this menu is open, the sound too. Off: it goes on under the menu, which still takes "
     "the keys and the controller.",
     RowKind::toggle,
     off_on,
     {},
     get_pause_when_open,
     set_pause_when_open},
};

// ---- Report a Problem -----------------------------------------------------------------------------------------------

void make_report() { port_report_start(); }
const char *report_note() { return port_report_message(); }

const SettingRow report_rows[] = {
    {"Make a Report",
     "Saves a report file (the log, this PC's details, your settings, the last picture and your saves) and opens "
     "GitHub's issue form, filled in, with the file's folder: drag the file into the form.\nYour home folder's, "
     "user's and computer's names are taken out. The saves hold your character, and are posted with the issue.",
     RowKind::action,
     {},
     {},
     nullptr,
     nullptr,
     make_report,
     nullptr,
     nullptr,
     nullptr,
     report_note},
};

// ---- Interface -----------------------------------------------------------------------------------------------------

int get_hud_fade() { return port_options.hud_fade; }
void set_hud_fade(int fade) { port_hud_fade_set(fade); }
int get_extended_stats() { return port_options.extended_stats; }
void set_extended_stats(int on) { port_stats_set_on(on); }
int get_pickup_card() { return port_options.pickup_card; }
void set_pickup_card(int on) { port_options.pickup_card = on; }
int get_automap() { return port_automap.enabled; }
void set_automap(int on) { port_automap_set_on(on); }
bool automap_on() { return port_automap.enabled != 0; }
int get_minimap() { return port_automap.minimap; }
void set_minimap(int on) { port_automap.minimap = on != 0; }
int get_minimap_corner() { return port_automap.minimap_corner; }
void set_minimap_corner(int corner) { port_automap.minimap_corner = corner; }
int get_minimap_size() { return port_automap.minimap_size; }
void set_minimap_size(int size) { port_automap.minimap_size = size; }
int get_minimap_zoom() { return port_automap.minimap_zoom; }
void set_minimap_zoom(int zoom) { port_automap.minimap_zoom = zoom; }
int get_minimap_opacity() { return port_automap.opacity; }
void set_minimap_opacity(int percent) { port_automap.opacity = percent; }
int get_minimap_name() { return port_automap.minimap_name; }
void set_minimap_name(int on) { port_automap.minimap_name = on != 0; }
void describe_reach(int hundreds, char *out, size_t size) { std::snprintf(out, size, "%d00", hundreds); }
constexpr Choice corners[] = {{"Top right", 0}, {"Bottom right", 1}, {"Top left", 2}, {"Bottom left", 3}};

const SettingRow interface_rows[] = {
    {"HUD Fade",
     "The gauges, HP and MP and the body figure fade after a few seconds in which nothing they show happens, and come "
     "back on an attack, a shot, a spell, a hit, healing or a change of equipment. Walking and looking about leave "
     "them faded.\nDim: down to a quarter. Hide: gone.",
     RowKind::choice, hud_fades, {}, get_hud_fade, set_hud_fade},
    {"Extended Stats",
     "What the game keeps and never shows. F6 shows a panel of the stats with and without the equipment, the attack "
     "values, the ailments' time left and resistance, and the equipment's wear.\nThe hits dealt and taken show low "
     "on the left, and the health of the creature last hit at the top.",
     RowKind::toggle, off_on, {}, get_extended_stats, set_extended_stats},
    {"Pick-Up Card",
     "An item you hold up to take or put back shows its name, its description and its figures, as the game's menus "
     "show them once you carry it.",
     RowKind::toggle, off_on, {}, get_pickup_card, set_pickup_card},
    {"Automap",
     "A map drawn from the world's own floors and walls, that fills in with what you see as you explore. M shows "
     "the whole of the place you are in, the game held under it: drag or arrows to move, the wheel to zoom, Page Up and "
     "Down for the levels above and below. Click a way into another place to see its map: Backspace goes back, Home to "
     "yours, Tab through them all. A minimap shows the part about you.\nPlaces you have saved, traded, healed or repaired at "
     "are marked, and messages to read where you have been.",
     RowKind::toggle, off_on, {}, get_automap, set_automap},
    {"Minimap", "The part of the map about you, in a corner, while you play.", RowKind::toggle, off_on, {},
     get_minimap, set_minimap, nullptr, nullptr, nullptr, automap_on},
    {"Minimap Corner", "Where the minimap sits.", RowKind::choice, corners, {}, get_minimap_corner,
     set_minimap_corner, nullptr, nullptr, nullptr, automap_on},
    {"Minimap Size", "The minimap's side, a share of the picture's height.", RowKind::number, {}, {10, 45, 5},
     get_minimap_size, set_minimap_size, nullptr, describe_percent, nullptr, automap_on},
    {"Minimap Reach", "How far from you to the minimap's edge, in the game's units.",
     RowKind::number, {}, {20, 120, 10}, get_minimap_zoom, set_minimap_zoom, nullptr, describe_reach, nullptr,
     automap_on},
    {"Minimap Opacity", "How much of the game shows through the minimap.", RowKind::number, {}, {20, 100, 10},
     get_minimap_opacity, set_minimap_opacity, nullptr, describe_percent, nullptr, automap_on},
    {"Minimap Name", "The name of the place you are in, along the minimap's foot.", RowKind::toggle, off_on, {},
     get_minimap_name, set_minimap_name, nullptr, nullptr, nullptr, automap_on},
};

// ---- Sound (port/include/port/volume.h), as Holyland's Audio rows with a volume for each line -----------------------

template <int Volume> int get_volume() { return port_volumes.percent[Volume]; }
template <int Volume> void set_volume(int percent) { port_volume_set(Volume, percent); }
int get_mute() { return port_volumes.mute; }
void set_mute(int on) { port_volume_set_mute(on); }

constexpr NumberRange volume_range = {0, PORT_VOLUME_MOST, PORT_VOLUME_STEP};
#define SOUND_HELD_NOTE                                                                                                \
    "\nWhile this menu holds the game only its own sounds play: the rest is heard at the new volume once it closes "  \
    "(or at once, with Gameplay's Pause While Open off)."

const SettingRow sound_rows[] = {
    {"Master Volume",
     "Everything the game plays: music, sound effects, movies and this menu's sounds.\nEach volume below is a part "
     "of this one.",
     RowKind::number, {}, volume_range, get_volume<PORT_VOLUME_MASTER>, set_volume<PORT_VOLUME_MASTER>, nullptr,
     describe_percent},
    {"Mute", "No sound at all; the volumes are kept for when it is turned off again.", RowKind::toggle, off_on, {},
     get_mute, set_mute},
    {"Volumes", "", RowKind::heading},
    {"Music and Movies",
     "The music streamed from the disc (the title screen's among it) and the movies' sound." SOUND_HELD_NOTE,
     RowKind::number, {}, volume_range, get_volume<PORT_VOLUME_MUSIC>, set_volume<PORT_VOLUME_MUSIC>, nullptr,
     describe_percent},
    {"Area Music", "The music each area plays as you walk it." SOUND_HELD_NOTE, RowKind::number, {}, volume_range,
     get_volume<PORT_VOLUME_AREA_MUSIC>, set_volume<PORT_VOLUME_AREA_MUSIC>, nullptr, describe_percent},
    {"Sound Effects", "The game's sound effects: blows, spells, creatures, doors." SOUND_HELD_NOTE,
     RowKind::number, {}, volume_range, get_volume<PORT_VOLUME_EFFECTS>, set_volume<PORT_VOLUME_EFFECTS>, nullptr,
     describe_percent},
    {"Footsteps", "Your own footsteps. A part of Sound Effects." SOUND_HELD_NOTE, RowKind::number, {}, volume_range,
     get_volume<PORT_VOLUME_FOOTSTEPS>, set_volume<PORT_VOLUME_FOOTSTEPS>, nullptr, describe_percent},
    {"Low Health Heartbeat",
     "The heartbeat at 30% HP or less. A part of Sound Effects. The controller's vibration stays." SOUND_HELD_NOTE,
     RowKind::number, {}, volume_range, get_volume<PORT_VOLUME_HEARTBEAT>, set_volume<PORT_VOLUME_HEARTBEAT>, nullptr,
     describe_percent},
    {"Menu Sounds", "This menu's own sounds: moving, choosing, backing out.", RowKind::number, {}, volume_range,
     get_volume<PORT_VOLUME_MENU>, set_volume<PORT_VOLUME_MENU>, nullptr, describe_percent},
};
#undef SOUND_HELD_NOTE

// ---- Controls -------------------------------------------------------------------------------------------------------
// The controls table's own settings (port/include/port/controls.h), as Holyland's Controls rows: each row changes a
// copy of the table in use and sets it

PortControls controls_now() { return *port_controls(); }
int get_invert_stick_x() { return port_controls()->invert_stick_x; }
void set_invert_stick_x(int on) {
    PortControls c = controls_now();
    c.invert_stick_x = on;
    port_controls_set(&c);
}
int get_invert_stick_y() { return port_controls()->invert_stick_y; }
void set_invert_stick_y(int on) {
    PortControls c = controls_now();
    c.invert_stick_y = on;
    port_controls_set(&c);
}
// (in percent of the game's speed)
constexpr Choice stick_turn_speeds[] = {{"0.5x", 50}, {"0.75x", 75}, {"1x (the PS2's)", 100}, {"1.5x", 150},
                                        {"2x", 200}, {"2.5x", 250}, {"3x", 300}};
int get_stick_turn_speed() { return port_controls()->stick_turn_speed; }
void set_stick_turn_speed(int percent) {
    PortControls c = controls_now();
    c.stick_turn_speed = percent;
    port_controls_set(&c);
}
int get_trigger_press() { return port_controls()->trigger_press; }
void set_trigger_press(int percent) {
    PortControls c = controls_now();
    c.trigger_press = percent;
    port_controls_set(&c);
}
int get_mouse_look() { return port_controls()->mouse_look; }
void set_mouse_look(int on) {
    PortControls c = controls_now();
    c.mouse_look = on;
    port_controls_set(&c);
}
bool mouse_look_on() { return port_controls()->mouse_look != 0; }
// (the sensitivity in percent of the default, 1.0)
int get_sensitivity() { return int(std::lround(port_controls()->mouse_sensitivity * 100.0)); }
void set_sensitivity(int percent) {
    PortControls c = controls_now();
    c.mouse_sensitivity = percent / 100.0;
    port_controls_set(&c);
}
int get_invert_y() { return port_controls()->invert_y; }
void set_invert_y(int on) {
    PortControls c = controls_now();
    c.invert_y = on;
    port_controls_set(&c);
}

int get_mouse_lead() { return port_controls()->mouse_lead; }
void set_mouse_lead(int on) {
    PortControls c = controls_now();
    c.mouse_lead = on;
    port_controls_set(&c);
}

bool mouse_in_menus_on() { return port_controls()->menu_mouse != 0; }
int get_stat_tips() { return port_controls()->stat_tips; }
void set_stat_tips(int on) {
    PortControls c = controls_now();
    c.stat_tips = on;
    port_controls_set(&c);
}
int get_menu_mouse() { return port_controls()->menu_mouse; }
void set_menu_mouse(int on) {
    PortControls c = controls_now();
    c.menu_mouse = on;
    port_controls_set(&c);
}

constexpr Choice confirm_buttons[] = {{"Circle / B", PORT_CONFIRM_CIRCLE}, {"Cross / A", PORT_CONFIRM_CROSS}};
int get_confirm_button() { return port_controls()->confirm_button; }
void set_confirm_button(int button) {
    PortControls c = controls_now();
    port_controls_set_confirm(&c, button);
    port_controls_set(&c);
}

const SettingRow controls_rows[] = {
    {"Controller", "", RowKind::heading},
    {"Confirm Button",
     "The controller's button for OK in the game's menus, and to talk, open and take in play. The other one cancels, "
     "and opens the status menu. The game's prompts follow.\n"
     "Circle / B: the right button, as the game was made.\n"
     "Cross / A: the bottom button, as in most western games.\nThe keyboard and this menu stay as they are.",
     RowKind::choice,
     confirm_buttons,
     {},
     get_confirm_button,
     set_confirm_button},
    {"Invert Right Stick X",
     "Pushing the right stick left turns right.",
     RowKind::toggle,
     off_on,
     {},
     get_invert_stick_x,
     set_invert_stick_x},
    {"Invert Right Stick Y",
     "Pushing the right stick up looks down.",
     RowKind::toggle,
     off_on,
     {},
     get_invert_stick_y,
     set_invert_stick_y},
    {"Stick Turn Speed",
     "How fast a stick turns you and looks up and down. Keys, buttons and the mouse are not changed.",
     RowKind::choice,
     stick_turn_speeds,
     {},
     get_stick_turn_speed,
     set_stick_turn_speed},
    {"Trigger Press Point",
     "How far the triggers are pulled before they press, when bound as buttons. Lower presses sooner.",
     RowKind::number,
     {},
     {PORT_TRIGGER_PRESS_MIN, PORT_TRIGGER_PRESS_MAX, 5},
     get_trigger_press,
     set_trigger_press,
     nullptr,
     describe_percent},
    {"Mouse", "", RowKind::heading},
    {"Mouse Look",
     "In play the window holds the mouse, and moving it turns you and looks up and down. Off: the mouse is the "
     "desktop's.",
     RowKind::toggle,
     off_on,
     {},
     get_mouse_look,
     set_mouse_look},
    {"Mouse Sensitivity",
     "How far a move of the mouse turns you. At 100% a pixel is 0.15 degrees.",
     RowKind::number,
     {},
     {25, 400, 5},
     get_sensitivity,
     set_sensitivity,
     nullptr,
     describe_percent,
     nullptr,
     mouse_look_on},
    {"Invert Y Axis",
     "Moving the mouse up looks down.",
     RowKind::toggle,
     off_on,
     {},
     get_invert_y,
     set_invert_y,
     nullptr,
     nullptr,
     nullptr,
     mouse_look_on},
    {"Low-Latency Mouse Look",
     "Frames between the game's show the mouse's turn as soon as it is read. Off: the turn waits for the game's next "
     "frame. Needs a frame rate of 60 or more.",
     RowKind::toggle,
     off_on,
     {},
     get_mouse_lead,
     set_mouse_lead,
     nullptr,
     nullptr,
     nullptr,
     mouse_look_on},
    {"Mouse in Menus",
     "In the game's menus the pointer chooses what it is over, a click confirms it and the wheel scrolls. A right click "
     "goes back. Off: a left click anywhere confirms.",
     RowKind::toggle,
     off_on,
     {},
     get_menu_mouse,
     set_menu_mouse},
    {"Stat Tooltips",
     "In the game's menus, the pointer held on a stat shows what the stat does. Needs Mouse in Menus.",
     RowKind::toggle,
     off_on,
     {},
     get_stat_tips,
     set_stat_tips,
     nullptr,
     nullptr,
     nullptr,
     mouse_in_menus_on},
};

// ---- Key Bindings ---------------------------------------------------------------------------------------------------
// The play actions' preset, Reset to Defaults, then a row for each action (port/include/port/controls.h) under a
// heading for each group: made from the action list, so a new action is a new row

#define SLOTS_HELP                                                                                                     \
    "\nEach action has four slots: two keys, mouse buttons or wheel turns, then two controller buttons, triggers or "   \
    "sticks. Left and Right choose the slot; Enter waits for the next key or button pressed (a stick: pushed most of "  \
    "the way; F1 or five seconds stop the waiting); Delete, or the button below, empties it."
constexpr const char *BINDING_HELP = "Works anywhere, in play and in menus." SLOTS_HELP;
constexpr const char *PLAY_BINDING_HELP = "Works in play only." SLOTS_HELP;
#define SIDE_HELP " In menus: moves left, or to the page before." SLOTS_HELP
#define OTHER_SIDE_HELP " In menus: moves right, or to the next page." SLOTS_HELP

// What an action does, where its group's help does not say it
constexpr struct {
    int action;
    const char *help;
} action_helps[] = {
    {ACTION_WALK_FORWARD, "In play: walk forward. In menus: moves up." SLOTS_HELP},
    {ACTION_WALK_BACK, "In play: walk back. In menus: moves down." SLOTS_HELP},
    {ACTION_AUTO_WALK, "In play: a press walks on by itself, the next one stops." SLOTS_HELP},
    {ACTION_TURN_LEFT, "In play: turn left." SIDE_HELP},
    {ACTION_TURN_RIGHT, "In play: turn right." OTHER_SIDE_HELP},
    {ACTION_STRAFE_LEFT, "In play: step left." SIDE_HELP},
    {ACTION_STRAFE_RIGHT, "In play: step right." OTHER_SIDE_HELP},
    {ACTION_LEVEL_VIEW, "In play: bring the view back level." SLOTS_HELP},
    {ACTION_FIRE, "In play: raise and fire a gun, draw and loose a bow." SLOTS_HELP},
    {ACTION_LOWER_WEAPON, "In play: put the gun or bow away." SLOTS_HELP},
    {ACTION_MAGIC, "In play: cast the magic you have set." SLOTS_HELP},
    {ACTION_SWITCH_HANDS, "In play: change between the right and the left hand." SLOTS_HELP},
    {ACTION_INTERACT, "In play: talk, open, climb, take. In menus and messages: confirm. Enter and the left mouse "
                      "button always confirm there too." SLOTS_HELP},
    {ACTION_STATUS_MENU, "In play: open the status menu, put an item back. In menus: go back. Escape and the right "
                         "mouse button always go back there too." SLOTS_HELP},
    {ACTION_USE_ITEM, "In play: use the shortcut item. At the title: start." SLOTS_HELP},
    {ACTION_PAUSE_MENU, "In play: pause the game. On the pause screen: go on playing." SLOTS_HELP},
    {ACTION_ITEM_GUIDE, "In the equipment and shop menus: read about the item, or go back to the list." SLOTS_HELP},
    {ACTION_ITEM_DATA, "In the equipment and shop menus: show or hide the item's numbers." SLOTS_HELP},
};

const char *binding_help(int action, const char *group) {
    for (const auto &h : action_helps) {
        if (h.action == action) {
            return h.help;
        }
    }
    return group;
}

// The play actions' presets: the game's six Control Types; Custom once a slot is changed (shown, never chosen)
bool never() { return false; }
const auto play_preset_choices = [] {
    std::array<Choice, PLAY_PRESET_COUNT + 1> choices{};
    for (int preset = 0; preset < PLAY_PRESET_COUNT; preset++) {
        choices[size_t(preset)] = {play_preset_label(preset), preset};
    }
    choices[PLAY_PRESET_COUNT] = {"Custom", -1, never};
    return choices;
}();
int get_play_preset() { return port_controls_preset_of(port_controls()); }
void set_play_preset(int preset) {
    PortControls c = controls_now();
    port_controls_apply_preset(&c, preset);
    port_controls_set(&c);
}
constexpr const char *PLAY_PRESET_HELP =
    "The game's own Control Types, as the play actions' keys and buttons below. Choosing one replaces them; change any "
    "of them after.\n"
    "Type 1: turn with the d-pad and left stick, step aside with the shoulder buttons, look with the triggers, attack "
    "with the right stick, fire by pressing it.\n"
    "Type 2: as Type 1, with turning on the shoulder buttons and stepping aside on the d-pad and left stick.\n"
    "Type 3: turn with the left stick, step aside and look with the right, attack with the shoulder buttons and the "
    "triggers, fire with the right shoulder, lower with the left.\n"
    "Type 4: two sticks, move and step aside with the left, turn and look with the right; attack and fire as Type 3.\n"
    "Reverse: the right stick's looking up and down turned around.\n"
    "On the keyboard all are alike but for A and D, which turn in Types 1 and 3.";

void reset_bindings() {
    const PortControls defaults = port_controls_unchanged(port_controls());
    for (int action = 0; action < ACTION_COUNT; action++) {
        for (int slot = 0; slot < BINDING_SLOTS; slot++) {
            port_controls_set_binding(action, slot, defaults.bindings[action][slot]);
        }
    }
}

const char *listening_note() {
    int action = -1;
    if (port_controls_listening(&action, nullptr) == 0) {
        return nullptr;
    }
    static char text[96];
    std::snprintf(text, sizeof(text), "Waiting for the key or button for %s...", port_controls_action_label(action));
    return text;
}

constexpr struct {
    const char *heading;
    int first, last; // actions, both included
    const char *help;
} binding_groups[] = {
    {"Movement", ACTION_WALK_FORWARD, ACTION_LEVEL_VIEW, PLAY_BINDING_HELP},
    {"Combat", ACTION_ATTACK_UP, ACTION_SWITCH_HANDS, PLAY_BINDING_HELP},
    {"Actions", ACTION_INTERACT, ACTION_PAUSE_MENU, PLAY_BINDING_HELP},
    {"Menus", ACTION_ITEM_GUIDE, ACTION_ITEM_DATA, BINDING_HELP},
    {"The Port's Own", PORT_ACTION_HOST_FIRST, PORT_ACTION_PLAY_FIRST - 1, BINDING_HELP},
};

constexpr size_t BINDING_ROWS = 2 + std::size(binding_groups) + ACTION_COUNT;

std::array<SettingRow, BINDING_ROWS> make_binding_rows() noexcept {
    std::array<SettingRow, BINDING_ROWS> rows{};
    size_t n = 0;
    rows[n++] = {"Control Preset", PLAY_PRESET_HELP, RowKind::choice, play_preset_choices, {}, get_play_preset,
                 set_play_preset};
    rows[n] = {"Reset to Defaults",
               "What you do in play as the preset gives it, and the menus' and the port's own keys as at the first "
               "start.",
               RowKind::action};
    rows[n++].act = reset_bindings;
    for (const auto &group : binding_groups) {
        rows[n++] = {group.heading, "", RowKind::heading};
        for (int action = group.first; action <= group.last; action++) {
            SettingRow &r = rows[n++];
            r = {port_controls_action_label(action), binding_help(action, group.help), RowKind::binding};
            r.note = listening_note;
            r.action = action;
        }
    }
    return rows;
}

const auto binding_rows = make_binding_rows();

// ---- Cheats (port/include/port/cheats.h, teleport.h), as Holyland's -------------------------------------------------

template <PortCheatSwitch Cheat> int get_cheat() { return port_cheat_on(Cheat); }
template <PortCheatSwitch Cheat> void set_cheat(int on) { port_cheat_set(Cheat, on); } // (never saved: one run's)
template <int Gifts> void give() { port_cheat_ask(Gifts); }
int get_crosshair() { return port_options.crosshair; }
void set_crosshair(int crosshair) { port_options.crosshair = crosshair; }
int get_map_items() { return port_automap.cheat_items; }
void set_map_items(int on) { port_automap.cheat_items = on != 0; }
int get_map_mechanisms() { return port_automap.cheat_mechanisms; }
void set_map_mechanisms(int on) { port_automap.cheat_mechanisms = on != 0; }
int get_map_reveal() { return port_automap.cheat_reveal; }
void set_map_reveal(int on) { port_automap.cheat_reveal = on != 0; }
int get_map_enemies() { return port_automap.cheat_enemies; }
void set_map_enemies(int on) { port_automap.cheat_enemies = on != 0; }

int teleport_index = -1; // the map chosen, by its place in the disc's; -1: not yet (the player's own, when first asked)
int teleport_top() { return port_teleport_map_count() - 1; }
int get_teleport_map() {
    if (teleport_index >= 0) {
        return teleport_index;
    }
    const PortPlayerView player = port_dev_player_view();
    teleport_index = 0;
    for (int i = 0; player.present && i < port_teleport_map_count(); i++) {
        if (port_teleport_map(i) == int(player.area_id)) {
            teleport_index = i;
        }
    }
    return teleport_index;
}
void set_teleport_map(int index) { teleport_index = index; }
// the map's number on the row (its name is too long beside the bar), its name under the help
void describe_teleport_map(int index, char *out, size_t size) {
    std::snprintf(out, size, "%d", port_teleport_map(index));
}
const char *teleport_map_name() {
    static std::string name;
    name = automap_area_name(port_teleport_map(get_teleport_map()));
    return name.c_str();
}
void teleport_go() { port_teleport_request(port_teleport_map(get_teleport_map())); }

#define GIFT_HELP "\nGiven once you are in play (not in a menu, a message or an event). A save made after keeps it."

const SettingRow cheats_rows[] = {
    {"Invincible",
     "Nothing takes your HP and no ailment catches you. Falling out of the world still kills.\nOff again at the next "
     "start.",
     RowKind::toggle, off_on, {}, get_cheat<PORT_CHEAT_INVINCIBLE>, set_cheat<PORT_CHEAT_INVINCIBLE>},
    {"Enemies Ignore You",
     "No creature notices you, near or far, even when hit. One in the middle of a blow finishes it.\nOff again at the "
     "next start.",
     RowKind::toggle, off_on, {}, get_cheat<PORT_CHEAT_ENEMIES_IGNORE>, set_cheat<PORT_CHEAT_ENEMIES_IGNORE>},
    {"No Weight Limit",
     "What you carry never slows or hurts you. Everything counts, worn or not, so turn this on before taking all the "
     "weapons and armour below.\nOff again at the next start.",
     RowKind::toggle, off_on, {}, get_cheat<PORT_CHEAT_NO_WEIGHT_LIMIT>, set_cheat<PORT_CHEAT_NO_WEIGHT_LIMIT>},
    {"Crosshair",
     "Laser With Guns Raised: a beam from under the barrel of the gun or crossbow you hold up, to where its shot "
     "will hit. A bow has the crosshair.\nAlways: the game's own crosshair, which it leaves off, in the middle of the "
     "picture, with any weapon or none.",
     RowKind::choice, crosshairs, {}, get_crosshair, set_crosshair},
    {"Map", "", RowKind::heading},
    {"Items on Map",
     "The map also shows, where you have been (with Whole Map, everywhere), what lies there to take: items, remains "
     "to search and things that hold an item.\nNeeds Interface's Automap.",
     RowKind::toggle, off_on, {}, get_map_items, set_map_items, nullptr, nullptr, nullptr, automap_on},
    {"Mechanisms on Map",
     "The map also shows, where you have been (with Whole Map, everywhere), what can be worked: doors, levers, "
     "switches and the like, and the places to save, trade, heal and repair that you have not used yet.\nNeeds "
     "Interface's Automap.",
     RowKind::toggle, off_on, {}, get_map_mechanisms, set_map_mechanisms, nullptr, nullptr, nullptr, automap_on},
    {"Enemies on Map",
     "The map also shows, where you have been (with Whole Map, everywhere), the enemies that live there, where they "
     "are as they move, and a faint ring where more may still appear, until those are killed too. (People who mean you no harm are on the map "
     "without this.)\nNeeds Interface's Automap.",
     RowKind::toggle, off_on, {}, get_map_enemies, set_map_enemies, nullptr, nullptr, nullptr, automap_on},
    {"Whole Map",
     "Every place of the game has its map from the start, whole, been there or not, with the spots to save, trade, "
     "heal and repair. What you have really seen is kept, and is all that shows again once this is off.\nNeeds Interface's Automap.",
     RowKind::toggle, off_on, {}, get_map_reveal, set_map_reveal, nullptr, nullptr, nullptr, automap_on},
    {"Teleport", "", RowKind::heading},
    {"Map Number", "The map to go to. Several maps can share a place's name.", RowKind::number, {}, {0, 0, 1},
     get_teleport_map, set_teleport_map, nullptr, describe_teleport_map, nullptr, nullptr, teleport_map_name, -1,
     teleport_top},
    {"Go There", "Puts you at the start of that map once you are in play, and keeps your progress.", RowKind::action,
     {}, {}, nullptr, nullptr, teleport_go, nullptr, nullptr, nullptr, teleport_map_name},
    {"Give", "", RowKind::heading},
    {"All Weapons and Armour",
     "One of every weapon, piece of armour, bracelet, amulet and ring you do not have, the rings with their spells. "
     "Guns come loaded.\nTogether they weigh far more than anyone can carry: see No Weight Limit." GIFT_HELP,
     RowKind::action, {}, {}, nullptr, nullptr, give<PORT_CHEAT_GIVE_EQUIPMENT>, nullptr, nullptr, nullptr,
     port_cheat_message},
    {"All Items",
     "As many of each item and kind of ammunition as the game lets you carry, Cunes and Soul Pots too. No keys or "
     "other things the story hands you." GIFT_HELP,
     RowKind::action, {}, {}, nullptr, nullptr, give<PORT_CHEAT_GIVE_ITEMS>, nullptr, nullptr, nullptr,
     port_cheat_message},
    {"Max Stats", "Every stat at 999, the game's own most, and HP and MP full." GIFT_HELP, RowKind::action, {}, {},
     nullptr, nullptr, give<PORT_CHEAT_GIVE_STATS>, nullptr, nullptr, nullptr, port_cheat_message},
    {"Everything", "The three above at once." GIFT_HELP, RowKind::action, {}, {}, nullptr, nullptr,
     give<PORT_CHEAT_GIVE_ALL>, nullptr, nullptr, nullptr, port_cheat_message},
};

// ---- Quit -----------------------------------------------------------------------------------------------------------
// (a section of its own, the last: easy to find, and never a press away from a setting)

const SettingRow quit_rows[] = {
    {"Quit to Desktop", "Closes Citadel. Play since your last save is lost.", RowKind::action, {}, {}, nullptr, nullptr,
     port_window_ask_quit},
};

const SettingTab tabs[] = {
    {"display", "Display", display_rows},        {"graphics", "Graphics", graphics_rows},
    {"interface", "Interface", interface_rows},  {"sound", "Sound", sound_rows},
    {"controls", "Controls", controls_rows},
    {"bindings", "Key Bindings", binding_rows},  {"gameplay", "Gameplay", gameplay_rows},
    {"cheats", "Cheats", cheats_rows},
    {"report", "Report a Problem", report_rows}, {"quit", "Quit", quit_rows},
};

} // namespace

std::span<const SettingTab> setting_tabs() { return tabs; }

void save_rows_opened() { read_slots(); }

bool take_setup_request() {
    const bool asked = setup_asked;
    setup_asked = false;
    return asked;
}

const SettingRow *find_setting_row(std::string_view tab_id, std::string_view label) {
    for (const SettingTab &tab : tabs) {
        if (tab_id != tab.id) {
            continue;
        }
        for (const SettingRow &row : tab.rows) {
            if (row.kind != RowKind::heading && label == row.label) {
                return &row;
            }
        }
    }
    return nullptr;
}

// ---- The shown tabs' shown rows -------------------------------------------------------------------------------------
namespace {

bool tab_shown(const SettingTab &t) { return t.shown == nullptr || t.shown(); }

bool row_shown(const SettingRow &r) { return r.shown == nullptr || r.shown(); }

// The shown tab at that place among the shown, or nullptr
const SettingTab *shown_tab(int tab) {
    for (const SettingTab &t : tabs) {
        if (tab_shown(t) && tab-- == 0) {
            return &t;
        }
    }
    return nullptr;
}

// The shown row at that place among the tab's shown, or nullptr
const SettingRow *shown_row(int tab, int row) {
    const SettingTab *t = shown_tab(tab);
    if (t == nullptr) {
        return nullptr;
    }
    for (const SettingRow &r : t->rows) {
        if (row_shown(r) && row-- == 0) {
            return &r;
        }
    }
    return nullptr;
}

const SettingRow empty_row = {"", "", RowKind::heading};

} // namespace

int SettingsRows::tab_count() const {
    int count = 0;
    for (const SettingTab &t : tabs) {
        count += tab_shown(t) ? 1 : 0;
    }
    return count;
}

int SettingsRows::row_count(int tab) const {
    const SettingTab *t = shown_tab(tab);
    int count = 0;
    for (size_t i = 0; t != nullptr && i < t->rows.size(); i++) {
        count += row_shown(t->rows[i]) ? 1 : 0;
    }
    return count;
}

RowShape SettingsRows::shape(int tab, int row) const { return row_shape(this->row(tab, row)); }

void SettingsRows::choose(int tab, int row, int choice) { row_choose(this->row(tab, row), choice); }

void SettingsRows::step(int tab, int row, int delta) { row_step(this->row(tab, row), delta); }

void SettingsRows::activate(int tab, int row) { row_activate(this->row(tab, row)); }

void SettingsRows::listen(int tab, int row, int slot) {
    const SettingRow &r = this->row(tab, row);
    if (r.kind == RowKind::binding) {
        port_controls_listen(r.action, slot);
    }
}

void SettingsRows::clear(int tab, int row, int slot) {
    const SettingRow &r = this->row(tab, row);
    if (r.kind == RowKind::binding) {
        port_controls_set_binding(r.action, slot, BINDING_NONE);
    }
}

std::string SettingsRows::slot_text(int tab, int row, int slot) const {
    return row_slot_text(this->row(tab, row), slot);
}

bool SettingsRows::slot_listening(int tab, int row, int slot) const {
    return row_slot_listening(this->row(tab, row), slot);
}

std::string SettingsRows::slot_rml(int tab, int row, int slot) const {
    const SettingRow &r = this->row(tab, row);
    if (r.kind != RowKind::binding || r.action < 0 || r.action >= ACTION_COUNT || slot < 0 || slot >= BINDING_SLOTS) {
        return {};
    }
    const int binding = port_controls()->bindings[r.action][slot];
    const std::optional<PadButton> button = pad_button_of_binding(binding);
    if (button) {
        return pad_glyph_rml(pad_family_, *button);
    }
    if (BINDING_KIND(binding) != BINDING_KEY && BINDING_KIND(binding) != BINDING_MOUSE) {
        return {}; // (none, or a button with no picture: its words)
    }
    char label[64] = "";
    port_controls_binding_label(binding, label, sizeof(label));
    return key_glyph_rml(label); // (as Holyland's)
}

bool SettingsRows::choice_enabled(int tab, int row, int choice) const {
    return row_choice_enabled(this->row(tab, row), choice);
}

const SettingRow &SettingsRows::row(int tab, int row) const {
    const SettingRow *r = shown_row(tab, row);
    return r != nullptr ? *r : empty_row;
}

std::string SettingsRows::value_text(int tab, int row) const { return row_value_text(this->row(tab, row)); }

float SettingsRows::number_fraction(int tab, int row) const { return row_number_fraction(this->row(tab, row)); }

const SettingTab &SettingsRows::tab(int tab) const {
    static const SettingTab none = {"", "", {}};
    const SettingTab *t = shown_tab(tab);
    return t != nullptr ? *t : none;
}

int SettingsRows::tab_of(const char *id) const {
    for (int i = 0; i < tab_count(); i++) {
        if (std::strcmp(tab(i).id, id) == 0) {
            return i;
        }
    }
    return -1;
}

} // namespace ui
