/* What the save slots' screens say (port/include/port/saves.h), as the game's own menus: short, in the player's
   language. The symbols of a help line are followed by the full-width colon that port/platform/key_hints.c looks for,
   and become the player's own keys. Those lines are Shift-JIS, as the game's own messages, the rest UTF-8. */
#include "port/language.h"
#include "port/saves.h"

static const char *const english[SAVES_TEXT_COUNT] = {
    [SAVES_TEXT_LOAD] = "LOAD GAME",
    [SAVES_TEXT_SAVE] = "SAVE GAME",
    [SAVES_TEXT_NEW_GAME] = "NEW GAME",
    [SAVES_TEXT_NEW_SAVE] = "NEW SAVE",
    [SAVES_TEXT_NEW_SLOT] = "NEW SLOT",
    [SAVES_TEXT_QUICK_SAVE] = "Quick Save",
    [SAVES_TEXT_SAVE_POINT] = "Save Point",
    [SAVES_TEXT_CURRENT] = "Current",
    [SAVES_TEXT_NO_SAVES] = "No saves",
    [SAVES_TEXT_ONE_SAVE] = "1 save",
    [SAVES_TEXT_COUNT_SAVES] = "%d saves",
    [SAVES_TEXT_DAMAGED] = "Damaged",
    [SAVES_TEXT_NO_PICTURE] = "No picture",
    [SAVES_TEXT_TIME] = "TIME",
    [SAVES_TEXT_CUNES] = "CUNES",
    [SAVES_TEXT_AGAIN] = "New Game+",
    [SAVES_TEXT_EXACT] = "Exact moment",
    [SAVES_TEXT_NEW_SAVE_INFO] = "Saves your progress here as a new save.",
    [SAVES_TEXT_NEW_SLOT_INFO] = "A new playthrough with saves of its own.",
    [SAVES_TEXT_ASK_OVERWRITE] = "Write over this save?",
    [SAVES_TEXT_ASK_DELETE] = "Delete this save?\nIt cannot be brought back.",
    [SAVES_TEXT_ASK_DELETE_SLOT] = "Delete %s\nand all its saves (%d)?\nThey cannot be brought back.",
    [SAVES_TEXT_ASK_CLEAR] = "Start over in %s?\nAll its saves (%d) are deleted\nas the new game begins.",
    [SAVES_TEXT_HELP_SLOTS] = "\201\242\201\106DELETE  \201\233\201\106OK  \201\176\201\106QUIT",
        /* △：DELETE  ○：OK  ×：QUIT */
    [SAVES_TEXT_HELP_LOAD] = "\201\242\201\106DELETE  \201\233\201\106LOAD  \201\176\201\106BACK",
        /* △：DELETE  ○：LOAD  ×：BACK */
    [SAVES_TEXT_HELP_SAVE] = "\201\251\201\250\201\106SLOT  \201\242\201\106DELETE  \201\233\201\106SAVE  \201\176\201\106QUIT",
        /* ←→：SLOT  △：DELETE  ○：SAVE  ×：QUIT */
    [SAVES_TEXT_HELP_NEW] = "\201\233\201\106OK  \201\176\201\106QUIT",
        /* ○：OK  ×：QUIT */
};

static const char *const japanese[SAVES_TEXT_COUNT] = {
    [SAVES_TEXT_LOAD] = "LOAD GAME",
    [SAVES_TEXT_SAVE] = "SAVE GAME",
    [SAVES_TEXT_NEW_GAME] = "NEW GAME",
    [SAVES_TEXT_NEW_SAVE] = "新しくセーブする",
    [SAVES_TEXT_NEW_SLOT] = "新しいスロット",
    [SAVES_TEXT_QUICK_SAVE] = "クイックセーブ",
    [SAVES_TEXT_SAVE_POINT] = "セーブポイント",
    [SAVES_TEXT_CURRENT] = "使用中",
    [SAVES_TEXT_NO_SAVES] = "データなし",
    [SAVES_TEXT_ONE_SAVE] = "データ1",
    [SAVES_TEXT_COUNT_SAVES] = "データ%d",
    [SAVES_TEXT_DAMAGED] = "破損データ",
    [SAVES_TEXT_NO_PICTURE] = "画像なし",
    [SAVES_TEXT_TIME] = "TIME",
    [SAVES_TEXT_CUNES] = "CUNES",
    [SAVES_TEXT_AGAIN] = "New Game+",
    [SAVES_TEXT_EXACT] = "そのままの状態",
    [SAVES_TEXT_NEW_SAVE_INFO] = "現在の状態を新しいデータとしてセーブします。",
    [SAVES_TEXT_NEW_SLOT_INFO] = "新しいデータで始めます。",
    [SAVES_TEXT_ASK_OVERWRITE] = "このデータに上書きしますか？",
    [SAVES_TEXT_ASK_DELETE] = "このデータを消去しますか？\n元には戻せません。",
    [SAVES_TEXT_ASK_DELETE_SLOT] = "%sの\nすべてのデータ（%d）を\n消去しますか？\n元には戻せません。",
    [SAVES_TEXT_ASK_CLEAR] = "%sで\n新しく始めますか？\nデータ（%d）は\nすべて消去されます。",
    [SAVES_TEXT_HELP_SLOTS] = "\201\242\201\106\217\301\213\216  \201\233\201\106\214\210\222\350  \201\176\201\106\226\337\202\351",
        /* △：消去  ○：決定  ×：戻る */
    [SAVES_TEXT_HELP_LOAD] = "\201\242\201\106\217\301\213\216  \201\233\201\106\203\215\201\133\203\150  \201\176\201\106\226\337\202\351",
        /* △：消去  ○：ロード  ×：戻る */
    [SAVES_TEXT_HELP_SAVE] = "\201\251\201\250\201\106\203\130\203\215\203\142\203\147  \201\242\201\106\217\301\213\216  \201\233\201\106\203\132\201\133\203\165  \201\176\201\106\226\337\202\351",
        /* ←→：スロット  △：消去  ○：セーブ  ×：戻る */
    [SAVES_TEXT_HELP_NEW] = "\201\233\201\106\214\210\222\350  \201\176\201\106\226\337\202\351",
        /* ○：決定  ×：戻る */
};

const char *port_saves_text(PortSavesText id) {
    return (port_english() ? english : japanese)[id];
}
