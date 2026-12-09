// One setting row's functions (port/ui/setting_row.cpp) and the rows as RML (port/ui/rows_rml.cpp), on stand-in rows:
// a number steps to whole steps and stops at its ends; a choice's text is its label or the row's own; a dimmed choice
// is never chosen; the RML escapes text, marks the focused row with its arrows (dim at the ends), an open list's
// choices, and a disabled row's note in the help.
#include "rows_rml.hpp"
#include "settings_rows.hpp"

#include <cstdio>
#include <cstring>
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

// ---- Stand-in settings ----------------------------------------------------------------------------------------------
int number_value = 75;
int choice_value = 1;
int toggle_value = 0;
int activated = 0;

int get_number() { return number_value; }
void set_number(int v) { number_value = v; }
int get_choice() { return choice_value; }
void set_choice(int v) { choice_value = v; }
int get_toggle() { return toggle_value; }
void set_toggle(int v) { toggle_value = v; }
void act() { activated++; }
bool never() { return false; }
void describe_screen(int value, char *out, size_t size) {
    if (value == -1) {
        std::snprintf(out, size, "Screen's (%d)", 144);
    }
}

const Choice off_on[] = {{"Off", 0}, {"On", 1}};
const Choice shapes[] = {{"4:3", 0}, {"16:9 <wide>", 1}, {"Locked", 2, never}, {"Screen", -1}};

const SettingRow rows[] = {
    {"Field of View", "How wide.\nIn degrees.", RowKind::number, {}, {30, 120, 5}, get_number, set_number},
    {"Shape & Size", "The shape.", RowKind::choice, shapes, {}, get_choice, set_choice, nullptr, describe_screen},
    {"VSync", "Waits.", RowKind::toggle, off_on, {}, get_toggle, set_toggle},
    {"Report", "Makes one.", RowKind::action, {}, {}, nullptr, nullptr, act},
    {"Dim", "Not here.", RowKind::toggle, off_on, {}, get_toggle, set_toggle, nullptr, nullptr, nullptr, never},
};

class TestRows final : public RowSource {
  public:
    int tab_count() const override { return 1; }
    int row_count(int) const override { return int(sizeof(rows) / sizeof(rows[0])); }
    RowShape shape(int, int r) const override { return row_shape(rows[r]); }
    void choose(int, int r, int choice) override { row_choose(rows[r], choice); }
    void step(int, int r, int delta) override { row_step(rows[r], delta); }
    void activate(int, int r) override { row_activate(rows[r]); }
    void listen(int, int, int) override {}
    void clear(int, int, int) override {}
    bool choice_enabled(int, int r, int choice) const override { return row_choice_enabled(rows[r], choice); }
    const SettingRow &row(int, int r) const override { return rows[r]; }
    std::string value_text(int, int r) const override { return row_value_text(rows[r]); }
    float number_fraction(int, int r) const override { return row_number_fraction(rows[r]); }
};

void test_number() {
    const SettingRow &fov = rows[0];
    number_value = 75;
    row_step(fov, 1);
    CHECK(number_value == 80);
    row_step(fov, -1);
    CHECK(number_value == 75);
    number_value = 77; // (between steps, from settings.json: to the next whole step either way)
    row_step(fov, 1);
    CHECK(number_value == 80);
    number_value = 77;
    row_step(fov, -1);
    CHECK(number_value == 75);
    number_value = 120;
    row_step(fov, 1);
    CHECK(number_value == 120);
    number_value = 30;
    row_step(fov, -1);
    CHECK(number_value == 30);
    CHECK(row_number_fraction(fov) == 0.0f);
    number_value = 120;
    CHECK(row_number_fraction(fov) == 1.0f);
    CHECK(row_value_text(fov) == "120");
    CHECK(row_shape(fov).kind == RowKind::number);
}

void test_choice() {
    const SettingRow &shape = rows[1];
    choice_value = 1;
    CHECK(row_shape(shape).current == 1);
    CHECK(row_shape(shape).choice_count == 4);
    CHECK(row_value_text(shape) == "16:9 <wide>");
    choice_value = -1;
    CHECK(row_value_text(shape) == "Screen's (144)"); // (the row's own text)
    CHECK(row_shape(shape).current == 3);
    CHECK(!row_choice_enabled(shape, 2));
    row_choose(shape, 2); // (dimmed: never chosen)
    CHECK(choice_value == -1);
    row_choose(shape, 0);
    CHECK(choice_value == 0);
    row_choose(shape, 9); // (no such choice)
    CHECK(choice_value == 0);
    choice_value = 42; // (a value no choice has: none current, no label)
    CHECK(row_shape(shape).current == -1);
    CHECK(row_value_text(shape).empty());
}

void test_toggle_action() {
    toggle_value = 0;
    CHECK(row_value_text(rows[2]) == "Off");
    row_choose(rows[2], 1);
    CHECK(toggle_value == 1);
    CHECK(row_value_text(rows[2]) == "On");
    activated = 0;
    row_activate(rows[3]);
    CHECK(activated == 1);
    row_activate(rows[2]); // (a toggle has no action)
    CHECK(activated == 1);
    CHECK(row_value_text(rows[3]).empty());
    CHECK(!row_shape(rows[4]).enabled);
}

void test_rml() {
    TestRows source;
    MenuModel model(source);
    model.open_at(0);
    number_value = 120;
    choice_value = 1;
    toggle_value = 0;
    std::string page = rows_rml(source, model);
    CHECK(contains(page, "<row id=\"row-0\" data-row=\"0\" class=\"focused "));
    CHECK(contains(page, "<bar><fill style=\"width: 100.0%\"></fill></bar>"));
    CHECK(contains(page, "<arrow data-step=\"-1\">&lt;</arrow>120<arrow class=\"end\">&gt;</arrow>"));
    CHECK(contains(page, "Shape &amp; Size"));
    CHECK(contains(page, "16:9 &lt;wide&gt;"));
    CHECK(contains(page, "<value class=\"off\">Off</value>"));
    CHECK(contains(page, "class=\"disabled \""));
    CHECK(!contains(page, "<list>"));

    std::string help = help_rml(source, model);
    CHECK(contains(help, "<h2>Field of View</h2><p>How wide.</p><p>In degrees.</p>"));

    model.press(MenuInput::down); // to the choice, and its list opened
    model.press(MenuInput::confirm);
    CHECK(model.list_open());
    page = rows_rml(source, model);
    CHECK(contains(page, "<list>"));
    CHECK(contains(page, "<choice data-choice=\"1\" class=\"highlighted chosen \">16:9 &lt;wide&gt;</choice>"));
    CHECK(contains(page, "<choice data-choice=\"2\" class=\"dimmed\">Locked</choice>"));
    model.press(MenuInput::back);
    CHECK(!model.list_open());

    model.press(MenuInput::down); // VSync, then Report: an action says Enter while focused
    model.press(MenuInput::down);
    page = rows_rml(source, model);
    CHECK(contains(page, "<label>Report</label><value>Enter</value>"));
    model.press(MenuInput::confirm);
    CHECK(activated == 2);
}

void test_escaped() {
    std::string out;
    rml_escaped(out, "a<b>&\"c\"");
    CHECK(out == "a&lt;b&gt;&amp;&quot;c&quot;");
}

} // namespace

int main() {
    test_number();
    test_choice();
    test_toggle_action();
    test_rml();
    test_escaped();
    if (failures != 0) {
        std::printf("ui_rows: %d failed\n", failures);
        return 1;
    }
    std::printf("ui_rows: all passed\n");
    return 0;
}
