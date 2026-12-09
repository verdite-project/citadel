// The problem report (port/include/port/problem_report.h), as Holyland's: taken on the game's thread, zipped on a
// thread of its own ("problem report"), the issue form and the folder opened back on the game's thread at a vblank.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "pc_facts.hpp"
#include "report_bundle.hpp"
#include "report_text.hpp"
#include "system_facts.hpp"

extern "C" {
#include "port/gs_backend.h"
#include "port/log_ring.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/png.h"
#include "port/problem_report.h"
#include "port/settings.h"
#include "port/thread_name.h"
#include "port/window.h"
}

namespace fs = std::filesystem;

namespace {

constexpr const char *kRepository = "verdite-project/citadel";
constexpr std::size_t kLinkBytes = 8000;        // GitHub refuses a much longer link
constexpr std::size_t kLogHeadLines = 300;      // a log file's start: the build, the GPU, the options
constexpr std::size_t kLogTailBytes = 3u << 20; // and its end: what happened last
constexpr auto kPlaceWait = std::chrono::milliseconds(1000); // a frame of play comes within a tenth of a second
constexpr double kWorkingNoticeS = 30.0; // shown until the report's end takes its place
constexpr double kDoneNoticeS = 15.0;

constexpr const char *kReadme =
    "A Citadel problem report (made by the developer menu's Report a Problem).\n\n"
    "system.txt        the build, the system, the CPU, memory, the GPU, displays, window, sound, controllers\n"
    "game.txt          the run: where in the game, how long, the options; and what the report could not take\n"
    "settings.json     the settings file\n"
    "environment.txt   the command line and the variables that change the game, SDL or the GPU's driver\n"
    "logs/game.log     this run's log\n"
    "screenshot.png    the last picture shown\n"
    "saves/            the memory card's saves and the quick saves\n\n"
    "The home folder, the user's and the computer's names and e-mail addresses are taken out of the texts.\n";

// What the game's thread took, for the report's thread (its own copy: nothing in it is shared)
struct Taken {
    std::string stamp;
    fs::path reports, parts;
    std::string notes; // game.txt's lines about what could not be taken
    std::string system, run, environment, log_text;
    std::vector<report::Redaction> words;
    fs::path settings, game_log, saves_folder, quick_folder;
    bool screenshot = false;
};

// What the report's thread gives back, for the game's thread to open
struct Made {
    std::string message;
    std::string form_url, folder_url; // empty: nothing to open
};

// Shared by the game's thread and the report's, under lock
struct State {
    std::mutex lock;
    bool busy = false;
    bool wants_place = false;
    std::optional<PortQuickInfo> place;
    std::optional<Made> made;
    std::string message;
    std::thread worker; // (the game's thread's: started and joined there)
};

State state;

// ---- The game's thread ------------------------------------------------------------------------------------------

// The port's own lines kept in memory (port/include/port/log_ring.h): its first ones, then its last; each once
std::string ring_log() {
    std::string out;
    const std::uint64_t dropped = log_ring_total() - log_ring_count(); // (the lines before the ring's oldest)
    const std::size_t head = dropped < log_ring_first_count() ? std::size_t(dropped) : log_ring_first_count();
    for (std::size_t i = 0; i < head; i++) {
        out += log_ring_first_line(i);
        out += '\n';
    }
    if (dropped > head) {
        out += "... (" + std::to_string(dropped - head) + " lines left out)\n";
    }
    for (std::size_t i = 0; i < log_ring_count(); i++) {
        out += log_ring_line(i);
        out += '\n';
    }
    return out;
}

// The picture last shown, as a PNG in the parts folder; false (and why in notes) when there is none
bool take_screenshot(const fs::path &parts, std::string &notes) {
    const PortGsFrame *picture = port_window_picture();
    if (picture == nullptr || picture->rgba == nullptr || picture->width == 0 || picture->height == 0) {
        notes += "No screenshot: no picture shown (no window, or none yet)\n";
        return false;
    }
    if (!port_png_write((parts / "screenshot.png").string().c_str(), picture->rgba, picture->width,
                        picture->height)) {
        notes += "No screenshot: it could not be written\n";
        return false;
    }
    return true;
}

Taken take() {
    Taken t;
    t.stamp = report::report_timestamp();
    t.reports = fs::path(port_data_dir()) / "reports";
    t.parts = t.reports / ("citadel-report-" + t.stamp + ".parts");
    std::error_code error;
    fs::create_directories(t.parts, error);
    if (error) {
        t.notes += "No screenshot: " + t.parts.string() + " could not be made\n";
    } else {
        t.screenshot = take_screenshot(t.parts, t.notes);
    }
    t.system = report::system_facts();
    t.run = report::run_facts();
    t.environment = report::environment_facts(report::this_command_line());
    t.words = report::private_words();
    t.settings = port_settings_path();
    const char *log = std::getenv("STA_GAME_LOG"); // (a file the game's output goes to, from whoever started it)
    if (log != nullptr && log[0] != '\0') {
        t.game_log = log;
    } else {
        t.log_text = ring_log();
        t.notes += "The log is the port's own lines only (the renderers' are not kept): for the whole log, send the "
                   "game's output to a file and name it in STA_GAME_LOG\n";
    }
    t.saves_folder = port_options.saves != nullptr ? port_options.saves : port_saves_dir();
    t.quick_folder = fs::path(port_data_dir()) / "quicksaves";
    return t;
}

// ---- The report's thread ------------------------------------------------------------------------------------------

// The form's "Where in the game": the area, the place, the player's health; or why there is none
std::string where_in_game() {
    const auto until = std::chrono::steady_clock::now() + kPlaceWait;
    std::optional<PortQuickInfo> place;
    while (std::chrono::steady_clock::now() < until) {
        {
            std::lock_guard<std::mutex> hold(state.lock);
            place = state.place;
        }
        if (place) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    {
        std::lock_guard<std::mutex> hold(state.lock);
        state.wants_place = false;
    }
    if (!place) {
        return "Not in play (the title screen, a menu, a message, an event or a movie)";
    }
    char line[256];
    std::snprintf(line, sizeof(line), "Area %d, at %.0f, %.0f, %.0f. HP %d/%d, MP %d/%d", int(place->area),
                  double(place->position[0]), double(place->position[1]), double(place->position[2]),
                  int(place->hp), int(place->hp_max), int(place->mp), int(place->mp_max));
    return line;
}

report::ReportBundle gather(const Taken &t, const std::string &where) {
    std::string notes = t.notes;
    report::ReportBundle bundle(t.words);
    bundle.add_text("README.txt", kReadme);
    bundle.add_text("system.txt", t.system);
    bundle.add_text("environment.txt", t.environment);
    if (auto settings = report::read_text(t.settings)) {
        bundle.add_text("settings.json", *settings);
    } else {
        notes += "No settings.json (none written yet)\n";
    }
    if (!t.game_log.empty()) {
        if (!bundle.add_log("logs/game.log", t.game_log, kLogHeadLines, kLogTailBytes)) {
            notes += "No log: " + t.game_log.string() + " could not be read\n";
        }
    } else {
        bundle.add_text("logs/game.log", t.log_text);
    }
    if (t.screenshot && !bundle.add_file("screenshot.png", t.parts / "screenshot.png")) {
        notes += "No screenshot: it could not be read back\n";
    }
    bundle.add_save_folder("saves/", t.saves_folder);
    bundle.add_save_folder("saves/quicksaves/", t.quick_folder);
    bundle.add_text("game.txt", "Where: " + where + "\n" + t.run +
                                    (notes.empty() ? "" : "\nNot in this report:\n" + notes));
    return bundle;
}

Made make_report(const Taken &t) {
    const auto started = std::chrono::steady_clock::now();
    const std::string where = where_in_game();
    const report::ReportBundle bundle = gather(t, where);
    std::error_code error;
    fs::remove_all(t.parts, error);
    const std::optional<fs::path> zip = bundle.write(t.reports, "citadel-report-" + t.stamp);
    if (!zip) {
        return {"The report could not be saved in " + bundle.redacted(t.reports.string()) + ".", "", ""};
    }
    const std::string details = "Report file: " + zip->filename().string() + "\n\n" + t.system + "\n" + t.run;
    const std::string url =
        report::issue_url({kRepository, "", "", bundle.redacted(where), bundle.redacted(details)}, kLinkBytes);
    std::fprintf(stderr, "[report] made in %.1f s: %s\n",
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(),
                 zip->filename().string().c_str());
    std::string message = "Report saved: " + zip->filename().string() +
                          ". Drag it into the GitHub form in your browser (its folder is open too).";
    if (report::keep_link_instead(*zip, url)) {
        return {message, "", ""};
    }
    return {message, url, report::file_link(zip->parent_path().generic_string())};
}

// (the "problem report" thread)
void report_thread(Taken taken) {
    port_name_thread("problem report");
    Made made = make_report(taken);
    std::lock_guard<std::mutex> hold(state.lock);
    state.made = std::move(made);
}

// The menu's note and the notice over the game (the game's thread)
void say(const std::string &text, double seconds) {
    port_overlay_notice(text.c_str(), seconds); // (and logged)
    std::lock_guard<std::mutex> hold(state.lock);
    state.message = text;
}

// (at exit) a report still being made is let finish: its thread uses what the program's end takes down
void join_at_exit() {
    if (state.worker.joinable()) {
        state.worker.join();
    }
}

} // namespace

extern "C" void port_report_start(void) {
    static bool exit_joins = false;
    {
        std::lock_guard<std::mutex> hold(state.lock);
        if (state.busy) {
            state.message = "A report is already being made.";
            return;
        }
        state.busy = true;
        state.wants_place = true;
        state.place.reset();
        state.made.reset();
    }
    if (!exit_joins) {
        exit_joins = std::atexit(join_at_exit) == 0;
    }
    say("Making a report: a few seconds...", kWorkingNoticeS);
    try {
        state.worker = std::thread(report_thread, take());
    } catch (const std::system_error &e) {
        say(std::string("The report could not start: ") + e.what(), kDoneNoticeS);
        std::lock_guard<std::mutex> hold(state.lock);
        state.busy = false;
        state.wants_place = false;
    }
}

extern "C" const char *port_report_message(void) {
    static std::string shown; // (the game's thread's copy)
    std::lock_guard<std::mutex> hold(state.lock);
    shown = state.message;
    return shown.c_str();
}

extern "C" void port_report_vblank(void) {
    std::optional<Made> made;
    {
        std::lock_guard<std::mutex> hold(state.lock);
        if (!state.made) {
            return;
        }
        made.swap(state.made);
    }
    state.worker.join();
    if (!made->form_url.empty()) {
        port_window_open_url(made->form_url.c_str());
    }
    if (!made->folder_url.empty()) {
        port_window_open_url(made->folder_url.c_str());
    }
    say(made->message, kDoneNoticeS);
    std::lock_guard<std::mutex> hold(state.lock);
    state.busy = false;
}

extern "C" int port_report_wants_place(void) {
    std::lock_guard<std::mutex> hold(state.lock);
    return state.wants_place && !state.place;
}

extern "C" void port_report_place(const PortQuickInfo *now) {
    std::lock_guard<std::mutex> hold(state.lock);
    state.place = *now;
}
