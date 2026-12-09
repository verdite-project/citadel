// A page's rows and the focused row's help, written as RML from the rows and the model, as Holyland's: the player
// menu's (port/ui/player_menu.cpp). The style sheet (port/ui/res/menu.rcss) gives the elements their look. The game's
// thread.
#pragma once

#include <string>
#include <string_view>

#include "menu_model.hpp"
#include "settings_rows.hpp"

namespace ui {

// text into RML, with & < > " escaped
void rml_escaped(std::string &out, std::string_view text);

// The model's tab's rows: headings, each row's label and value (the focused one's arrows, a number's bar, an open
// list's choices, dimmed choices marked)
std::string rows_rml(const RowSource &rows, const MenuModel &model);
// The focused row's label, help (a paragraph a line) and its note
std::string help_rml(const RowSource &rows, const MenuModel &model);

} // namespace ui
