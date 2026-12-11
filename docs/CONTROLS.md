# Controls

The keyboard, the mouse's buttons and a game controller all work at once, as the DualShock 2. Each action has four
slots: two for keys or mouse buttons, two for a controller's buttons, triggers or extra buttons. This is Holyland's
binding table (`port/include/port/controls.h`, `port/platform/controls_sdl.c`), cut to what Citadel has.

## The defaults

| Action | Keys | Controller |
| --- | --- | --- |
| D-pad | W A S D | d-pad |
| Cross / Circle / Square / Triangle | Tab / F / E / Q | A / B / X / Y (south, east, west, north) |
| L1 / R1 | left / right mouse button | LB / RB |
| L2 / R2 | wheel up / down | LT / RT |
| L3 / R3 | | stick presses |
| Start / Select | Return / Escape | Start / Back |
| Left stick | | left stick |
| Right stick | (the mouse looks) | right stick |
| Save state / load state | F5 / F7 | |
| Quick save / quick load | F2 / F4 | |
| Flash recorder | F8 | |
| Fullscreen | F11 | |
| Stats panel (`stats_panel`) | F6 | with extended stats on (docs/EXTENDED_STATS.md) |
| Map (`automap`) | M | with the automap on (docs/AUTOMAP.md) |

A gun or bow on the mouse is turned around (Control Types 3 and 4): the button on L1 fires and the one on R1 puts it
away, so that the left button fires. A controller and the keyboard keep the PS2's: R1 fires, L1 puts away.

F1 and L3 + R3 (the player menu, docs/PLAYER_MENU.md), Shift+F1 (the developer menu), Pause and Shift+P (the
profiler) are not rebound.

## Mouse look

In play the window holds the mouse, and moving it turns and tilts the view, on top of the pad's turning (Holyland's
mouse look, `port/include/port/mouse_look.h`). It is let go in the menus, with the developer menu open, when the
game is paused and when the window loses the keyboard. Settings: `mouse_look` (on), `mouse_sensitivity` (1.0 is
0.15 degrees a pixel, 0.05 to 10), `invert_y`. Runs that press buttons by script get none.

A new game starts on Control Type 4 (the PS2 starts on type 1): the left stick moves and steps to the side, the right
stick turns and tilts, and the swing's direction is on L1, R1, L2 and R2. The game's own options change it, and a save
keeps the type it was made with.

## Changing them

In `settings.json` in the data folder (`~/.local/share/citadel`, `%APPDATA%\citadel`, or `STA_DATA_DIR`):

```json
"controls": {
    "trigger_press": 50,
    "invert_stick_x": false,
    "invert_stick_y": false,
    "mouse_look": true,
    "mouse_sensitivity": 1.0,
    "invert_y": false,
    "bindings": {
        "cross": ["key:Space", "mouse:left", "pad:a", "joy:11"],
        "game_save": ["key:F6", "none", "pad:misc1", "none"]
    }
}
```

- `bindings` holds only the actions changed from the defaults, each with its four slots (fewer given: the rest are
  none). Actions: `up down left right cross circle square triangle l1 r1 l2 r2 l3 r3 start select`,
  `left_stick_up` (`_down`, `_left`, `_right`), `right_stick_up` (...), `state_save state_load game_save game_load
  flash_record fullscreen`.
- A binding: `key:NAME` (SDL's key names: `Space`, `Left Shift`, `F6`), `mouse:left|middle|right|x1|x2|wheelup|wheeldown` (a notch of the
  wheel, held a moment as a press),
  `pad:NAME` (SDL's: `a b x y back guide start leftstick rightstick leftshoulder rightshoulder dpup dpdown dpleft
  dpright misc1 paddle1 paddle2 paddle3 paddle4 touchpad`), `trigger:lefttrigger|righttrigger`, `joy:N` (a button
  SDL's mapping of the controller does not name: its joystick button number), or `none`.
- `trigger_press`: how far a trigger is pulled before it presses, 5 to 95 percent (50).
- `invert_stick_x`, `invert_stick_y`: the controller's right stick turned around.
- An unknown action or binding is logged and left as it was. The start's log names the actions rebound.

Runs that are tests (`--headless`, `--press` and the like) keep no settings, so they always have the defaults.

The player menu's Key Bindings section (docs/PLAYER_MENU.md) rebinds every action in play:
`port_controls_set_binding`, and `port_controls_listen` for the next key or button pressed, which
`port_controls_event` takes in the window's event loop before the menus see it. Its Controls section sets the table's
other settings (the right stick's inversion, the triggers' press point, mouse look, its sensitivity, invert Y) by
setting a changed copy of the table. `settings.json` keeps the table as the menu leaves it.

## Low-Latency Mouse Look

As Holyland's instant mouse look (port/include/port/mouse_lead.h): Settings > Controls > Low-Latency Mouse Look,
`"controls": {"mouse_lead": false}`, off by default. With pictures between the game's frames (a frame rate of 60 or
more), every picture of the player's view is drawn turned by what the mouse has moved that the game has not spent yet,
the game's own frames too: the turn is on the screen about two vblanks after the hand, not the game's four or five.
The game's culling is widened by 0.3 rad a side while it is on, so what the turn brings into view is drawn, and the
turn ahead is held to that 0.3 rad (past it the picture would show empty wedges the game never drew). A turned batch's
triangles are all clipped by the GPU against the turned view: placed as the GS reads them, a grass blade beside the
eye that the turn took behind it was thrown across the whole screen. The hand moves when the mouse did (SDL's event
time), not when the window read its events (once a vblank: the turn stepped 60 times a second under 120 pictures).
Not yet: walls so near they reach behind the eye are drawn as VU1's clipper cut them, and those pieces are not turned
(a seam on a very near wall in a fast turn). `STA_MOUSE_LEAD_PROBE=DEGREES[,TILT]` (developers) turns every picture
by a fixed amount (and tilts it TILT degrees down), in a run in a window in real time (not `--fast` or headless,
which give the pictures no time), to check the turn on the game's own batches.

## Not here yet

Holyland's twin-stick and stick turn speed (STA's Control Type 4 is twin-stick, with the game's own turn speed), and its controller layouts:
Shadow Tower Abyss has its own Control Type in its options, which moves the game's actions; a layout of the port's
would need STA's actions under each type.
