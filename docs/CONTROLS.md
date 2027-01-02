# Controls

The keyboard, the mouse's buttons and a game controller all work at once. Each action has four slots: two for keys or
mouse buttons, two for a controller's buttons, triggers, sticks or extra buttons. This is Holyland's binding table
(`port/include/port/controls.h`, `port/platform/controls_sdl.c`), cut to what Citadel has, with the play actions
added.

Every action is something the game or the port does, never a button of the DualShock 2's. They come in three groups:

- **The play actions**: what the player does in play (walk forward, turn left, look up, attack up, fire, magic,
  interact...), bound directly. They replace the game's own Control Type (below). Some work in the menus too:
  Interact confirms, Status menu goes back, the walking keys move the cursor.
- **The menus' own**: Item guide (read about an item) and Item data (its numbers), in the equipment and shop menus.
- **The port's own**: save states, quick saves, the flash recorder, fullscreen, the stats panel, the map.

## Vibration

The controller vibrates as the DualShock 2 did: the game's own shakes, on the strong and the weak motor. It is the
game's setting, Options > Controller > Vibration. The motors are still while a menu of the port is open or the window
is not the active one.

## The play actions and their presets

On the PS2 the game's Options > Controller > Key Assign chose one of six Control Types, each moving what the pad's
buttons and sticks did in play. The port binds the actions themselves instead (`port/include/port/play_controls.h`),
and the six types are its presets. Each fills the play actions' slots so that a controller plays exactly as that
type did; `tests/play_controls_test.c` checks this against the game's own `Player_MapControls` and its gun, bow and
melee code, restated, for every button and stick. The game's Key Assign row is gone (its Controller page keeps
Vibration), the game always runs as Type 4 underneath (`Option_GetControlType`), and the type a save keeps changes
nothing.

| Preset | Left stick, d-pad | Right stick | L1 / R1 | L2 / R2 | Fire / lower | Level the view |
| --- | --- | --- | --- | --- | --- | --- |
| Type 1 | walk, turn | attack | step left / right | look up / down | R3 / hold attack down | L2 + R2 |
| Type 2 | walk, step aside | attack | turn left / right | look up / down | R3 / hold attack down | L2 + R2 |
| Type 3 | walk, turn | step aside, look | attack right / left | attack up / down | R1 / L1 | R3 |
| Type 4 (default) | walk, step aside | turn, look | attack right / left | attack up / down | R1 / L1 | R3 |
| Type 3 / 4 Reverse | as Type 3 / 4, the right stick's look up and down turned around | | | | | |

All six, on a controller: B interacts (talk, open, climb, take), A opens the status menu, Y switches hands, X casts
magic, Start uses the shortcut item, Back opens the pause menu (by an Xbox controller's names; a DualShock's Circle,
Cross, Triangle, Square, Start and Select).

The keys and the mouse are the same in all six, except A and D, which turn in Types 1 and 3 and step aside in 2 and 4:

| Action | Keys and mouse |
| --- | --- |
| Walk | W / S |
| Step aside (Types 2, 4) or turn (Types 1, 3) | A / D |
| Turn and look | the mouse (mouse look) |
| Attack right / left | left / right mouse button |
| Attack up / down | wheel up / down |
| Fire / lower a gun or bow | left / right mouse button |
| Interact / status menu / switch hands / magic | E / Tab / Q / F |
| Use the shortcut item / pause menu | Return / Escape |

The game's two rules for Types 1 and 2 are kept, decided by the bindings: with no controller button for Lower
weapon, Attack down held for 10 frames lowers the gun; Look up and Look down held together bring the view level.

How the game reads them: each vblank, with the pad, the devices are read through the play actions' slots
(`port_play_capture`); when the game reads the pad (`scePadRead`) those amounts become its frame, with what was
pressed since its last read (`port_play_latch`). The player code (`Player_MapControls`, `patches/game/player.patch`)
takes its twelve amounts and its button bits from that frame (`port/include/port/play_input.h`). A stick is read as
the game reads one (its dead zone and curve, `play_stick_amount`). While the player menu or the developer menu holds
input the play actions are all off, and one held as they close stays off until let go. A pad script (`--press`)
plays the pad as Type 4 instead, as the game reads it, so scripted runs are as before.

## In the menus

The game's menus, messages, prompts and map scripts read the pad's own buttons. The port makes them from the bindings
(`play_pad_buttons`), by where the press comes:

