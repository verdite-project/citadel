/* The buttons named in the game's prompts ("○：OK ×：QUIT") as Confirm Button has them (port/include/port/controls.h).
   The game's thread. */
#ifndef PORT_BUTTON_PROMPT_H
#define PORT_BUTTON_PROMPT_H

#include <stdint.h>

/* With Confirm Button on Cross, each ○ in a prompt becomes × and each × becomes ○, in place; otherwise nothing. A prompt's
   button is one that a full-width colon follows, straight on or after other buttons ("△×：QUIT"); the shop's
   quantities ("× 5") have none and stay. text: UTF-16 ended by 0 (the game's Sjis_ToWide makes it). */
void port_button_prompt(uint16_t *text);

#endif
