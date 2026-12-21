/* The game's original text lives on the disc. These lookups return it unchanged when
   Japanese is selected or when the translation has no entry. Game thread only. */
#ifndef PORT_LANGUAGE_H
#define PORT_LANGUAGE_H

typedef enum {
    PORT_BOOK_CREATURES,
    PORT_BOOK_ITEMS,
    PORT_BOOK_LOCATIONS
} PortBook;

int port_english(void);
const char *port_book_text(PortBook book, int id, int description, const char *original);
const char *port_help_text(int id, const char *original);
const char *port_area_text(int area, int id, const char *original);

#endif
