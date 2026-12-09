# F8: the flash recorder

For a picture that is wrong for a moment (a flicker, one bad frame, a polygon that pops), which a screenshot
misses. The port keeps a copy of every picture of the last two seconds; **F8** writes them out, with the log and
where the player was, into a folder of its own. Ported from Holyland's F8 (2026-12-07).

## What F8 writes

A folder in the captures folder (`captures/` beside where you run the game, `--captures DIR` elsewhere):
`flash_<vblank>_<date>-<time>/`

| file | what |
|---|---|
| `0000.png` ... | the pictures, oldest first: one a vblank, as the renderer read them back (before the window's scaling) |
| `pictures.txt` | each picture's file, vblank, phase (always 0) and seconds before the last: when it was due on the screen (with no window, when it was read back, which lags by the renderer's work) |
| `log.txt` | the last lines of the port's log (as the F1 menu's Log tab has them) |
| `state.txt` | the vblank, the renderer, the seconds kept, the player's area, position, yaw (radians) and HP |

To stand where a recording was made: `--start-area AREA --place V:X,Y,Z,YAW` with the area, position and yaw from
`state.txt` (the player put there at vblank V, once in play: after a new game's menus, about 4700).

A notice over the picture says where it is writing, and again when it is done (and the log says it too). A separate
thread (`sta-flash`) writes the PNG files, so the game goes on; until it is done the recorder takes no new pictures,
and F8 then only says it is still writing. Two seconds of pictures at 640x448 come to about 100 MB of PNG files.

## Options

- `--flash-recorder off|on|SECONDS`: the seconds kept, up to 30. On (2 s) by default with a window; off without one,
  unless asked for (a headless run with `--flash-recorder 2` keeps pictures too).
- The ring is held to 256 MB: at 640x448 that is about 4 s; ask for more and it keeps what fits, and says so.
- Keeping pictures costs a read-back from the GPU each vblank, which the window needs anyway.
- `--debug-at flash@V` presses F8 at vblank V (for a scripted run that should catch the same moment each time).

## Finding the odd picture

`tools/flash_find.py` (from Holyland's, needs Pillow and numpy) looks through a folder for the pictures that differ
from both their neighbours, the "one picture off" ones:

```sh
python3 tools/flash_find.py captures/flash_005800_20261207-164736
```

## Differences from Holyland's

Holyland's folder also has a GS capture of the next vblanks, a quick save and a save state. Citadel has no GS
capture or save states yet, so it writes the pictures, the log and the player's place only. Holyland keeps the
pictures on the GPU; Citadel copies them on the CPU, from the read-back the window already makes.
