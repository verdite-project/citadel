// Extended stats' parts as RML (stats_text.hpp): Shadow Tower Abyss's names for its stats, attacks and ailments
// (its own menus' and docs/GAME.md's), the numbers the game keeps.
#include "stats_text.hpp"

#include <cstdio>

#include "rows_rml.hpp" // (rml_escaped)

namespace ui {
namespace {

constexpr const char *stat_names[PORT_STATS_STATS] = {"Stamina", "Vitality",      "Strength",  "Dexterity",
                                                      "Magic",   "Concentration", "Mentality", "Mind"};
constexpr const char *attack_names[PORT_STATS_ATTACKS] = {"Slash", "Break", "Pierce", "Element", "Solvent", "Spirit"};
constexpr const char *ailment_names[PORT_STATS_AILMENTS] = {"Poison",  "Paralyze", "Darkness",
                                                            "Gravity", "Curse",    "Seal"};
constexpr const char *slot_names[PORT_STATS_SLOTS] = {"Right hand", "Left hand", "Head",     "Body",  "Arms",
                                                      "Legs",       "Ring",      "Bracelet", "Amulet"};

std::string number(int value) { return std::to_string(value); }

// "12.5" from tenths
std::string tenths(int value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%d.%d", value / 10, (value < 0 ? -value : value) % 10);
    return text;
}

// One line of the panel: a name and its values, in columns
void line(std::string &out, const char *css_class, std::string_view name, const std::string &a,
          const std::string &b = "", const std::string &c = "") {
    out += "<line class=\"";
    out += css_class;
    out += "\"><name>";
    rml_escaped(out, name);
    out += "</name><v>" + a + "</v><v>" + b + "</v><v>" + c + "</v></line>";
}

void heading(std::string &out, const char *text, const char *a = "", const char *b = "", const char *c = "") {
    out += "<line class=\"heading\"><name>";
    out += text;
    out += std::string("</name><v>") + a + "</v><v>" + b + "</v><v>" + c + "</v></line>";
}

void ailments_rml(std::string &out, const PortStatsSnapshot &s) {
    heading(out, "Ailments", "Now", "Immune", "Resist");
    for (int i = 0; i < PORT_STATS_AILMENTS; i++) {
        const PortStatsAilment &a = s.ailments[i];
        const std::string now = a.level != 0 ? "Lv " + number(a.level) + ", " + stats_frames_text(a.frames) : "-";
        const std::string immune = a.immune_frames > 0 ? stats_frames_text(a.immune_frames) : "-";
        line(out, a.level != 0 ? "warn" : "", ailment_names[i], now, immune, number(a.resist) + "%");
    }
}

void equipment_rml(std::string &out, const PortStatsSnapshot &s) {
    heading(out, "Equipment", "", "", "Wear");
    for (int i = 0; i < PORT_STATS_SLOTS; i++) {
        const PortStatsItem &item = s.items[i];
        if (item.item == 0) {
            line(out, "off", slot_names[i], "-");
            continue;
        }
        std::string name;
        rml_escaped(name, stats_item_name(item.item, item.name));
        const bool worn = item.durability_max > 0 && item.durability * 5 < item.durability_max;
        const std::string wear =
            item.durability_max > 0 ? number(item.durability) + " / " + number(item.durability_max) : "-";
        // (the name across the first two columns)
        out += worn ? "<line class=\"warn\"><name>" : "<line class=\"\"><name>";
        out += slot_names[i];
        out += "</name><v class=\"wide\">" + name + "</v><v>" + wear + "</v></line>";
    }
}

} // namespace

std::string stats_item_name(int item, const char *name) {
    bool plain = name != nullptr && name[0] != 0;
    for (const char *c = name; plain && *c != 0; c++) {
        plain = *c >= 0x20 && *c < 0x7F;
    }
    return plain ? std::string(name) : "Item " + number(item);
}

std::string stats_frames_text(int frames) {
    const int seconds = (frames + PORT_STATS_GAME_FPS - 1) / PORT_STATS_GAME_FPS;
    char text[32];
    if (seconds < 60) {
        std::snprintf(text, sizeof(text), "%d s", seconds);
    } else {
        std::snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
    }
    return text;
}

std::string stats_panel_rml(const PortStatsSnapshot &s) {
    std::string out;
    if (!s.valid) {
        return "<line class=\"off\"><name>No game</name></line>";
    }
    heading(out, "Stats", "Base", "Worn", "");
    for (int i = 0; i < PORT_STATS_STATS; i++) {
        const int bonus = s.stats[i] - s.base[i];
        line(out, "", stat_names[i], number(s.base[i]), number(s.stats[i]),
             bonus > 0   ? "+" + number(bonus)
             : bonus < 0 ? number(bonus)
                         : "");
    }
    heading(out, "Attack");
    for (int i = 0; i < PORT_STATS_ATTACKS; i++) {
        line(out, "", attack_names[i], number(s.attack[i]));
    }
    heading(out, "Body");
    line(out, "", "HP", number(s.hp) + " / " + number(s.hp_max));
    line(out, "", "MP", number(s.mp) + " / " + number(s.mp_max));
    line(out, s.weight > s.weight_limit ? "warn" : "", "Weight", tenths(s.weight) + " / " + tenths(s.weight_limit));
    line(out, "", "Attack lamps", number(s.attack_gauge) + " / " + number(s.attack_gauge_max));
    line(out, "", "Magic lamps", number(s.magic_gauge) + " / " + number(s.magic_gauge_max));
    ailments_rml(out, s);
    equipment_rml(out, s);
    return out;
}

std::string stats_hit_log_rml(std::span<const PortStatsHit> hits) {
    std::string out;
    for (const PortStatsHit &hit : hits) {
        const bool dealt = hit.kind == PORT_STATS_HIT_DEALT;
        out += dealt ? "<hit class=\"dealt\">Hit " : "<hit class=\"taken\">Took ";
        out += number(hit.amount);
        out += "<left>" + number(hit.left) + " / " + number(hit.max) + "</left>";
        out += hit.killed ? "<killed>killed</killed>" : "";
        out += "</hit>";
    }
    return out;
}

std::string stats_target_rml(const PortStatsHit &target) {
    const int max = target.max > 0 ? target.max : 1;
    const int left = target.left < 0 ? 0 : target.left > max ? max : target.left;
    char width[32];
    std::snprintf(width, sizeof(width), "%.1f%%", 100.0 * left / max);
    return std::string("<track><fill style=\"width: ") + width + "\"></fill></track><numbers>" + number(left) + " / " +
           number(target.max) + "</numbers>";
}

} // namespace ui
