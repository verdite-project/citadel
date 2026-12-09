// Extended stats' text (port/ui/stats_text.cpp): item names the font can draw, frames as time, the panel's lines
// (a bonus marked, an ailment running, worn equipment warned), the hit log and the creature's bar.
#include "stats_text.hpp"

#include <cstdio>
#include <string>

using namespace ui;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

bool contains(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

void names_and_times() {
    CHECK(stats_item_name(12, "Short Sword") == "Short Sword");
    CHECK(stats_item_name(12, "\x83\x56\x83\x87") == "Item 12"); // (Shift-JIS)
    CHECK(stats_item_name(7, "") == "Item 7");
    CHECK(stats_item_name(7, nullptr) == "Item 7");
    CHECK(stats_frames_text(30) == "1 s");
    CHECK(stats_frames_text(31) == "2 s");
    CHECK(stats_frames_text(0) == "0 s");
    CHECK(stats_frames_text(30 * 125) == "2:05");
}

void panel() {
    PortStatsSnapshot s{};
    CHECK(contains(stats_panel_rml(s), "No game"));
    s.valid = 1;
    s.base[2] = 40;
    s.stats[2] = 45;
    s.attack[0] = 123;
    s.weight = 125;
    s.weight_limit = 100;
    s.ailments[0] = {2, 90, 0, 25};
    s.ailments[1] = {0, 0, 60, 100};
    s.items[0] = {5, "Sword <of> & Co", 10, 100, 3};
    s.items[2] = {9, "Hood", 80, 100, 0};
    const std::string page = stats_panel_rml(s);
    CHECK(contains(page, "<name>Strength</name><v>40</v><v>45</v><v>+5</v>"));
    CHECK(contains(page, "<name>Slash</name><v>123</v>"));
    CHECK(contains(page, "<line class=\"warn\"><name>Weight</name><v>12.5 / 10.0</v>"));
    CHECK(contains(page, "<line class=\"warn\"><name>Poison</name><v>Lv 2, 3 s</v><v>-</v><v>25%</v>"));
    CHECK(contains(page, "<name>Paralyze</name><v>-</v><v>2 s</v><v>100%</v>"));
    CHECK(contains(page, "<v class=\"wide\">Sword &lt;of&gt; &amp; Co</v>"));
    CHECK(contains(page, "<line class=\"warn\"><name>Right hand</name>")); // (10 of 100: under a fifth)
    CHECK(contains(page, "<line class=\"\"><name>Head</name><v class=\"wide\">Hood</v><v>80 / 100</v>"));
    CHECK(contains(page, "<line class=\"off\"><name>Left hand</name><v>-</v>"));
}

void hits() {
    const PortStatsHit list[] = {{PORT_STATS_HIT_DEALT, 34, 66, 100, 0, 10, 7},
                                 {PORT_STATS_HIT_TAKEN, 12, 500, 628, 0, 12, 0},
                                 {PORT_STATS_HIT_DEALT, 70, 0, 100, 1, 14, 7}};
    const std::string log = stats_hit_log_rml(list);
    CHECK(contains(log, "<hit class=\"dealt\">Hit 34<left>66 / 100</left></hit>"));
    CHECK(contains(log, "<hit class=\"taken\">Took 12<left>500 / 628</left></hit>"));
    CHECK(contains(log, "<killed>killed</killed>"));
    CHECK(stats_hit_log_rml({}).empty());
    CHECK(contains(stats_target_rml(list[0]), "width: 66.0%"));
    CHECK(contains(stats_target_rml(list[0]), "<numbers>66 / 100</numbers>"));
    CHECK(contains(stats_target_rml(list[2]), "width: 0.0%"));
    const PortStatsHit odd = {PORT_STATS_HIT_DEALT, 5, 50, 0, 0, 1, 1}; // (no most: no division by zero)
    CHECK(contains(stats_target_rml(odd), "width: 100.0%"));
}

} // namespace

int main() {
    names_and_times();
    panel();
    hits();
    if (failures != 0) {
        std::printf("ui_stats: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_stats: all passed\n");
    return 0;
}
