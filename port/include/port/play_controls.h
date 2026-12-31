/* The play actions (port/include/port/controls.h's ACTION_WALK_FORWARD to ACTION_PAUSE_MENU): what the player does in
   play, bound directly to keys, mouse buttons and the controller, in place of the game's Control Type
   (port/platform/play_controls.c; the presets' bindings in controls_sdl.c).

   On the PS2 the game's options chose one of six Control Types, each moving what the pad's buttons and sticks do
   in play (Player_MapControls). Here the port binds the actions themselves, and the six types are its presets: each
   fills the play actions' slots so that a controller plays exactly as that type did. The player starts from one
   and changes any slot. The game always runs as Type 4 underneath (Option_GetControlType), and the type a save
   keeps changes nothing.

   How the game reads them: each vblank, with the pad (port/sdk/libpad.c), the host's devices are read through the
   play actions' slots; when the game reads the pad (scePadRead) those amounts become the game's, with what was
   pressed since its last read. The player code (Player_MapControls, patches/game/player.patch) takes its twelve
   amounts and its button bits from them (port/include/port/play_input.h). A pad script (--press) plays the pad as
   Type 4 instead, as the game reads it, so scripted runs are as before.

   A new preset is a new entry in the table (PlayPreset, play_controls.c's names, controls_sdl.c's bindings). */
#ifndef PORT_PLAY_CONTROLS_H
#define PORT_PLAY_CONTROLS_H

#include <stdint.h>

#include "port/controls.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PLAY_PRESET_TYPE_1,         /* turn on the d-pad and left stick, side steps on L1 R1, look on L2 R2, attack on the
                                   right stick, fire on R3 */
    PLAY_PRESET_TYPE_2,         /* Type 1 with turning and side steps traded */
    PLAY_PRESET_TYPE_3,         /* turn on the d-pad and left stick, side steps and look on the right stick, attack on
                                   L1 R1 L2 R2, fire R1, lower L1 */
    PLAY_PRESET_TYPE_3_REVERSE, /* Type 3, the right stick's look up for down */
    PLAY_PRESET_TYPE_4,         /* side steps on the d-pad and left stick, turn and look on the right stick (two
                                   sticks), attack and fire as Type 3 */
    PLAY_PRESET_TYPE_4_REVERSE,
    PLAY_PRESET_COUNT
} PlayPreset;

#define PLAY_PRESET_DEFAULT PLAY_PRESET_TYPE_4

/* settings.json's name ("type_4_reverse"), and back (-1: no preset of that name) */
const char *play_preset_id(int preset);
int play_preset_from_id(const char *id);
/* For people: "Type 4 Reverse" */
const char *play_preset_label(int preset);

/* The preset's bindings written into the play actions' slots, and controls->play_preset set to it (as
   controls->confirm_button has the face buttons); the rest of the table is unchanged. A preset out of range changes nothing. */
void port_controls_apply_preset(PortControls *controls, int preset);
/* The preset whose bindings the play actions' slots are, all of them as it gives them; -1 when none is (changed) */
int port_controls_preset_of(const PortControls *controls);

/* ---- Reading ------------------------------------------------------------------------------------------------------
   The pure part (play_controls.c), the same for the devices and the tests. */

/* A stick's byte (0x80 centred, 0x00 left or up) as the game reads it (Input_NormalizeAxis: a dead zone of 30, then
   0 to 1 over the rest, 98/97 at 0xFF as the game's), pushed toward 0x00 (toward_high 0) or 0xFF (1); 0 the other
   way */
float play_stick_amount(uint8_t byte, int toward_high);

/* One binding's amount now, 0 to 1, from whatever `devices` is */
typedef float (*PlayBindingAmount)(int binding, const void *devices);
/* Each play action's amount (out[action - PORT_ACTION_PLAY_FIRST]): the largest of its slots'. Returns the actions
   whose amount a stick gave, bit 1 << (action - PORT_ACTION_PLAY_FIRST) each (Stick Turn Speed is for those). */
uint32_t play_action_amounts(const PortControls *controls, PlayBindingAmount amount_of, const void *devices,
                         float out[PLAY_ACTION_COUNT]);

/* The player code's twelve amounts (PlayerAxis's order, game/player.h) */
#define PLAY_AXIS_COUNT 12
/* The play action behind one of them (0 to PLAY_AXIS_COUNT - 1) */
int play_axis_action(int player_axis);
/* An action held as a button: its amount from here up */
#define PLAY_HELD_AMOUNT 0.5f
/* The player code's input from the play actions' amounts: its twelve amounts, and the pad's bits (port/input.h's
   PAD_*) it checks for the button actions, as Type 4 has them (interact Circle, status Cross, switch hands
   Triangle, magic Square, use item Start, pause Select, fire R1, lower L1, level view R3) */
void play_game_input(const float amounts[PLAY_ACTION_COUNT], float axis[PLAY_AXIS_COUNT], uint16_t *held);

/* The game's frame of play input: amounts, the bits held and those pressed since the last frame */
typedef struct {
    float axis[PLAY_AXIS_COUNT];
    uint16_t held;
    uint16_t pressed;
} PlayFrame;

/* What carries from one of the game's reads to the next */
typedef struct {
    uint16_t held;           /* the last frame's bits */
    int auto_walk;           /* walking forward by itself */
    int auto_walk_held;      /* Walk forward (toggle) was down at the last read */
    int reads_since_play;    /* the game's reads since the player last moved by one (play_latch_moved) */
    int attack_down_frames;  /* frames in a row Attack down was held, with no controller button to lower */
} PlayLatch;

/* One of the game's reads: the frame from the amounts captured, with the presses since the last read and these
   rules, the first and last the game's own Type 1 and 2's, kept for presets that leave them their buttons:
   - Look up and Look down held together bring the view level (R3), as L2 + R2 did;
   - Walk forward (toggle) pressed in play walks on at full amount until pressed again, until Walk back, or until play
     stops (a menu or a message reads the pad and moves nobody: a second read with no play_latch_moved between);
   - with no controller button for Lower weapon, Attack down held for 10 frames lowers the gun (a press of L1), as the
     right stick held down did. `lower_on_controller`: whether a controller slot of Lower weapon has a binding. */
/* The player code took the frame: the game is in play */
void play_latch_moved(PlayLatch *latch);
PlayFrame play_latch_frame(PlayLatch *latch, const float amounts[PLAY_ACTION_COUNT], int lower_on_controller);

/* ---- The game's reads (port/platform/play_input.c) ---------------------------------------------------------------- */

/* (port/platform/window_sdl.c; none without a window) What the host's devices give each play action now; all 0 while
   the player menu or the developer menu holds input, and an action held as they closed stays 0 until let go. Returns
   the actions a stick gave the amount of, as play_action_amounts. */
uint32_t port_play_host_amounts(float out[PLAY_ACTION_COUNT]);
/* (port/sdk/libpad.c, each vblank, with the pad) the host's amounts captured */
void port_play_capture(void);
/* (port/sdk/libpad.c, scePadRead of port 0) the game reads the pad: the captured amounts become its frame */
void port_play_latch(void);
/* (the game's thread) Automatic walking ends: the window or a menu took the input away, or another game was loaded */
void port_play_stop_auto_walk(void);

#ifdef __cplusplus
}
#endif

#endif