| The game's button | In menus and messages | In play (what map scripts read) |
| --- | --- | --- |
| Circle | Interact / Confirm | Interact |
| Cross | Status menu / Back | Status menu |
| Triangle | Item guide: Q, Y | Switch hands |
| Square | Item data: F, X | Magic |
| D-pad | Walk forward and back, Step and Turn left and right (keys); a controller's d-pad | the same |
| Left stick, right stick | a controller's | a controller's |
| L1 / R1 / L2 / R2 / R3 | a controller's LB / RB / LT / RT / right stick | the same, and Attack right / left / up / down, Level the view (keys) |
| Start / Select | Use shortcut item (the title) / Pause menu | the same |

A key bound to a menu action and to walking is the menu action there. L1 and R1 in the game's menus do what left and
right do, so they have no binding.

Some keys work in the menus whatever they are bound to, as in Zeptar, so no binding locks the player out: the arrow
keys move, Return confirms, the left mouse button confirms what is under the pointer (below), Escape and the right mouse button go back. A controller's d-pad,
A (back) and B (confirm) do as much unless one of the menus' actions has them. None of these does it in play: there
Return is Use shortcut item and the mouse attacks.

In the menus means that something other than the player's walking about has the pad (`port_play_in_menus`): the
player code has not taken its input in the game's last two reads of the pad (a menu, a message, a scene, a movie, the
title), or an item just picked up waits to be taken or put back. A key held as a menu opens or closes that means
something else there does nothing until it is let go: Escape held as it pauses does not end the pause, and the click
that closes a message is no attack (`play_pad_latch`, `play_action_amounts_after_menus`).

### The keys in the game's help lines

The disc's help lines and prompts name the pad's buttons by their symbols ("○：OK　×：QUIT"). The port writes the
player's own in their place, "[E] OK　[Tab] QUIT", in the game's font and in both languages (`port_hint_text`,
`port/include/port/key_hints.h`, `port/platform/key_hints.c`): the help line at the bottom of every menu, the message
boxes' prompts and the title's "PUSH START".

- The names are read from the bindings each time the line is drawn, so a rebinding shows at once: the action's first
  key that does it in the menus, else the key that always does (Enter, Esc, the arrows). The item guide and the item
  data have no such key: with none bound their part of the line is left out.
- They follow the device last used, the keyboard at first. A controller's buttons go by its own names (A B X Y, LB;
  ○ × □ △, L1; a Switch's). A stick counts from half way and the mouse from a real move, so noise changes nothing.
- Long names are short (L.Shift, Bksp, PgUp, LMB for the left mouse button). A line is measured and its letters
  narrow when it would run into the numbers at the left; a box's two prompts move apart, then narrow. The title
  picture's copyright line is not drawn under the card and save lists, where the longer line would cross it.
- Under a pad script (`--press`), and in a run with no window and no `--key`, the symbols stay, so test pictures stay
  as they were. `--key-hints symbols|keys|xbox|playstation|nintendo` shows any of them in any run.

## The mouse in the menus

In the game's menus the pointer is free, and chooses as it does in Zeptar (`port/include/port/menu_mouse.h`,
`port/platform/menu_mouse.c`, the game's side `src/game/ui/menu_mouse.c` in `patches/game/ui.patch`). Settings >
Controls > Mouse in Menus, `menu_mouse`, on by default; off, a left click anywhere confirms and the wheel does what
it is bound to.

- The cursor goes to the entry the pointer moves over, with the game's sound. A pointer at rest leaves it to the keys
  and the controller. A rolling list stands still while the pointer chooses in it; a key or the wheel rolls it again.
- A left click confirms the entry it goes down and comes up on. Clear of every entry it does nothing. On a screen with
  nothing to choose (a message, "PUSH START", a movie) it confirms anywhere. The right button goes back everywhere.
- The help line's parts ("[Q] GUIDE") and a box's two prompts are buttons. "[A/D] CHANGE" goes to the next.
- The wheel goes one entry a notch, however fast the spin: the notches wait their turn, and turned back they are
  dropped. In the load and save screens it goes through the list, in the shops' quantity boxes up is more.
- The load and save screens (docs/QUICK_SAVES.md): a click on a row chooses it, on an arrow beside the slot's name goes to
  the next slot.
- The equipment and the shops: a click on a body slot shows its list; passing over it does not. The options: a click
  on a switch changes it, its arrows step it, and a slider follows the pointer while the button is held. The soul
  pot's points go by their row's arrows, again and again while one is held.
