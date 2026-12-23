/* English game text by Mord of Swoonlight. The game resolves the original entry first.
   No offsets or strings in a loaded area, save state or compacting pool are rewritten. */
#include "port/language.h"
#include "port/platform.h"

typedef struct {
    const char *name;
    const char *description;
} BookText;

typedef struct {
    int key;
    const char *line;
} MapLine;

#include "english.inc"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

int port_english(void) {
    return port_options.english || port_options.english_disc;
}

const char *port_book_text(PortBook book, int id, int description, const char *original) {
    static const struct {
        const BookText *rows;
        size_t count;
    } books[] = {
        [PORT_BOOK_CREATURES] = {creatures, COUNT(creatures)},
        [PORT_BOOK_ITEMS] = {items, COUNT(items)},
        [PORT_BOOK_LOCATIONS] = {locations, COUNT(locations)},
    };
    if (!port_english() || (unsigned)book >= COUNT(books) || (unsigned)id >= books[book].count) {
        return original;
    }
    const BookText *row = &books[book].rows[id];
    const char *text = description ? row->description : row->name;
    return text != NULL ? text : original;
}

const char *port_help_text(int id, const char *original) {
    return port_english() && (unsigned)id < COUNT(help) && help[id] != NULL ? help[id] : original;
}

const char *port_area_text(int area, int id, const char *original) {
    if (!port_english() || (unsigned)area > 999 || (unsigned)id >= 1000) {
        return original;
    }
    int key = area * 1000 + id;
    size_t lo = 0, hi = COUNT(messages);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (messages[mid].key == key) {
            return messages[mid].line;
        }
        if (messages[mid].key < key) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return original;
}
