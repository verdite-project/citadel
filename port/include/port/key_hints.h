/* The buttons the game's help lines and prompts name, as the player has them (port/platform/key_hints.c). The disc's
   texts name the DualShock 2's by their symbols ("○：OK　×：QUIT"); here each symbol before a "：" becomes the key,
   mouse button or controller button bound to it in the menus, read from the bindings as the text is drawn, so a
   rebinding or a change of device shows at once. Included by the game's own files: no other port header needed.
   Game's thread only. */
#ifndef PORT_KEY_HINTS_H
#define PORT_KEY_HINTS_H

#include <stddef.h>

/* What the names are of: the disc's symbols, the keyboard and mouse, or a kind of controller */
enum {
    KEY_HINTS_SYMBOLS,
    KEY_HINTS_KEYS,
    KEY_HINTS_XBOX,        /* and any controller of no other kind */
    KEY_HINTS_PLAYSTATION,
    KEY_HINTS_NINTENDO,
    KEY_HINTS_COUNT
};

/* A help line or a prompt (Shift-JIS, as the disc's) with the names in it; the text itself when it names none or the
   symbols show. The answer lasts until the next call. */
const char *port_hint_text(const char *text);

/* The buttons that answer names, each the bytes [from, to) of it: "[Q] GUIDE", and the pad's bit it stands for (the
   right one for the arrows); none when it is the text itself */
typedef struct {
    size_t from, to;
    unsigned button;
} PortHintPart;
int port_hint_parts(const PortHintPart **parts);

/* The title's "PUSH START" with the player's own START: "PUSH [Enter]", "PUSH [Options]"; the text itself with the
   symbols. Lasts as port_hint_text's. */
const char *port_hint_push_start(const char *text);

/* How much narrower a line's letters must be to fit `room`: 1 when it fits, no less than KEY_HINT_NARROWEST. `gaps`
   is the width its letters' spacing takes, which does not narrow, `width` the whole line's as measured. */
#define KEY_HINT_NARROWEST 0.5f
float port_hint_narrowing(float gaps, float width, float room);

/* A message box's prompt beside another: the narrowing for its letters, and its middle *x moved so that the two stand
   `gap` apart. `width` and `other` are their widths (other 0: it is alone), `apart` from its middle to the other's,
   `room` across the box about the point between them. Two that stand clear stay where they are. */
float port_hint_pair(float width, float other, float apart, float gap, float room, float *x);

/* ---- The host's side ------------------------------------------------------------------------------------------ */
/* What shows now. The symbols under a pad script (--press), so that its pictures stay as they were, and in a run with
   neither a window nor a key script; else the device last used, the keyboard at first. --key-hints overrides. */
int port_key_hints_style(void);
/* A device was used (KEY_HINTS_KEYS or a controller's kind) */
void port_key_hints_used(int style);
/* The run has the player's devices: a window, or --key's, and no pad script */
void port_key_hints_live(void);
/* --key-hints: "symbols", "keys", "xbox", "playstation" or "nintendo"; 1 when it was one of them */
int port_key_hints_force(const char *name);

/* A binding's short name in a style, in the game's own letters: "E", "Tab", "L.Shift", "LMB", "LB" (Shift-JIS; '#',
   which the game's text reads as a colour's, doubled) */
void port_hint_binding_name(int binding, int style, char *out, size_t size);

#endif
