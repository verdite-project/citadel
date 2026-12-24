// Extended stats over the game (stats_overlay.hpp): the panel, the hit log and the creature's bar written from the
// game's state and the hits (stats_text.hpp) a few times a second, shown while there is something to show.
#include "stats_overlay.hpp"

#include <RmlUi/Core.h>

#include <array>
#include <string>

#include "stats_text.hpp"

extern "C" {
#include "port/platform.h"
#include "port/stats.h"
}

namespace ui {
namespace {

constexpr uint64_t READ_EVERY_VBLANKS = 6; // the panel read again ten times a second
constexpr uint64_t LOG_VBLANKS = 300;      // a hit stays in the log 5 s
constexpr int LOG_LINES = 6;
constexpr uint64_t TARGET_VBLANKS = 600; // the creature's bar stays 10 s after its last hit

} // namespace

struct StatsOverlay::State {
    Rml::ElementDocument *document = nullptr;
    bool shown = false;
    uint64_t read_vblank = 0;
    std::string panel, log, target; // as last written
    bool panel_shown = false, log_shown = false, target_shown = false;

    void part(const char *id, std::string &written, std::string now, bool &was_shown, bool show) {
        Rml::Element *element = document->GetElementById(id);
        if (element == nullptr) {
            return;
        }
        if (show && now != written) {
            element->SetInnerRML(now);
            written = std::move(now);
        }
        if (show != was_shown) {
            element->SetClass("shown", show);
            was_shown = show;
        }
    }
};

StatsOverlay::StatsOverlay() : state_(std::make_unique<State>()) {}

StatsOverlay::~StatsOverlay() = default;

bool StatsOverlay::load(Rml::Context &context) {
    state_->document = context.LoadDocument("stats.rml");
    if (state_->document == nullptr) {
        return false;
    }
    state_->document->Hide();
    return true;
}

void StatsOverlay::update() {
    State &s = *state_;
    if (s.document == nullptr) {
        return;
    }
    const uint64_t now = port_vblank_count();
    const bool on = port_options.extended_stats != 0;
    // (a load may put the count back)
    if (on && (now >= s.read_vblank + READ_EVERY_VBLANKS || now < s.read_vblank)) {
        s.read_vblank = now;
        const bool panel = port_stats_panel_open() != 0;
        PortStatsSnapshot snapshot;
        if (panel) {
            port_stats_sample(&snapshot);
        }
        s.part("panel", s.panel, panel ? stats_panel_rml(snapshot) : "", s.panel_shown, panel);
        std::array<PortStatsHit, LOG_LINES> hits{};
        const int count = port_stats_hits(hits.data(), LOG_LINES, now > LOG_VBLANKS ? now - LOG_VBLANKS : 0);
        s.part("log", s.log, stats_hit_log_rml(std::span(hits.data(), size_t(count))), s.log_shown, count > 0);
        PortStatsHit target{};
        const bool has_target = port_stats_target(&target, now, TARGET_VBLANKS) != 0;
        s.part("target", s.target, has_target ? stats_target_rml(target) : "", s.target_shown, has_target);
    }
    const bool show = on && (s.panel_shown || s.log_shown || s.target_shown);
    if (show != s.shown) {
        s.shown = show;
        if (show) {
            s.document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            s.document->Hide();
        }
    }
}

bool StatsOverlay::shown() const { return state_->shown; }

} // namespace ui
