/* The prompts' buttons (port/include/port/button_prompt.h) */
#include "port/button_prompt.h"
#include "port/controls.h"

/* Unicode */
enum { COLON = 0xFF1A, CROSS = 0x00D7, CIRCLE = 0x25CB, SQUARE = 0x25A1, TRIANGLE = 0x25B3 };

static int is_button(uint16_t code) {
    return code == CROSS || code == CIRCLE || code == SQUARE || code == TRIANGLE;
}

void port_button_prompt(uint16_t *text) {
    if (port_controls()->confirm_button != PORT_CONFIRM_CROSS) {
        return;
    }
    while (*text != 0) {
        uint16_t *end = text;

        while (is_button(*end)) {
            end++;
        }
        if (end == text) {
            text++;
            continue;
        }
        for (; text < end; text++) {
            if (*end == COLON && (*text == CROSS || *text == CIRCLE)) {
                *text = *text == CROSS ? CIRCLE : CROSS;
            }
        }
    }
}
