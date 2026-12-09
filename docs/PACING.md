# Pacing

How many pictures a second the window gets, and when. Ported from Holyland's pacing (its refresh clock, adaptive
sync, any rate and "drawn when ready", 80a067a8), adapted to Citadel's SDL window.

The game shows its own picture at each PS2 vblank, 59.94 a second. With `--renderer scene` and `--native-draw on`,
the scene renderer can draw pictures between those, with the 3D moved part of the way to the next frame.

## Options

| Option | settings.json | What it does |
|---|---|---|
| `--frame-rate 30` | `"frame_rate": 30` | each game frame shown twice, as the PS2 |
| `--frame-rate 60` to `360` | `"frame_rate": 144` | that many pictures a second (60 is the default) |
| `--frame-rate screen` | `"frame_rate": "screen"` | as many as the screen refreshes (60 when not known) |
| `--vsync` | `"vsync": true` | the window waits for the screen's refresh: no tearing |
| `--adaptive-sync` | `"adaptive_sync": true` | for a VRR screen: VSync, and the rate kept under the top of the screen's range |

The developer menu's frame rate list also has 144 and "the screen's".

## How the pictures between are timed

`port/include/port/pacing.h`. At rates that are whole multiples of 60 the moments are the vblank's halves, thirds
or quarters, as before. At other rates they are the rate's own clock ticks (144 gives one or two a vblank, 1.4 on
average). A tick within half a tick of a vblank's own picture is left out: that picture stands for it.

With `--vsync` and the screen's rate, the window learns when the screen really refreshes
(`port/include/port/refresh_clock.h`, Holyland's, from the times its presents return), and each picture between is
due half a refresh before a refresh, so it is ready for the refresh it is shown at.

Adaptive sync's cap (`port/include/port/adaptive_sync.h`, Holyland's): the screen's rate less rate²/3600, so 138 at
144 Hz, 224 at 240 Hz. Turning VRR on is the system's job (on Linux, the compositor's setting); without it,
`--adaptive-sync` is plain VSync.

## Differences from Holyland

- Holyland presents from its own Vulkan presenter and reads the screen's vblank times from the system. Citadel's
  window is SDL's renderer, which presents on the game's thread: the refresh times come from when VSync presents
  return, and only with `--vsync` on.
- A window covered by other windows: KDE's Wayland compositor holds each VSync present back about 50 ms, which
  would slow the whole game to 20 frames a second. After 8 presents in a row held past 2.5 refreshes, the window
  stops waiting for the screen, and waits again when it is shown, restored or focused.
- "Drawn when ready" (Holyland's renderer starts each picture once the GPU has room and never drops one for being
  late) is its renderer's own; Citadel's scene renderer already makes pictures between on pull, and timing them
  half a refresh ahead is the part that ports.

## Measured (2026-12-09, a 120 Hz screen, RX 9070 XT)

- `--frame-rate screen --vsync`, through X11, the walk into play: 2,227 pictures between made, 2 left out as late,
  none shown more than half a vblank late; the refresh clock locked at 8.3417 ms (119.88 Hz).
- `--frame-rate 144`: 1.40 moments a vblank offered, none late.
- On Wayland with the window covered: the hold-back guard turned VSync off after 8 presents and the game ran at full
  speed.
