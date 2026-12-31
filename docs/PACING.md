# Pacing

How many pictures a second the window gets, and when. Ported from Holyland's pacing (its refresh clock, adaptive
sync, any rate and "drawn when ready", 80a067a8), adapted to Citadel's SDL window.

The game shows its own picture at each PS2 vblank, 59.94 a second. With `--renderer scene` and `--native-draw on`,
the scene renderer can draw pictures between those, with the 3D moved part of the way to the next frame.

## Options

| Option | settings.json | What it does |
|---|---|---|
| `--frame-rate 30` | `"frame_rate": 30` | each game frame shown twice, as the PS2 |
| `--frame-rate 40` to `360` | `"frame_rate": 144` | that many pictures a second (60 is the default) |
| `--frame-rate screen` | `"frame_rate": "screen"` | as many as the screen refreshes (60 when not known) |
| `--vsync` | `"vsync": true` | the window waits for the screen's refresh: no tearing |
| `--adaptive-sync` | `"adaptive_sync": true` | for a VRR screen: VSync, and the rate kept under the top of the screen's range |

The developer menu's frame rate list also has 144 and "the screen's".

40 and 45 (Holyland's 476fdb9b) are for screens they divide: 45 on a 90 Hz one, 40 on a 120 Hz one. With VSync each
picture is timed for every second or third refresh, always the same ones (`port_pacing_refreshes_each`). A vblank with
no picture due draws none, so 40 costs the GPU less than 60 (area 70 at 3x: 1.24 ms a vblank against 1.59). Unlike
Holyland's, a picture is not held back to its turn when it is ready early: it is begun half a refresh before it.

## How the pictures are timed

As Holyland's: every picture on one clock (`port_pacing_clock_moments`, `port/include/port/pacing.h`), and every
picture of the 3D a picture between, the game's frames moved to the picture's own moment. A vblank's own picture is
shown at the clock's first tick at or after the vblank, showing that tick's moment (`PortGsFrame::phase`); each later
tick before the next vblank's is a picture between. At rates that are whole multiples of 60 the ticks are the
vblank's own, halves, thirds or quarters; at other rates the rate's own (144 gives one or two between a vblank). With
the screen's rate and a refresh clock (`port/include/port/refresh_clock.h`, Holyland's, from the times the window's
presents return: with `--vsync` or `--adaptive-sync`) the ticks are the screen's refreshes, each picture due half a
refresh before its refresh, so it is ready for it. Menus move between the game's frames too
(docs/NATIVE_RECORDS.md, UI material and motion coverage). Cuts and scenes that are no game frame show the vblank's own
drawing at its tick.

(Until 2026-12-11 the vblanks' own pictures stayed on the PS2's 59.94 a second and only the pictures between were on
the clock: at a rate that is no multiple of 60, adaptive sync's 116 on a 120 Hz screen, the pictures came 5 and 12
ms apart in turn, and every turn of the camera juddered. Until 2026-12-09 a picture between showed the moment it was
presented at, not the one it was shown at: at 120 Hz the halves came out at a quarter or a half.)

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

## Measured (2026-12-11, a 120 Hz screen, RX 9070 XT)

- `--frame-rate screen --adaptive-sync` (116 a second), a state loaded in the first area, the mouse swept round a
  circle (`STA_MOUSE_SWEEP=3000,1.5`) with instant mouse look: every picture 8.62 ms after the one before (1st and
  99th percentile alike), the yaw's speed changing picture to picture by 55 degrees a second at most; a picture
  between 2.93 ms on the GPU. Before, the same: 5.15 and 11.82 ms (10th and 90th percentile).

## Measured (2026-12-09, a 120 Hz screen, RX 9070 XT)

- `--frame-rate screen --vsync`, through X11, the walk into play: 2,227 pictures between made, 2 left out as late,
  none shown more than half a vblank late; the refresh clock locked at 8.3417 ms (119.88 Hz).
- `--frame-rate 144`: 1.40 moments a vblank offered, none late.
- On Wayland with the window covered: the hold-back guard turned VSync off after 8 presents and the game ran at full
  speed.

## Game speed

`--game-speed N`, settings.json `"game_speed"`, and the developer menu's Game Speed: 1 (the PS2's, the default) to 2,
in quarters. As Holyland's (fccda882, 62010f05; `port/include/port/game_speed.h`):

- The game's whole clock runs N times as fast while the player is in control: every vblank, timer, animation and
  control. The game's side marks each frame of play (`Quick_Frame`, the same "in control" test quick loads use: a
  player, no event, the world's HUD, no menu). Pauses, messages, menus and movies keep the PS2's 1x, from 6 vblanks
  after the play leaves off.
- The music and the sounds keep their normal speed: each vblank mixes the host's share of samples
  (`port_game_speed_audio_frames`; at 1x exactly the samples it mixed before).
- The pictures stay at the host's rate, on its clock: a vblank with no tick in it (shorter than a tick) has its own
  picture drawn but not shown, so VSync never holds the game back.
- `--fast` holds the game to no clock, and the speed does nothing there.

Differences from Holyland: Citadel's settings.json has no sections (`"game_speed"`, not `mods.game_speed`). The
vblanks over the host's rate still draw their picture (Holyland's renderer skips them); only showing it is left out.
STA's areas light up after a load while the player already has control, and that counts as play.

Measured (2026-12-09): a real-time headless run of the walk at 2x took 95.0 s, against 94.97 s for 1x until play
(vblank 4385) and 2x after; opening the pause (Select) returned to 1x at once. In a window with VSync at 2x the play
got 59.4 pictures a second, and the game was never held back.

## On Windows: the game run as a game

As Holyland's (port/include/port/play_priority.h): at the start the process asks Windows 11 not to throttle it
(power throttling, EcoQoS, which slows a process Windows judges to be in the background, and its ignoring the 1 ms
timer then), and the threads the pictures wait for (the game's, the scene renderer's) join Windows's multimedia
scheduling as "Games" tasks (MMCSS), ahead of ordinary threads. The log says what Windows granted ("[port] power
throttling: off for the game"). A power plan the player chose is left alone. Elsewhere nothing is asked.
