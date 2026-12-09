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
due half a refresh before a refresh, so it is ready for the refresh it is shown at
(`port_pacing_refresh_moments`). Its moment is the vblank's own picture's plus the refreshes after the one that
picture is shown at: at 120 Hz always the vblank's half. So every picture on the screen is the same time behind what
it shows. (Until 2026-12-09 a picture between showed the moment it was presented at while the vblank's own picture is
on the screen up to a refresh after its moment: at 120 Hz the halves came out at a quarter or a half, switching every
few vblanks as the refresh clock's guess moved, and motion stepped unevenly: a stutter in every turn.)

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

## Game speed

`--game-speed N`, settings.json `"game_speed"`, and the developer menu's Game Speed: 1 (the PS2's, the default) to 2,
in quarters. As Holyland's (fccda882, 62010f05; `port/include/port/game_speed.h`):

- The game's whole clock runs N times as fast while the player is in control: every vblank, timer, animation and
  control. The game's side marks each frame of play (`Quick_Frame`, the same "in control" test quick loads use: a
  player, no event, the world's HUD, no menu). Pauses, messages, menus and movies keep the PS2's 1x, from 6 vblanks
  after the play leaves off.
- The music and the sounds keep their normal speed: each vblank mixes the host's share of samples
  (`port_game_speed_audio_frames`; at 1x exactly the samples it mixed before).
- The pictures stay at the host's rate. Over it, a vblank's own picture is drawn but not shown, so VSync never
  holds the game back. In-between pictures are timed on the host's clock.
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
