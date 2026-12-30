// What a problem report says about this PC and this run (system_facts.hpp)
#include "system_facts.hpp"

#include <cstdarg>
#include <cstdio>
#include <filesystem>

#include "pc_facts.hpp"

extern "C" {
#include "port/game_speed.h"
#include "port/platform.h"
#include "port/settings.h"
#include "port/version.h"
#include "port/window.h"
}

namespace report {
namespace {

std::string format(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char *fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    return line;
}

std::string build_facts() {
    std::string out = "Citadel: ";
    out += port_version[0] != 0 ? port_version : "a developer's build";
    out += format(" (%s)\n", port_build_rev);
    out += port_build_optimized ? "Build: optimized" : "Build: NOT optimized (a debug build: slow)";
#if defined(__clang__)
    out += format("; clang %s\n", __clang_version__);
#elif defined(__GNUC__)
    out += format("; gcc %s\n", __VERSION__);
#else
    out += "\n";
#endif
    return out;
}

// A fact a line from a C function that writes them into a buffer
template <typename Describe> std::string described(Describe describe) {
    char text[4096];
    describe(text, sizeof(text));
    return text;
}

const char *renderer_name(int renderer) {
    switch (renderer) {
    case PORT_RENDERER_SCENE:
        return "scene";
    case PORT_RENDERER_NATIVE:
        return "native";
    case PORT_RENDERER_GS:
        return "gs (paraLLEl-GS)";
    case PORT_RENDERER_NONE:
        return "none";
    default:
        return "?";
    }
}

std::string disc_name() {
    if (port_options.disc == nullptr) {
        return "none";
    }
    return std::filesystem::path(port_options.disc).filename().string();
}

} // namespace

std::string system_facts() {
    return build_facts() + os_facts() + cpu_facts() + memory_facts() + process_memory_facts("The game") +
           described(port_gs_describe) + described(port_window_facts) + disk_facts(port_data_dir());
}

std::string run_facts() {
    std::string out = format("Running for: %.0f s\nVblanks: %llu\n", port_wall_seconds(),
                             static_cast<unsigned long long>(port_vblank_count()));
    out += "Disc: " + disc_name() + "\n";
    out += format("Renderer: %s, scale %d, native draws %s\n", renderer_name(port_options.renderer), port_options.scale,
                  port_options.native_draw ? "on" : "off");
    if (port_options.renderer == PORT_RENDERER_SCENE) {
        out += format("Draw path: %s\n", port_options.draw_native ? "native" : "ps2");
        if (port_options.render_width) {
            out += format("Fixed raster: %dx%d\n", port_options.render_width, port_options.render_height);
        }
    }
    out += format("Frame rate: %d a second now (asked: %d; -1 the screen's), VSync %s, adaptive sync %s\n",
                  port_gs_frame_rate(), port_options.frame_rate, port_options.vsync ? "on" : "off",
                  port_options.adaptive_sync ? "on" : "off");
    out += format("Game speed: %.2fx (now %.2fx)%s\n",
                  static_cast<double>(port_options.game_speed_q) / PORT_GAME_SPEED_LEAST_Q, port_game_speed_now(),
                  port_options.fast ? ", --fast" : "");
    out += format("Widescreen: %d (HUD %d, menus %d), field of view %d, anti-aliasing %d, anisotropy %d, screen shader %d\n",
                  port_options.widescreen, port_options.widescreen_hud, port_options.widescreen_menus, port_options.fov,
                  port_options.antialias, port_options.anisotropy, port_options.screen_shader);
    return out;
}

} // namespace report
