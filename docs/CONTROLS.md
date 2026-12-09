# Controls

The keyboard, the mouse's buttons and a game controller all work at once, as the DualShock 2. Each action has four
slots: two for keys or mouse buttons, two for a controller's buttons, triggers or extra buttons. This is Holyland's
binding table (`port/include/port/controls.h`, `port/platform/controls_sdl.c`), cut to what Citadel has.

## The defaults

| Action | Keys | Controller |
| --- | --- | --- |
| D-pad | arrows | d-pad |
| Cross / Circle / Square / Triangle | Backspace / Return / F / T | A / B / X / Y (south, east, west, north) |
| L1 / R1 | Q / E | LB / RB |
| L2 / R2 | Z / C | LT / RT |
| L3 / R3 | Left Shift / Right Shift | stick presses |
| Start / Select | Escape / Tab | Start / Back |
| Left stick | W A S D | left stick |
| Right stick | I J K L | right stick |
| Save state / load state | F5 / F7 | |
| Quick save / quick load | F2 / F4 | |
| Flash recorder | F8 | |
| Fullscreen | F11 | |

F1 (the developer menu), Pause and Shift+P (the profiler) are the developer's and are not rebound.

## Changing them

In `settings.json` in the data folder (`~/.local/share/citadel`, `%APPDATA%\citadel`, or `STA_DATA_DIR`):

```json
"controls": {
    "trigger_press": 50,
    "invert_stick_x": false,
    "invert_stick_y": false,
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
- A binding: `key:NAME` (SDL's key names: `Space`, `Left Shift`, `F6`), `mouse:left|middle|right|x1|x2`,
  `pad:NAME` (SDL's: `a b x y back guide start leftstick rightstick leftshoulder rightshoulder dpup dpdown dpleft
  dpright misc1 paddle1 paddle2 paddle3 paddle4 touchpad`), `trigger:lefttrigger|righttrigger`, `joy:N` (a button
  SDL's mapping of the controller does not name: its joystick button number), or `none`.
- `trigger_press`: how far a trigger is pulled before it presses, 5 to 95 percent (50).
- `invert_stick_x`, `invert_stick_y`: the controller's right stick turned around.
- An unknown action or binding is logged and left as it was. The start's log names the actions rebound.

Runs that are tests (`--headless`, `--press` and the like) keep no settings, so they always have the defaults.

## Not here yet

Holyland's mouse look and twin-stick (backlog 4), rebinding in a menu (the player menu), and its controller layouts:
Shadow Tower Abyss has its own Control Type in its options, which moves the game's actions; a layout of the port's
would need STA's actions under each type.