- An entry is clicked only as it stands, not as its menu slides in. A press or a spin of the wheel begun in play does
  nothing in the menu it opened into, and one begun in a menu is no attack.

Each entry gives its place as it is drawn (`Ui_MouseEntry`), in the part of the widescreen layout it is drawn in
(`port_menu_mouse_picture_x`), so there is no second table of places, and spread, centred and 4:3 menus agree with the
picture. What the mouse does goes in as the menu's own input: its cursor, or a button. `STA_MENU_MOUSE_LOG=1`
(developers) writes the places whenever they change.

**Stat tooltips**: the pointer held on a stat for a quarter of a second shows what the stat does, in every menu that
has it: HP, MP, Total weight, the eight attributes, the six attack values, Durability and Weight (the status menu, the
equipment, the shops and repairs, the merchant, the items and the Soul Pot, the databook's items). Controls > Stat
Tooltips, `stat_tooltips`, on by default; it needs Mouse in Menus.

- The next stat's shows at once. It goes when the pointer leaves, with a press of a key or the controller (until the
  pointer moves), while the menu slides, and under a message box.
- A stat is no entry: passing over it moves no cursor and makes no sound, a click on it does nothing, and an entry or a
  button on it goes first. The Soul Pot's rows are both.
- The menus say where they draw their stats (`StatTip_Row` and the others in `src/game/ui/stat_tips.c`, `ui.patch`), as
  they do their entries. `port/platform/stat_tips.c` has when one shows, where (beside the stat, off the other stats
  if it can, whole in the picture) and how its text is broken; `port/platform/stat_tips_text.c` the texts, English and
  Japanese. The plate (`src/game/ui/tip_panel.c`) is the game's own art: the message box's stone in the equipment
  slots' beaded frame, with the menus' font.
- What each text rests on: docs/PLAYER_MENU.md, "What the stat tooltips say".

## The port's own

| Action | Keys | Controller |
| --- | --- | --- |
| Save state / load state | F5 / F7 | |
| Quick save / quick load | F2 / F4 | |
| Flash recorder | F8 | |
| Fullscreen | F11 | |
| Stats panel (`stats_panel`) | F6 | with extended stats on (docs/EXTENDED_STATS.md) |
| Map (`automap`) | M | with the automap on; the map's own keys are in docs/AUTOMAP.md |

