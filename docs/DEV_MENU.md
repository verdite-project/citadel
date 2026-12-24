# The Shift+F1 developer menu

An overlay over the game for working on the port: pause and step the game, see the player and ask for the game's
menus, watch the pad as the game reads it, mix the sound lines, list the EE threads, take a screenshot, and read the
log. Dear ImGui (`third_party/imgui`, release 1.92.9b, as Holyland and Zeptar vendor it) with its SDL3 and
SDL_Renderer backends, drawn into the window over the game's picture. Its looks, keys and layout follow Zeptar's F1
menu (Zeptar's docs/F1_MENU.md). Only with a window: headless runs have none.

The other developer keys: Shift+P, the profiler (docs/PROFILING.md, in RmlUi), and F8, the flash recorder
(docs/FLASH_RECORDER.md).

F1 and a controller's L3 + R3 open the player menu (docs/PLAYER_MENU.md), as in Holyland; this menu moved to
Shift+F1 (2026-12-09) and has no controller chord now.

## 1. Use

| Input | Does |
| --- | --- |
| Shift+F1 (F1 too while it is open) | open / close |
| Escape, Start, or B (with no list open) | close |
| Pause | pause / resume the game, the menu open or not |
| mouse | click, drag, scroll; the menu's window can be moved and resized |
| arrows / d-pad, Enter / A, Escape / B | move, change, back (Dear ImGui's navigation) |
| Ctrl+Tab / Ctrl+Shift+Tab, L1 / R1 | next / previous tab |

While the menu is open the game sees no input (`dev_menu_pad_filter`: no buttons, the sticks centred; a button still
held as it closes is the game's again only once let go). The help of the widget under the mouse or the keyboard /
controller focus is shown under the tabs.

### Pausing and stepping

By default the game **holds still while the menu is open** (Run > Pause While Open). Run > Pause, or the Pause key,
holds it with the menu closed too (a "Paused" badge shows at the top left). The hold is outside the game:
`port_window_present` (at the vblank, under `port_gs_vblank`) keeps presenting the last picture with the menu, about
60 times a second, until it is let go, and the sound output is paused with its queues kept. The game's vblank is not
counted meanwhile, so its time and state never see the pause; the kernel's pacing starts over once it goes on.
Run > Step lets 1, 3 (one of the game's 20 Hz ticks) or 60 vblanks through, then holds again.

## 2. Tabs

| Tab | Section | What |
| --- | --- | --- |
| Run | Game Time | Pause, Step, Pause While Open, Fast (`--fast`, live) |
| | Timing | the vblank and the game's time; pictures a second, mean and worst frame time, a graph of the last 240 |
| | Overlays | FPS counter (top right, the menu closed too) |
| Game | Player | the area, the position (Copy: to the clipboard), HP; Trace Every (`--trace-player N`, live) |
| | Teleport | a map, Go: the player put at its start, keeping progress (`--teleport`, docs/QUICK_SAVES.md) |
| | Open a Game Menu | a menu id of `include/game/ui_types.h` asked for as a map script does (`--event`); refused while the game is busy |
| Input | | the keyboard and controller now, and the pad as the game last read it (with `--press`), buttons and sticks |
| Audio | | the master volume and Muted, then each output line (music and movies, effects, area music, menu sounds): its volume, mute, and the sound queued. The player menu's Sound section's volumes (`port/include/port/volume.h`): settings.json keeps them |
| Kernel | EE Threads | each thread's status, priority, what it waits for, its wakeups and its fiber's stack |
| | VU1 | Programs: C, interpreted, or both compared (`--vu1`, live), with the check's counts |
| | EE Memory | the EE bus clock; the C heap's largest free block |
| Picture | Renderer | the renderer and its scale (`--renderer`, `--scale`: chosen at the start), the picture's size, the frame dumps |
| | Motion | Frame Rate 30 or 60 (`--frame-rate`, live; 60: pictures between, the scene renderer with native draws), Native Draws (`--native-draw`, live), PS2 Scanout (`--ps2-scanout`, live), Flicker Filter (`--flicker-filter`, live; the game's softening pass, off) |
| | Window | Fullscreen (F11 too); Sharp Pixels (nearest-neighbour scaling); Save PNG: the last picture, without the menu, as `citadel_VBLANK.png` in the working folder |
| Log | | the last 1024 lines of `port_log` (`port/platform/log_ring.c`): filter, follow, copy, clear |

Menu 41, the ending, is only opened over the running game that way: the session does not end and no clear data is made.
`tools/ending_test.py --disc ISO` reaches it as a player does: the last map (`--start-area 150`), its last creature killed
as by the player's last blow (`--kill VBLANK:ID`), then the creature's own script, the movie, the credits, the clear
data's save, the title and that save in play.

Nothing else the menu changes is saved: each run starts with the defaults. The Audio tab's volumes are the
exception: they are the player menu's (Sound), kept in settings.json as the player menu's are (not in a test run).

## 3. Code

| File | What |
| --- | --- |
| `port/include/port/dev_menu.h` | the window's side: init, events, the pad filter, the hold, the drawing |
| `port/ui/dev_menu.cpp` | the shell: opening and closing, the input, the hold, the window, the tab bar, the footer, `--dev-menu-shot` |
| `port/ui/dev_menu_tabs.h` | what the shell gives the tabs: the `Session`, `heading`, `row_label`, `help`, `report`, `frame_times` |
| `port/ui/dev_menu_tabs.cpp` | the tabs, one function each, and the tabs table |

The tabs read and change the port only through its own interfaces: `port_kernel_thread_view` (kernel.c),
`port_dev_player_view` and `port_dev_event_request` (dev_events.c), `port_input_devices` and `port_input_last`,
`port_volumes` / `port_volume_set` (volume.h) and `port_audio_out_queued_frames`, `port_window_set_sharp`, and the
log ring.

To add a tab: write its function in `dev_menu_tabs.cpp` and add a row to `tabs`. To add a row to a tab: `row_label`,
the widget, then `help` with its help line.

## 4. Testing

`--dev-menu-shot TAB@VBLANK[,...]` opens the menu on TAB at that vblank and, four pictures later, writes the window
(the menu over the game) to `dev_TAB_VBLANK.png` in the working folder, then closes it. Several at one vblank are
taken in turn while the game is held:

```
out/linux-clang/citadel --disc ../sta-decomp/baserom/sta_jp.iso --fast --frames 7600 \
    --press 600:circle --press 1500:start --press 1800:circle --press 2400:circle \
    --press 3000:circle --press 3300:cross --press 3600:cross --press 4300:start \
    --dev-menu-shot run@7000,game@7000,input@7000,audio@7000,kernel@7000,picture@7000,log@7000
```