**Confirm Button** (the player menu's Controls; `confirm_button`): `circle`, the default, is the game's own way: the
controller's right button (Circle, B) is Interact / Confirm, the bottom one (Cross, A) Status menu / Back. `cross`
trades the two, as most western games have them. It changes the controller's slots of those two actions
(`port_controls_set_confirm`), so Key Bindings and the game's help lines show it; keys, and other buttons bound there,
stay. A pad script (`--press circle`) means the game's own buttons, whatever the setting.

F1 and L3 + R3 (the player menu, docs/PLAYER_MENU.md), Shift+F1 (the developer menu), Pause and Shift+P (the
profiler) are not rebound.

## Even diagonals

**Even Diagonal Movement** (the player menu's Gameplay; settings.json's top-level `"even_diagonals"`, off by default).
The game pushes the player 250 a frame forward but 100 sideways, under one speed limit for every direction, so forward
and sideways together go about 22 degrees off straight ahead. King's Field IV gives both ways one speed and splits it
by the angle between them (`cosf`/`sinf` of `atan2f` in its `player_update.c`). On, the game's push is turned to where
the keys (45 degrees) or the stick point, as strong as before. The speed limit and moves along one axis are the game's.
Code: `port/include/port/even_diagonals.h`, `Player_EvenPush` in `work/src/game/player/player.c`.

## Mouse look

In play the window holds the mouse, and moving it turns and tilts the view, on top of the play actions' turning
(Holyland's mouse look, `port/include/port/mouse_look.h`). It is let go in the menus, with the developer menu open,
when the game is paused and when the window loses the keyboard. Settings: `mouse_look` (on), `mouse_sensitivity` (1.0
is 0.15 degrees a pixel, 0.05 to 10), `mouse_invert_y` (off: the mouse moved up looks up). Runs that press buttons by script get none.

## Changing them

In `settings.json` in the data folder (`~/.local/share/citadel`, `%APPDATA%\citadel`, or `STA_DATA_DIR`):

```json
"controls": {
    "trigger_press": 50,
    "stick_turn_speed": 100,
    "invert_stick_x": false,
    "invert_stick_y": false,
    "mouse_look": true,
    "mouse_sensitivity": 1.0,
    "mouse_invert_y": false,
    "menu_mouse": true,
    "play_preset": "type_4",
    "confirm_button": "circle",
    "bindings": {
        "fire": ["mouse:left", "none", "trigger:righttrigger", "none"],
        "turn_left": ["key:Left", "none", "stick:right_left", "none"],
        "interact": ["key:Space", "mouse:x1", "pad:b", "joy:11"]
    }
}
```

- `play_preset`: the play actions' preset, `type_1 type_2 type_3 type_3_reverse type_4 type_4_reverse` (`type_4`).
  The play actions start from it; `bindings` changes some.
- `confirm_button`: `circle` or `cross` (`circle`), above.
- `bindings` holds only the actions changed from their defaults (a play action's: its preset's, as
  `confirm_button` has it), each with its four
  slots (fewer given: the rest are none). Actions:
  - play: `walk_forward walk_back turn_left turn_right strafe_left strafe_right look_up look_down level_view
    attack_up attack_down attack_left attack_right fire lower_weapon magic switch_hands interact status_menu use_item
    pause_menu`;
  - menus: `item_guide item_data`;
  - the port's own: `state_save state_load game_save game_load flash_record fullscreen stats_panel automap`.
- A binding: `key:NAME` (SDL's key names: `Space`, `Left Shift`, `F6`), `mouse:left|middle|right|x1|x2|wheelup|wheeldown` (a notch of the
  wheel, held a moment as a press),
  `pad:NAME` (SDL's: `a b x y back guide start leftstick rightstick leftshoulder rightshoulder dpup dpdown dpleft
  dpright misc1 paddle1 paddle2 paddle3 paddle4 touchpad`), `trigger:lefttrigger|righttrigger`, `joy:N` (a button
  SDL's mapping of the controller does not name: its joystick button number), `stick:left_up` (`left_down`,
  `left_left`, `left_right`, `right_up`, ...: a stick pushed one way, by how far; as a button, past half way), or
  `none`.
- `trigger_press`: how far a trigger is pulled before it presses, 5 to 95 percent (50).
- `stick_turn_speed`: how fast a stick bound to turning or looking does it, 50 to 300 percent of the game's speed (100).
  The dead zones stay where they are; keys, buttons and the mouse keep the game's speed.
- `invert_stick_x`, `invert_stick_y`: the controller's right stick turned around.
- Until 2026-12-30 the pad's buttons and sticks were bound too, by name. An old file's `triangle` and `square` are read
  as `item_guide` and `item_data`; the others (`circle`, `cross`, `up`, `l1`, `left_stick_up`...) are left out without
  a word, and the file is next written without them. What was bound to Interact stays Interact's.
- An unknown action, binding or preset is logged and left as it was. The start's log names the preset and the actions
  rebound.

Runs that are tests (`--headless`, `--press` and the like) keep no settings, so they always have the defaults.

For developers, `--key V:INPUT[:HOLD]` holds a key, a mouse button or a controller's input from vblank V through the
bindings, window or no window (`port/include/port/key_script.h`): `--key 900:Tab --key 1000:mouse.left --key
1100:pad.b:30`, a binding's name with a full stop for its colon. `--press` gives the pad's buttons as the game reads
them, past the bindings, and leaves the mouse out of the menus. `--key` moves it there too: `--key "900:move 450 390"`
(640 across the picture, 448 down), `--key 910:click`, `--key "920:wheel down 3"`; `--menu-mouse off` is Mouse in
Menus off, `--stat-tooltips off` Stat Tooltips. `--bind ACTION:INPUT` changes a binding for the run (`--bind "interact:Left Shift"`).

The player menu's Key Bindings section (docs/PLAYER_MENU.md) chooses the preset and rebinds every action:
`port_controls_set_binding`, and `port_controls_listen` for the next key, button or stick pushed most of the way,
which `port_controls_event` takes in the window's event loop before the menus see it. Its Controls section sets the
table's other settings (the right stick's inversion, the triggers' press point, mouse look, its sensitivity, invert
Y, the mouse in the menus, the stat tooltips) by setting a changed copy of the table. `settings.json` keeps the table as the menu leaves it.

## Low-Latency Mouse Look

As Holyland's instant mouse look (port/include/port/mouse_lead.h): Settings > Controls > Low-Latency Mouse Look,
`"controls": {"mouse_lead": false}`, off by default. With pictures between the game's frames (a frame rate of 60 or
more), every picture of the player's view is drawn turned by what the mouse has moved that the game has not spent yet,
the game's own frames too: each picture shows the hand about 4 ms before it is handed to the screen (as Holyland's,
whose turn is on the screen a few milliseconds after the hand's), not the game's 110 ms. While the window holds the
mouse with this on, it reads the mouse's motion every half millisecond as the game's thread waits and works (between
its kernel calls and the frame's DMA chain), the other events left for the vblank (`port_window_read_motion`); each
picture, a vblank's own too, is turned as the renderer begins it, just before its time, to the hand a steady time
before it is shown (`scn::TurnLead`, Holyland's: toward the 99th percentile of how old the newest reading was, moving
at most 0.02 ms a picture, so a busy moment raises it for a second or two rather than shaking the view). Until
2026-12-12 every picture had the hand 33 ms before its time, read once a vblank.
Every picture is a picture between on one even clock (docs/PACING.md), a game frame's vblank too, so none steps back
from the one before (until 2026-12-11 each game frame's own drawing, made two vblanks earlier with the hand from
then, stepped back 30 times a second; then the frames were drawn again whole on the PS2's 59.94 a second, between
pictures on another clock: at adaptive sync's 116 a second they came 5 and 12 ms apart in turn, a judder in every
turn). The pictures between take the view's turn out of their moving and turn the picture as one: moved with the
turn in them, a fast turn shrank the picture and cut its batches, snapping to the next frame. The game leaves
out nothing around the eye while it is on (it sends what lies past the view's sides or behind the eye to be clipped,
as Holyland's pictures between draw what its game leaves out behind the player), and the pictures between draw what
the game's frame left out past its edge (triangles wholly off it, batches VU1 drew nothing of, near walls reaching
behind the eye whole: docs/SCENE_RENDERER.md), so the turn ahead is never held. It is large: the game's picture is
about 110 ms behind the hand, so a turn of 1,000 degrees a second is 100 degrees ahead. (Until 2026-12-11 it was held
to 17 degrees, then to 48 with the culling widened that much: past about 450 degrees a second the picture fell up to
60 degrees behind the hand and caught up once the mouse slowed, a drag then a lurch.) A turned
batch's triangles are all clipped by the GPU against the turned view: placed as the GS reads them, a grass blade
beside the eye that the turn took behind it was thrown across the whole screen. The hand moves when the mouse did
(SDL's event time), not when the window read its events (until 2026-12-11 the turn stepped 60 times a second under
120 pictures). `STA_MOUSE_LEAD_PROBE=DEGREES[,TILT]` (developers) turns every picture
by a fixed amount (and tilts it TILT degrees down), scripted and headless too (`--dump-frames`), to check the turn and
what it brings into view. `STA_MOUSE_SWEEP=PIXELS_PER_S[,CIRCLE_S]` (developers) sweeps the mouse steadily to the
right in play (or round a circle once every CIRCLE_S seconds), and `STA_MOUSE_LEAD_LOG=FILE` writes each turned
picture's time and the yaw it shows: under a steady sweep the yaw a shown picture has should rise evenly with its
time. Measured 2026-12-11 at 120 a second, 600 pixels a second
(90 degrees a second), loading a state in the first area: each picture's step off the even one 0.03 degrees
(median) and 0.06 at most, none backwards (before: 1.39 and 1.54, every fourth picture backwards); with the sweep
stopping and starting, the view within 0.1 degrees of the hand two vblanks before, where it had lagged a pass more
while the mouse moved. Measured 2026-12-12 in a window at 116 a second (adaptive sync, a 120 Hz screen) under a sweep
round a circle to 1,200 degrees a second, fitting the yaw each picture shows to the sweep's: the hand 4.4 ms before
the picture is handed out, each picture within 0.57 degrees of that (99th percentile; before: 33 ms, set; 17.5 with the
reads every half millisecond but the vblanks' own pictures turned as the vblank came, 10 to 17 ms before their time).
`STA_MOUSE_LEAD_LOG`'s last column is the lead.

## Walk forward (toggle)

The play action `auto_walk` has no key until the player gives it one (Key Bindings, under Movement). A press walks
forward by itself; the next press stops, and so do walking back, a menu, a message, a load and leaving the window.
Holyland also has a toggle for running; here a full push of the stick, or a key, already runs.
