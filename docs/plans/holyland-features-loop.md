# Holyland's features in Citadel: the loop (2026-12-09, stopped 13:21)

## Summary (stopped 2026-12-09 13:21)

The owner meant the loop to end at 13:00 on 2026-12-09, not 2026-12-10 as this plan had it; it was stopped at 13:21,
after round 44. 44 rounds, all on `holyland-features`, in draft PR #8 into main (https://github.com/verdite-project/citadel/pull/8).
Every round kept the walk's 8 default dumps byte-identical to the base; ctest ends at 53/53, also under ASan+UBSan.
Each round's log below lists what was done, its checks and its deviations from Holyland. Open at the stop:
- Instant mouse look (backlog 26, off by default): walls near enough to reach behind the eye are not turned (VU1's
  clipper pieces); not tried with a real mouse.
- Teleport places only each map's start (STA's map files are not read).
- The game side's changed lines (work/) were never linted, per the rules.


The owner's goal: port Holyland's features to Citadel as they exist in Holyland, adapted to Shadow Tower Abyss.
Branch `holyland-features` off `main` (7f88732). One loop, worked by one session, one item at a time.

## Rules (each round)

1. Read this file. Take the first backlog item not done (blocked on the owner: skip it, note why under "For the owner").
   An item too big for one round continues next round; write where it stands in the log.
2. Read Holyland's final version first (`../holyland`: the files, `git log` on them, docs/port/*.md, docs/plans/*.md);
   match its design and names, deviate only where Citadel forces it, and write the deviation in the log.
3. Do the item whole: header first for a new module; code; a unit test for logic testable alone; docs and `--help`.
   New options are off (or the game's look) by default, and then the pictures do not change: the walk's
   `--dump-at` frames byte for byte against the branch's base.
4. Checks: build without warnings, ctest, ASan + UBSan (out/linux-clang-asan) on changed code touching memory,
   parsing, input or threads, Vulkan synchronisation validation for renderer changes, clang-tidy (bugprone-*,
   clang-analyzer-*) on the changed lines. Write which ran and which did not.
5. Commit on `holyland-features` (no Co-Authored-By, no AI credit, no session URL). Never touch `main`
   or other branches, never rewrite history, never force-push. The owner asked (2026-12-09 12:40) for a draft PR into
   main kept up to date: it is #8 (https://github.com/verdite-project/citadel/pull/8). After each round's commit,
   `git push origin holyland-features` and update #8's body (its commit list: `gh pr edit 8 --body-file`). Keep it a
   draft; never merge it or mark it ready.
6. Write the result in the log below and the next round's starting point.
7. Keep going. Do not stop the loop or wait on the owner for anything short of a real decision only they can make;
   pick the sensible option, write it in the log, and move on (blocked: skip to the next item).
8. Do not crash the owner's PC (16 cores, 15 GB RAM, /home ~70 GB free, /tmp a small tmpfs): build with
   `nice -n 10` and `-j 8`; one game process at a time, under `systemd-run --user --scope -p MemoryMax=6G` (ASan runs
   too); `timeout` on every run; no stress runs of the GPU, no windows unless an item needs one (then short);
   dumps under out/, deleted when a round is done, out/ never past 10 GB; check `df` and `free` at each round's start.
9. After 12:15 on 2026-12-10 start no new item; the last round writes the summary at the top of the log and stops the loop.

Practical: disc ../sta-decomp/baserom/sta_jp.iso; `--saves` an empty scratch folder (never the owner's saves/ or
~/.local/share); dumps under out/ (the /tmp quota is small). The scripted walk into the first area:
`--headless --fast --frames 7000 --press 600:circle --press 1500:start --press 1800:circle --press 2400:circle
--press 3000:circle --press 3300:cross --press 3600:cross --press 4300:start --press 5400:lup:700
--press 6200:lleft:240 --press 6600:lup:1500`; `--start-area N` for other areas (tools/sta_runs.py AREAS).

## Backlog (in order)

1. Data folder (per OS, `citadel`), version string from git, crash note (Holyland data_dir.c, version.c.in, crash_note.c).
2. Save states, quick save and quick load anywhere, their history (savestate.c, quicksave.c, quick_history*.c,
   quick_info.c, game/quicksave.c); game restart (game_restart.c).
3. Key bindings in settings.json, four slots an action, controller layouts, extra buttons, invert right stick,
   trigger press point (port/sdk/controls.c, controller_layouts.c, walk_keys.c).
4. Keyboard and mouse look (mouse_lead.c), twin-stick controls, stick turn speed (twin_stick.c): STA's own turn/look.
5. Widescreen with the HUD placed as Holyland does (game/widescreen.c and the renderer's side).
6. Field of view (game/fov.c).
7. Draw distance (game/draw_distance.c).
8. Anti-aliasing FXAA / SMAA / SMAA T2x, anisotropic filtering (present_vk_screen.cpp, the scene renderer).
9. Screen shaders: the retro look and the tape's faults (screen_shader.c, shaders).
10. Pacing: refresh clock, adaptive sync, unlocked rate, drawn when ready (refresh_clock.c, adaptive_sync.c, 80a067a8).
11. Game speed.
12. Problem reports (port/report/, docs/port/PROBLEM_REPORTS.md).
13. The player menu (F1, RmlUi, port/ui/settings_rows.cpp, docs/port/PLAYER_UI.md) over the settings above.
14. Game-side extras where STA allows: HUD fade when idle, extended stats, automap.
15. The player menu's later parts, as Holyland's: Key Bindings section, controller pictures in the prompts, menu
    sounds, the "how to open" hint, Pause While Open.

Added 2026-12-09 10:16, the first fifteen done: Holyland's menu rows for what Citadel already has and its menu does
not show, then the parts earlier rounds left for later, in the order they would matter to a player.

16. The menu's Controls section, as Holyland's: invert the right stick, the triggers' press point, mouse look, its
    sensitivity, invert Y (all in `PortControls` since rounds 7 and 8, settable only in settings.json).
17. The screen shader's own settings in the menu, as Holyland's Graphics rows: CRT (mask, curvature, scanlines,
    brightness), Retro (presets, pixels, colour depth, dithering, tint, gamma, contrast, colour, scanlines, curvature,
    vignette, brightness), VHS (the tape's faults), each shown with its shader.
18. Quick save and quick load in the menu, with the earlier saves (Holyland's General rows over quicksave.c and
    quick_history.c).
19. The far-left band in a wide picture (21:9, and a field of view past the game's): rounds 12 and 13.
20. The first-start setup (Holyland's onboarding), over the settings above.
21. The automap's ways between areas: round 27.

Added in round 40 (the list above done), from Holyland's modules Citadel lacks, small and self-contained first:

22. Key pictures: the keyboard's keys and mouse buttons drawn as pictures in the menu (key_pictures, key_glyphs).
23. Asking the system to run the game as a game (play_priority.c).
24. Teleport for developers: the maps' places, from the map files (teleport.c), if STA's map files hold them.
25. Pictures between the game's frames above 30 (frame_interp.c, interp_camera.c): large; Citadel's pacing first
    (docs/PACING.md) to see what it already has. Done before this loop: Citadel draws them (round 43 found).
26. Instant mouse look (mouse_lead.c): the mouse's turn drawn into the pictures between. Part 1 round 43; part 2,
    the renderer, next.
Not taken: mods, hands, signs, update notice, disc list and check, emulator card import (King's Field IV's or
Holyland's launcher's; Citadel has none of them), the cheats and the trailer's camera (Holyland's own tools).

## For the owner

## Log

### Round 1 (2026-12-09 03:00): data folder, version, crash note (backlog 1, done)

- `port/platform/data_dir.c` + header: Holyland's rule table cut to Citadel (STA_DATA_DIR, %APPDATA%\citadel,
  $XDG_DATA_HOME/citadel, ~/.local/share/citadel, "citadel"). settings.json (now written whole then renamed, as
  Holyland), the memory card (`--saves` default) and captures (`--captures` default) live there.
- Deviations: no launcher, builds folder, macOS or old-name moves (Citadel has none of them). Instead of Holyland's
  move of old folders, the first start that makes the data folder *copies* the working folder's settings.json and
  saves/ into it (Citadel kept them there until now; a copy loses nothing). `data_dir_make_folders` is public (the
  settings and captures make the folder with it).
- `port/include/port/version.h`, `version.c.in`, `tools/build_rev.cmake`: STA_VERSION and `git describe`; the log's
  first line names the build, says when it is not optimized, and names the data folder.
- `crash_note.c` + header and the Windows crash report (SetUnhandledExceptionFilter, module+offset, the callers
  unwound) as Holyland's. Nothing sets a note yet (Holyland's notes are in its PC renderer's pipeline compiles).
- Checks: build clean, ctest 26/26 (new data_dir test: rules, the copy once, nothing under STA_DATA_DIR), a game run
  with a fake HOME (copied, log line right), the same under ASan+UBSan (no reports), clang-tidy bugprone/analyzer on
  the new files (one stream warning fixed) and the changed files (only old findings, not on changed lines).
  Not run: the Windows build and its crash report (no Windows here); pictures not compared (no rendering touched).
- Next: backlog 2, save states and quick save.

### Round 2 (2026-12-09 03:10): save states, part 1 (backlog 2, under way)

- Holyland's save states ported: `port/include/port/savestate.h`, `port/platform/savestate.c` (header, LZ4 blocks,
  build id, background writer), `state_begin.c`/`state_end.c` around the game's and the decomp SDK's objects,
  `-no-pie`; each part's state function (memory, fibers, kernel, heap, DMAC, VIF1, VU1, GS, pad, CD, SIF, libc,
  memory card, sound). F5 / F7, `--state-save-at`, `--state-load`. `file_replace.c` and `lz4_block.c` copied
  (settings.json now uses port_replace_file).
- Deviations: no DMA-controller thread call or sound lock (Citadel runs both on the game's thread); slots only, no
  file targets (Holyland's are for its quick saves and flash recorder, not ported yet); the parts are a table; the
  disc is named by a hash of its volume descriptor; a state names its renderer and loads only into it (Holyland
  could hand VRAM between its renderers). The GS front end (gs.c) keeps no GIF path state in Citadel: the renderers
  do, so the GS part is the renderer's (`PortGsRenderer::state`).
- Found: VU1's memory pointers are set only by the game's VU1 reset: set again on load. gs.c's own vsync count is in
  the state (the dumps are named by it).
- Checks: build clean, ctest 27/27 (file_replace test added), `tools/state_test.py --renderer gs`: 20 of 20 pictures
  after the load byte-identical, also under ASan+UBSan (only paraLLEl-GS's own UBSan reports, in both runs).
- Next: the scene renderer's state (its CPU copy of GS memory, the GPU's copy and surfaces, pictures between), then
  quick saves in the game's own format (game/quicksave.c) if STA's save image allows.

### Round 3 (2026-12-09 03:30): save states, part 2: the scene renderer (backlog 2, under way)

- The default renderer takes states, as Holyland's own renderer (`pcr_state`): the GS's memory, the CLUT, a transfer
  under way, the front end's registers (`gs_front_state`). Saving is a message on the renderer's thread
  (`StatePart`): the vblank's work so far recorded with a spill of every block only a surface holds
  (`Builder::spill_for_state`), the GPU's copy read back, the state written (`Builder::state`). Loading lets go of
  every surface, texture and kept frame and starts a fresh builder (`Memory::restore`).
- Found: the CLUT's hash (texture keys) must be made again on load.
- Not exact, as Holyland's own renderer: depth is floats on the GPU and whole numbers in a state, so after a load a
  few depth ties come out the other way and a blend of the frame before carries it (a few thousand pixels within 3
  levels by vblank 6000). The game itself goes on exactly (paraLLEl-GS still 20 of 20). The saving run's pictures
  are byte for byte a plain run's. Documented; `state_test.py --near N` reports how far.
- Checks: build clean, ctest 27/27 (scn_core_test: the builder's state round trip, a transfer resumed), state test
  scene (12/20 exact, rest within 3) and gs (20/20), the scene one under ASan+UBSan (no reports) and Vulkan
  synchronization validation (no messages), clang-tidy bugprone/analyzer on changed lines (3 fixed).
  Not run: pictures against main's build (no drawing path changed), the native renderer (no states; F5 says so).
- Next: quick saves in the game's own format (Holyland's game/quicksave.c) if STA's save image allows, then game
  restart; otherwise backlog 3.

### Round 4 (2026-12-09 03:50): quick saves in the game's format, part 1 (backlog 2, under way)

- Holyland's quick saves ported: `port/include/port/quicksave.h`, `port/platform/quicksave.c` (requests, files,
  messages, `--quick-save-at`, `--quick-load`), `quick_info.c` + header (the PC block, little-endian), and the game's
  side as a new file in the patched game, `src/game/core/quicksave.c` (`Quick_Frame`, called by the main loop and
  the menu loop). F2 saves, F4 loads (slot 0), in play; loads also on the title screen.
- STA's own pieces: the image is `Save_StoreGame`'s (a save point's 0x7C20 bytes); saving puts the card buffer and
  the player data back afterwards, so the game goes on untouched; loading checks the chunk headers against the
  game's own, then `Save_ParseGameImage` + `Game_RequestLoadedGame` as the title menu's card load.
- Deviations: `port_quick_read` fills the game's buffer (game code's `free` is the PS2 heap's, so no host malloc
  across); the PC block holds STA's fields (area, cunes; no level, neighbour map or live world); slots only.
  Not yet: the exact state beside each quick save, the history, the live world, teleports, a slot menu.
- Checks: build clean, ctest 28/28 (quick_info test), `tools/quick_test.py` (written; the pictures after a quick save
  byte-identical to a plain run's; load in play and from the title screen put the player back a step from where
  saved: the game's own rounding), also under ASan+UBSan (no reports; that build before the lint fixes), a damaged
  file refused, clang-tidy bugprone/analyzer on the new files and changed lines (5 fixed).
  Not run: Windows; the game's F2/F4 in a window (the keys only call the same requests).
- Next: the exact state beside each quick save (save states to files), then the quick save history.

### Round 5 (2026-12-09 04:10): quick saves, part 2: the exact state beside each (backlog 2, under way)

- Save states take files of their own (`port_state_request_save_file`, `_load_file`, `port_state_file_usable`), as
  Holyland's; `save`/`load` take a slot or a path.
- A quick save removes the old `quick<N>.stastate` and asks for a state at that vblank's end; a quick load asks
  `port_quick_load_exact` first: when this build made the state, and it is not older than the image, the whole game
  comes back from it; otherwise the save image is loaded as before. As Holyland's.
- Checks: build clean, ctest 28/28, `tools/quick_test.py` (now five runs: the load in play and from the title screen
  exact, the image loaded when the state is removed; a quick save's run still byte-identical to a plain one), the
  same under ASan+UBSan (no reports), clang-tidy on changed lines (clean). Not run: Windows.
- Next: the quick save history (Holyland's quick_history.c), then game restart if STA has a clean way.

### Round 6 (2026-12-09 04:25): quick saves, part 3: the history (backlog 2, done but restart)

- Holyland's quick save history ported: `port/include/port/quick_history.h`, `quick_history_rules.c` (the rule, and
  Holyland's test of it unchanged), `quick_history.c` (the files). Each quick save to a slot is copied to
  `quicksaves/history/history-<n>.staquick`, its state copied beside it by the state writer
  (`port_state_request_save_file_and_copy`), and the folder thinned by the rule.
- Quick saves take files too (`port_quick_request_load_file`, `port_quick_file_info`, `--quick-load FILE`).
- Found: after a load the game sets the player's area to 0 until it finds the floor under him: the check after a
  load now waits for the area (five seconds at most).
- Deviations: STA's areas for KF4's maps; no automap/hands files (not ported yet); history loads only by
  `--quick-load FILE` until the player menu (backlog 13).
- Checks: build clean, ctest 29/29 (quick_history test), `tools/quick_test.py` (seven runs: as before, plus five saves
  in a row keep the newest three with their states, and the history's newest loads exactly), the same under
  ASan+UBSan (no reports; that build before the copy loop's lint fix, the normal build after it passed again),
  clang-tidy on new files and changed lines (one stream finding fixed). Not run: Windows.
- Next: game restart if STA has a clean way (Holyland's game_restart.c); then backlog 3, key bindings.

### Round 7 (2026-12-09 04:50): key bindings (backlog 3, done; game restart moved to 13)

- Backlog 2's game restart moved to the player menu (13): Holyland restarts to apply a mod or a disc chosen in its
  menu; Citadel has neither the menu nor the mods yet, so a restart has nothing to start it.
- Holyland's binding table ported: `port/include/port/controls.h`, `controls_sdl.c` (table, names, devices),
  `controls_json.c` (settings.json's "controls", only the changed actions written), `controls_none.c` (headless
  builds). Four slots an action (two keys or mouse buttons, two controller), extra buttons (`joy:N`, paddles),
  trigger press point, invert right stick. The port's keys (F2 F4 F5 F7 F8 F11) are actions too, in a table in
  window_sdl.c. Defaults are Citadel's old keys exactly. docs/CONTROLS.md.
- Deviations: no controller layouts (STA's own Control Type option moves the actions; Holyland's layouts are KF4's
  actions); no walk keys (Holyland's instant WASD acceleration is for KF4's walking buttons; STA's WASD is already
  the stick at full throw); no rebinding UI (the player menu); no mods' keys; developer keys (F1, Pause, Shift+P)
  stay fixed.
- Checks: build clean, ctest 29/29 (settings test: binding text both ways, bad text, ids, settings round trip, only
  changed actions written, partial and wrong slots), settings test under ASan+UBSan, a 25 s run with rebound
  controls in settings.json (offscreen window: read, two actions logged rebound, an unknown action skipped, the file
  left unchanged), clang-tidy on the new files and changed lines (clean; only cJSON's own header warns). Not run:
  keys or a controller pressed for real (nothing outside the program can press SDL's keys in a test), Windows.
- Next: backlog 4, keyboard and mouse look, twin-stick, stick turn speed (needs STA's turn and look).

### Round 8 (2026-12-09 05:05): mouse look (backlog 4, done)

- Holyland's mouse look: `port/include/port/mouse_look.h`, `mouse_look.c` (motion from the window's thread to the
  game's through atomics), the window holding the mouse (relative mode) while the game is in play, the keyboard is
  the window's and the developer menu is shut, let go a quarter second out of play. The game adds the turn in
  Player_Update after the pad's turn and tilt and before its own tilt limits (STA: yaw positive right, tilt taken as
  negative up; wrong, it is positive up: turned around 2026-12-30). Settings: mouse_look (on, as Holyland's), mouse_sensitivity, invert_y.
- Deviations: no instant mouse look (Holyland's mouse_lead draws the turn into the pictures between frames, which
  Citadel does not make); no twin-stick or stick turn speed of the port's: STA's own Control Type 4 is twin-stick
  (left stick moves and strafes, right stick turns and tilts), at the game's speed; no click to take the mouse back
  (it is held again when play comes back).
- Checks: build clean (the decomp headers' typedef warnings are as before), ctest 30/30 (mouse_look test: pixels
  to radians, invert, sensitivity, a jump held; settings test: the mouse settings both ways and out of range),
  both under ASan+UBSan, `tools/quick_test.py` all passed (the walk through Player_Update, scripted so no mouse
  look), clang-tidy on mouse_look.c and changed port lines clean. Not run: a mouse moved for real (no way to move
  SDL's mouse from a test), clang-tidy on the five lines in player.c (decomp file), Windows.
- Next: backlog 5, widescreen with the HUD placed as Holyland does.

### Round 9 (2026-12-09 05:20): widescreen, part 1: the wider world (backlog 5, under way)

- Holyland's shapes header and test ported (`port/include/port/widescreen.h`, `tests/widescreen_test.c`), the shape in
  use (`port/platform/widescreen.c`: the window's size for Fill), `--widescreen[=SHAPE]`, settings.json
  "widescreen", the window showing the frame at the shape. docs/WIDESCREEN.md.
- STA's side: Camera_UpdateView's two projections squeezed across (scale_x = the squeeze, clip_w / the squeeze), the
  model frustum's sides widened; Gfx_SphereInFrustum follows the projection already. STA has a Screen Ratio of its
  own (16:9 anamorphic, letterboxed): held at 4:3 while the port's widescreen is on.
- Seen: 16:9, 21:9, 32:9 dumps of the walk's last corridor at vblank 6500 against 4:3: the same height, more on
  each side. Known: the HUD stretched (part 2: Holyland's 2D squeeze); at 21:9 and 32:9 a darker band at the far
  left (the same in paraLLEl-GS: the game's), to look at with the 2D.
- Checks: build clean, ctest 31/31 (widescreen test as Holyland's; settings: widescreen both ways, a bad name),
  both under ASan+UBSan, clang-tidy on new and changed port lines clean. With widescreen off the game's numbers are
  unchanged (x / 1.0f, scale 1.0f). Not run: the window at a shape for real (headless dumps only), Windows.
- Next: widescreen part 2, the 2D squeezed (Holyland's gs.c marks and PORT_GS_REG_WIDESCREEN), then the renderer's
  scale across.

### Round 10 (2026-12-09 05:25): widescreen, part 2: the 2D squeezed (backlog 5, under way)

- `port/platform/gs_squeeze.c` (header first, `port/include/port/gs_squeeze.h`): Holyland's read_gif and squeeze_x
  as a module of their own. gs.c squeezes a copy of each 2D packet; with widescreen off it reads only (the game's
  packets untouched). STA's 2D comes through VU1's program at 0x786 on PATH1, so vu1.c marks those kicks 2D
  (`port_gs_kicks_2d`); PATH2 and PATH3 are 2D always.
- Found on the way: STA sets TEX0 on PATH2 and draws on PATH1, so the GS's registers are tracked as one set, not per
  path (else every 2D texture looked like the frame's picture and nothing was squeezed). Two rules of STA's own:
  runs of vertices wholly off the frame stay off (parked scroll bars), and a textured strip's or sprite's vertex
  past the edge is cut at it, UV and Y in proportion (menu art the PS2's scissor cut, which otherwise reached
  into the sides).
- Seen: dumps at 16:9 against 4:3 at vblanks 1000-6500 (title, menus, settings, the opening text, the HUD in
  play): the 2D the same as 4:3 in the middle, the world wide around it, fades to the edges.
- Checks: build clean, ctest 32/32 (gs_squeeze test: squeezed, fills, other offset, frame picture, other path,
  parked, 4:3, a sprite and a strip cut, PACKED and REGLIST), both under ASan+UBSan; the ASan game at 16:9 through
  the menus with no reports; clang-tidy on the new files and changed lines clean. Widescreen off: 8 dumps
  byte-identical to before. No .clang-format in the project (style by hand). Not run: a window, Windows.
- Next: widescreen part 3, the renderer's scale across (`port_shape_scale_x`); the HUD against the edges as
  Holyland's later.

### Round 11 (2026-12-09 05:45): widescreen, part 3: drawn finer across (backlog 5, under way)

- Holyland's renderer scale across (`port_gs_native_scale_x`): the scene renderer's one scale split into across and
  down (its builder, push constants, the draw, mesh, fill, spill and scanout shaders, scissors, surface sizes, the
  readback); the renderers' `open` takes both (`port/include/port/gs_backend.h`). gs.c picks the scale across with
  `port_shape_scale_x` when widescreen is on.
- Deviations: no `--native-widescreen` switch (Citadel's widescreen always shows the frame at its shape; Holyland's
  final default is on); held to 3 across (`PORT_GS_SCALE_MOST`: the scene renderer's pictures are 2048 square);
  the shape at the renderer's start only (a live change needs a restart, as `--scale` does here).
- Seen: 16:9 at --scale 1 draws 1280 x 448, at --scale 2 1920 x 896; menus, HUD and the corridor drawn right.
- Checks: build clean; ctest 32/32, under ASan+UBSan too; the ASan game at 16:9 --scale 2 through the walk, no
  reports; Khronos validation with sync validation (VK_LAYER_VALIDATE_SYNC=1) over the walk, off and at 16:9: no
  errors or hazards, one warning (ShaderOutputNotConsumed, the fill shader into depth) the same with widescreen off,
  so older than this; clang-tidy on changed lines clean. Widescreen off: the walk's 8 dumps at --scale 1 and 2 at
  --scale 2 byte-identical to the round's base. No unit test (the choice is port_shape_scale_x, already tested,
  and a clamp). Not run: a window, Windows.
- Next: widescreen's last part, the HUD against the wide picture's edges as Holyland's HUD areas, if STA's HUD
  can be told apart in the 2D; else close item 5 and go on to 6 (field of view).

### Round 12 (2026-12-09 06:20): widescreen, part 4: the HUD against the edges (backlog 5, done)

- Holyland's HUD areas (already in widescreen.h) put to use: `--widescreen-hud-centred`, settings.json
  "widescreen_hud" (corner, centred, 16:9, 21:9; corner by default, as Holyland's), `port_widescreen_hud_inset`.
- Holyland's marks: Hud_DrawMain (game/ui patch) writes `PORT_GS_REG_WIDESCREEN` (0x7E) by A+D into its chain around
  the HUD, only with widescreen on, as STA's own register writes are (GsPkt_BeginAD, SetReg, Flush). Deviation:
  STA draws its gauges and stance figure in one batch, so one mark of its own (`PORT_WIDESCREEN_HUD_SIDES`) sends
  each piece (a sprite, or a run) to the edge on its side of the middle; Holyland marks _HUD_LEFT and _HUD_RIGHT.
  The message box is flushed before the mark (Msg_Draw draws its own text), so it stays centred.
- Seen: 16:9 walk: gauges at the top left corner, the stance figure at the bottom right; centred: as part 2; the
  opening text centred. 21:9: the far-left band is still there and is not 2D (written in docs/WIDESCREEN.md as left).
- Checks: build clean; ctest 32/32 (gs_squeeze: the HUD by side, a centred area, back to 2D after; settings:
  widescreen_hud read, written, a bad name), under ASan+UBSan too; the ASan game at 16:9 through the walk, no
  reports; clang-tidy on changed lines clean after a guard (an analyzer division by zero it could not rule out).
  Widescreen off: the walk's 8 dumps byte-identical to the round's base. Not run: a window, Windows; Vulkan
  validation (no renderer change).
- Item 5 done but the far-left band. Next: 6, field of view (Holyland's game/fov.c).

### Round 13 (2026-12-09 06:35): field of view (backlog 6, done)

- `port/include/port/fov.h` + `port/platform/fov.c` (header first): Holyland's port_fov_scale, pure
  (`port_fov_scale_of`) and of `port_options.fov`; `tests/fov_test.c`. `--fov N` (30 to 120), settings.json "fov".
- STA's side: Camera_UpdateView's two focal lengths times the scale; Mdl_Draw's frustum side divided by it.
  Deviation: STA's own field is 75 (game_settings.fov), Holyland's game's 64; the scale is of the focal length (the
  same as scaling x and y together) so the bow scope's zoom stays relative.
- Seen: the walk at 50, 75, 100, and 100 at 16:9: zoomed, as before, wider with no models missing at the sides.
  A clue for the far-left band: it shows at --fov 100 in 4:3 too, so it is something tied to the field, not to the
  widescreen; still to find (docs/FIELD_OF_VIEW.md, docs/WIDESCREEN.md).
- Checks: build clean; ctest 33/33 (fov test; settings: fov read, written, out of range), under ASan+UBSan too; the
  ASan game at --fov 110 and 16:9 through the walk, no reports; --fov 200 and abc refused; clang-tidy on the changed
  lines clean. Default: the walk's 8 dumps byte-identical to the round's base. Not run: a window, Windows.
- Next: 7, draw distance (Holyland's game/draw_distance.c). Worth a look on the way: the far-left band, now that
  it is known to follow the field.

### Round 14 (2026-12-09 06:25): draw distance (backlog 7, not ported: skipped)

- Holyland's draw distance pushes the game's fog out (only the far term of near + far / w, so the same fog k times
  as far) and the far plane with it. STA's view ends in its fog and darkness too: the map's parts are cut at
  `sys->cull_far` (3000 by default) and the fog (Light_UpdateFog: a range of 500 to 3600 in the first area) goes
  black before that.
- STA's fog does not scale the same way. Its VU1 programs put the fog, FTOI12 shifted left by one, into XYZF2's
  w (vu1_mesh.c), so a large fog also sets the ADC bit and the triangle is not drawn. Tried in a throwaway build
  (no commit) on the walk's corridor: start x4 and scale /4 darkened everything (the fog came nearer); start /4
  and scale x4 lit the near wall and dropped the corridor behind (the ADC). Doing it right needs the fog block's
  layout at VU1 0xBE worked out from the program, which is a round of its own, for little: STA's view ends in
  darkness that the fog only finishes.
- Left as it was; nothing committed but this note. Next: 8, anti-aliasing and anisotropic filtering.

### Round 15 (2026-12-09 06:10): anti-aliasing, part 1: FXAA (backlog 8)

- `--antialias off|fxaa` and settings.json `"antialias"`; `port/include/port/antialias.h` the methods' table, as
  Holyland's. A new optional renderer call, `set_antialias` (gs_backend.h), given the option after open.
- The scene renderer: the scanout into a per-slot `drawn` image when FXAA is on, then `scn_fxaa.comp` into the
  picture. The FXAA itself is Holyland's `pcr_fxaa.h`, its reads made a macro so they stay inside the picture.
- Deviations: a compute pass (Holyland's is a fragment pass in its presenter), and only the scene renderer has it.
  SMAA, SMAA T2x and anisotropic filtering are left for the next rounds (docs/ANTI_ALIASING.md says why
  anisotropic does not carry over directly).
- Checked: the walk's 8 default dumps byte-identical to a stash-built base; FXAA's pictures looked at (edges
  softened, nothing else); Vulkan validation with sync checks on an FXAA run (no messages but the old
  ShaderOutputNotConsumed); ctest 33/33 and the ASan build's 33/33; clang-tidy on the changed lines (none); the
  settings test covers the new setting and the name table.

### Round 16 (2026-12-09 06:17): anti-aliasing, part 2: SMAA 1x (backlog 8)

- `--antialias smaa`: `third_party/smaa` copied unchanged from Holyland's (MIT, iryoku/smaa 71c806a); its three
  passes as compute (`scn_smaa_edges/weights/blend.comp` over `scn_smaa.glsl`). The edge and weight images and the
  lookup textures are made at SMAA's first use and shared by the slots; the textures' upload is recorded once.
- The scene renderer's descriptor set gained binding 9 (a third sampled image, for SearchTex); the pool's sampled
  images went from 2 to 3 per set.
- Deviations: compute, not fragment passes, so SMAA's discard becomes "no edge written" (the edges cleared first
  besides); SMAA T2x not ported: it needs per-pixel motion and a jittered 3D, which the scene renderer does not have.
- Checked: the 8 default dumps byte-identical to a stash-built base (after the layout change); SMAA's pictures looked
  at (edges smoothed, texture kept); Vulkan validation with sync on an SMAA run (only the old
  ShaderOutputNotConsumed); ctest 33/33, ASan build 33/33; clang-tidy on the changed lines (none).
- Next: anisotropic filtering is the rest of item 8 (docs/ANTI_ALIASING.md: it does not carry over as Holyland's).

### Round 17 (2026-12-09 06:25): anisotropic filtering (backlog 8, done)

- `--anisotropy 1|2|4|8|16` and settings.json `"anisotropy"` (`port/include/port/anisotropy.h`); a new optional
  renderer call `set_anisotropy`. Holyland's is `--native-aniso`; renamed as Citadel's "native" is its other renderer.
- STA's textures, counted over the walk: every textured primitive MMAG and MMIN linear, MXL 0. So Holyland's rule
  (anisotropic only where the game asked mipmapped) would cover nothing: here every bilinear triangle's texture gets
  it (`Draw::grazing`), the 2D's sprites not.
- Textures get all their levels while it is on (`create_image`'s levels, one view a level), made on the GPU by
  `scn_levels.comp` with Holyland's alpha-weighted 2 x 2 rule, after each decode or upload, stand-ins too; decoded
  whole then (the levels need every texel). Samplers with anisotropy made at first use; the device enables
  samplerAnisotropy where offered.
- Checked: the 8 default dumps byte-identical to a stash-built base; pictures at 16 looked at (far planks and floor
  smoother, nothing else); Vulkan validation with sync at 16, 30 and 60 pictures a second (it found uploaded textures
  made without storage use: fixed; then only the old ShaderOutputNotConsumed); ctest 33/33, ASan 33/33 and the ASan
  build's option parsing; clang-tidy on the changed lines (none). Not unit-tested: the levels rule is a shader (the
  option's validation is, in the settings test).
- Next: 9, screen shaders.

### Round 18 (2026-12-09 06:37): screen shaders (backlog 9)

- `--screen-shader off|scanlines|crt|crt_curved|crt_hyllian|retro` and settings.json `"screen_shader"` with its 23
  settings (`port/include/port/screen_shader.h`, `port/platform/screen_shader.c`: one table of names, ranges,
  defaults and units drives settings.json, the defaults and the shader's constants). A new optional renderer call
  `set_screen`.
- Holyland's shaders copied and turned into compute (gl_FragCoord to frag_coord, the picture's size said, a shared
  compute entry), run as the scene renderer's last pass: scanout, then anti-aliasing, then the screen shader (a
  second per-slot image where both are on; Hyllian's lines in a shared RGBA16F image).
- Deviations (forced): Citadel's window is SDL's renderer, which takes no shaders, so the shaders run on the picture
  at its own size, not the window's (scanlines want --scale 2 or more); the tape's clock counts pictures. The push
  constants grew to 132 bytes, so the layout's range is now the GPU's most up to 256 (128 before); with a GPU of
  128 the shaders are not made and that is said.
- Not yet: a menu for them (backlog 13), and the retro presets Holyland's menu has.
- Checked: the 8 default dumps byte-identical to a stash-built base; every shader's pictures at --scale 3 looked at
  (scanlines, both Lottes CRTs' masks, Hyllian's beams and mask, retro's 5-bit dither); Vulkan validation with sync
  on SMAA + Hyllian at --scale 2 (only the old ShaderOutputNotConsumed); ctest 34/34 with the new
  screen_shader_test (grid, table, constants, the struct's size) and the settings test's new keys; ASan 34/34;
  clang-tidy on the changed lines and the new files (one finding, an integer division made explicit).
- Next: 10, pacing.

### Round 19 (2026-12-09 06:43): pacing (backlog 10, done)

- `--frame-rate` now takes 30, any rate from 60 to 360, or `screen`; new `--vsync` and `--adaptive-sync`, all three
  in settings.json (`"frame_rate": "screen"`, `"vsync"`, `"adaptive_sync"`) and the developer menu's list (144 and
  the screen's added). `port/include/port/pacing.h` (new): the rate for a screen and the moments between a vblank's
  pictures, as a clock's ticks. Holyland's `refresh_clock` and `adaptive_sync` copied unchanged, with their tests.
- The window (`window_sdl.c`) learns the screen's rate from SDL, turns VSync on where asked and feeds the refresh
  clock from when its presents return; at the screen's rate with VSync, pictures between are timed half a refresh
  before each refresh (Holyland's "drawn when ready" timing). The rate is set again once the window has opened.
- Deviations (forced): SDL's renderer presents on the game's thread, so refresh times come from VSync presents, not
  the system's vblank times; Holyland's renderer-side "drawn when ready" (start when the GPU has room, never drop
  late) is its renderer's own and not ported. New, not Holyland's: on KDE Wayland a covered window's VSync presents
  are held ~50 ms each (the game fell to 20 frames a second), so after 8 held presents running the window stops
  waiting and starts again when shown, restored or focused.
- Checked: the 8 default dumps byte-identical to a stash-built base; real-window runs on the 120 Hz screen (screen
  rate + VSync through X11 into play: 2,227 pictures between made, 2 late, clock locked at 119.88 Hz; 144: 1.40
  moments a vblank; Wayland covered: the guard turned VSync off, full speed); ctest 37/37 with the new pacing,
  adaptive_sync (16 checks) and refresh_clock (341 checks) tests and the settings test's new keys; ASan+UBSan
  37/37; clang-tidy on the changed lines and new files (one finding, a float loop counter, fixed). Vulkan validation
  not run: the renderer change is one clamp on the rate. docs/PACING.md.
- Next: 11, game speed.

### Round 20 (2026-12-09 07:06): game speed (backlog 11, done)

- `--game-speed N` (1 to 2 in quarters), settings.json `"game_speed"`, the developer menu's Game Speed.
  `port/include/port/game_speed.h` (new): the kernel paces the vblanks at the game's seconds over the speed,
  re-anchored when it changes (Holyland's kernel); the speed holds only while the play was marked within 6 vblanks.
  The game side's mark: `Quick_Frame` (patched game loop) marks played while the player is in control
  (`Quick_InControl`, the quick load's test, now one function), stopped otherwise.
- Sound keeps real time: the SE and BGM players mix the host's share of a vblank (`port_game_speed_audio_frames`,
  1x's samples exactly as before, a unit test says). The pictures stay at the host's rate: over it the vblank's own
  is taken but not shown (`port_pacing_own_shown`), pictures between on the host's clock.
- Deviations: settings.json is flat (`"game_speed"`, Holyland `mods.game_speed`); vblanks over the host's rate still
  draw (Holyland's renderer skips them), only the show is left out; Holyland's fade and map-change tests have no STA
  counterpart in play (STA's areas light up with the player in control: counted as play).
- Checked: the 8 default dumps byte-identical to a stash-built base; a real-time headless walk at 2x took 95.0 s
  (expected 94.97: 1x until play at vblank 4385, 2x after); Select's pause stopped the mark at once; in a window
  (X11, VSync, 120 Hz) at 2x the play got 59.4 pictures a second and the game was never held. ctest 38/38 with the
  new game_speed_test and new pacing/settings checks; ASan+UBSan 38/38; clang-tidy on the changed lines (port and
  the game file's build copy): clean. Vulkan validation not run: no renderer change. docs/PACING.md "Game speed".
- Next: 12, problem reports.

### Round 21 (2026-12-09 07:19): problem reports (backlog 12, done)

- The developer menu's Report a Problem (F1, Overlays tab) and `--debug-at report@V`: a zip in
  `<data folder>/reports/` (system, run, environment, settings, log, screenshot, saves; redacted) and GitHub's issue
  form opened filled in (Where in the game, Details), with the zip's folder. `port/include/port/problem_report.h`
  (new), `port/report/` (Holyland's report_text, report_bundle, zip_archive, pc_facts as they are, but the names;
  system_facts and problem_report written for Citadel), `.github/ISSUE_TEMPLATE/report.yml` (Holyland's form,
  adapted), docs/PROBLEM_REPORTS.md.
- New hooks: `PortGsRenderer::describe` (the scene renderer's GPU and driver), `port_gs_describe`,
  `port_window_facts` and `port_window_open_url` (SDL's, and none without it), the log ring's first 64 lines, the
  game side's place (`Quick_Frame` asks `port_report_wants_place`). libchdr's miniz now builds its deflate
  (`MINIZ_DEFLATE_APIS`, as Holyland's).
- Deviations (forced): no launcher, so no crash report and the log is the port's own lines unless `STA_GAME_LOG` names
  a file of the game's output; no quick save where the player stands (slots only) and no F10 state dump, so Where
  comes from the quick save's facts; the developer menu until the player menu (backlog 13).
- Checked: the 8 default dumps byte-identical to a stash-built base; reports made headless and in a window (Where,
  GPU, displays, controller, screenshot; the user's name and home folder nowhere in the zip or link); Vulkan
  validation on a report run: clean; ctest 39/39 with Holyland's report_test (34 checks) and the log ring's new
  checks; ASan+UBSan 39/39 and a game run making two reports: clean; clang-tidy on the changed lines (three findings
  fixed: an atoll, a widening multiplication, an enum's zero) and the game file's lines: clean.
- Next: 13, the player menu.

### Round 22 (2026-12-09 07:34): the player menu (backlog 13, done; its later parts are 15)

- F1 or L3 + R3 opens the player menu, as Holyland's: Display (Fullscreen, Widescreen, HUD Placement, Field of View,
  Sharp Pixels), Graphics (Frame Rate, VSync, Adaptive Sync, Anti-Aliasing, Anisotropic Filtering, Screen Shader),
  Gameplay (Game Speed), Report a Problem (Make a Report). Keyboard, controller (held directions repeat, the left
  stick) and mouse. The game sees no input and holds still while it is open; a button held as it closes reaches the
  game only once let go. docs/PLAYER_MENU.md.
- Holyland's as they are: `menu_model` and its test. Holyland's, cut down: `setting_row.cpp`, `rows_rml` (no key
  bindings or pictures yet). Citadel's own: `settings_rows.cpp` (the rows), `player_menu` (input and page, from
  Holyland's player_ui.cpp), `res/menu.rml` / `menu.rcss` (Holyland's layout and palette, Barlow).
- Interface added: `ui::SettingRow`, `SettingTab`, `RowSource`, `SettingsRows`, `setting_tabs()`, the `row_*`
  functions (settings_rows.hpp); `rows_rml`, `help_rml`, `rml_escaped` (rows_rml.hpp); `ui::PlayerMenu` (load,
  event, open, close, press, shown, update); `port_overlay_holds_input`, `port_overlay_holds_game`,
  `port_overlay_menu_show`, `port_overlay_menu_press` (overlay.h); `port_gs_set_antialias`, `port_gs_set_anisotropy`,
  `port_gs_set_screen_shader` (platform.h, now also gs.c's start-up path); `port_window_set_vsync` (window.h);
  `--debug-at menu, menu-down, menu-right, menu-next, menu-confirm`.
- Deviations: the developer menu moves to Shift+F1 and loses its L3 + R3 chord (Holyland has no developer menu);
  no King's Field art or Mincho face (Citadel's own look in Holyland's layout); no Pause While Open row yet (always
  holds the game; opened by `--debug-at` it does not, so later entries still come); key bindings, controller
  pictures, sounds and the hint left for 15. The overlay library builds as C++20 (std::span, as Holyland's).
- Checked: the 8 default dumps byte-identical to a stash-built base; windowed pictures of every section, an open
  list, a live Widescreen change and a toggle; ctest 41/41 (new ui_menu, ui_rows); ASan+UBSan 41/41 and a game run
  driving the menu (lists, toggles, VSync on live, every section): clean; Vulkan validation while changing
  anti-aliasing, anisotropy and every screen shader live: no errors, one warning that was there before the menu
  (ShaderOutputNotConsumed-DynamicRendering, a pipeline writing a colour with no colour target, from the first
  frames); clang-tidy on the changed lines: four findings (a table built at start-up that could throw) fixed.
  Not checked: F1 and L3 + R3 pressed for real (no tool here sends keys to the window; `--debug-at` drives the same
  model and holds).
- Next: 14, game-side extras.

### Round 23 (2026-12-09 07:52): HUD fade (backlog 14, under way)

- `--hud-fade dim|hide` (settings.json `hud_fade`, the player menu's new Interface tab): the HUD (lamps, HP and MP
  bars and numbers, the body figure) fades after 4 s idle and comes back on a swing, a shot, a spell, the lamps
  filling, a raised gun, a hit or healing, an equipment change, or after a menu or load. Off by default.
  docs/HUD_FADE.md.
- Holyland's design: its timing (`port/platform/hud_fade.c`, the same constants and climb) and its wake rules read
  from the game each HUD frame (`work/src/game/ui/hud_fade.c`, new, in ui.patch); the HUD drawn through STA's own UI
  alpha (`Ui_SetAlphaClamped`) in `Hud_DrawMain`, the messages drawn first at full alpha.
- Interface added: `port/include/port/hud_fade.h` (`PortHudFade`, `port_hud_fade_choice`, `port_hud_fade_from_name`,
  `port_hud_fade_set`, `port_hud_fade_wake`, `port_hud_fade_alpha`); `port_options.hud_fade`;
  `PortSettings.hud_fade`; the game's `HudFade_Update` (ui.h).
- Deviations: STA's HUD has no breath bar, minimap, hand-key cross or timers; STA attacks with the right stick and
  guns with R3, so the lamps and the arm's state wake it (not Holyland's button presses); a raised gun keeps the HUD
  shown; the setting is a top-level key (Holyland's `mods.hud_fade`) and its names live in the header, as
  widescreen's do. `port_hud_fade_set` forgets the last wake so a change from off shows at once with no climb.
- Checked: the 8 default dumps byte-identical to a stash-built base; headless walks with dim (a quarter at 6500) and
  hide (gone, then back on raising the gun, a shot taking a lamp); ctest 42/42 (new hud_fade; settings_test reads,
  rejects and round-trips hud_fade); ASan+UBSan 42/42 and a game run with the fade and a shot: clean; clang-tidy on
  the changed port lines: clean; on the game file's lines: one narrowing fixed. No Vulkan validation (no renderer
  change). Not seen: the HUD Fade row in a window (the menu's rows are the same code as round 22's, tested there).
- Next: 14 goes on: extended stats, then the automap where STA allows.

### Round 24 (2026-12-09 08:08): extended stats (backlog 14, under way)

- `--extended-stats` (settings.json `extended_stats`, Interface > Extended Stats): F6 (`stats_panel`, a new host
  action) shows a panel of the stats base and with the equipment, the six attack values, HP / MP / weight, the lamps,
  each ailment's level, time left, immunity and resistance, and each slot's item and wear; a hit log low on the left
  (the last 5 s: "Hit N" / "Took N", the HP left, "killed"); the bar of the creature last hit at the top (10 s). Off
  by default. docs/EXTENDED_STATS.md. `--debug-at stats@V` presses F6.
- Holyland's design: a snapshot the game side fills (`port_stats_sample`), hits found by comparing HP frame to frame
  (`port_stats_track`, called from `Hud_DrawMain`) into a host ring, an overlay that reads both.
- Interface added: `port/include/port/stats.h` (`PortStatsSnapshot`/`Item`/`Ailment`, `PortStatsHit`,
  `port_stats_sample`, `port_stats_hit_add`, `port_stats_hits`, `port_stats_target`, `port_stats_hits_clear`,
  `port_stats_track`, `port_stats_set_on`, `port_stats_toggle_panel`, `port_stats_panel_open`);
  `port/ui/stats_text.hpp` (`stats_item_name`, `stats_frames_text`, `stats_panel_rml`, `stats_hit_log_rml`,
  `stats_target_rml`); `port/ui/stats_overlay.hpp` (`ui::StatsOverlay`: load, update, shown);
  `port_options.extended_stats`, `PortSettings.extended_stats`, `ACTION_STATS_PANEL`. Changed while implementing:
  the ring and the switch went into one file, port/platform/stats.c (planned as stats_hits.c); the text moved out of
  the overlay into stats_text so it can be tested without RmlUi.
- Deviations: STA's own numbers (no level, experience, spells or regeneration in STA); the Japanese disc's item
  names are Shift-JIS, which the overlay's font cannot draw, so they show as "Item N"; RmlUi, not Dear ImGui; nothing
  added to the game's own menus; any HP the player lost is a hit taken; one switch, not one per part.
- Checked: the 8 default dumps byte-identical to a stash-built base; the panel in a window (stats, attack, weight
  1.1 / 52.5, the pistol's wear 21 / 21); in area 12 a creature hit the player twice and the log showed "Took 124"
  twice, 628 to 504 to 380, as the game's HP. Not seen: a hit dealt and the creature's bar (in two tries the
  creatures stayed out of the pistol's reach; same comparison as the hits taken, and the bar's text is unit-tested).
  ctest 44/44 (new `stats`, `ui_stats`; settings_test reads and round-trips extended_stats); ASan+UBSan 44/44, and a
  game run with the panel and hits: nothing in the new code (findings only in the original script.c, light.c,
  sfx_draw.c, as before); clang-tidy on the changed port lines: clean; on the game file: four signed-char reads
  fixed. No Vulkan validation (no renderer change).
- Next: 14 goes on: the automap where STA allows.

### Round 25 (2026-12-09 08:29): the automap, its map (backlog 14, under way)

- `--automap` (settings.json `"automap"` object, Interface > Automap and five minimap rows): a floor plan of the
  player's area, built from the area's own collision mesh, that fills in as the player explores; a minimap in a
  corner while in play, the full map on M (`automap`, a new host action) with the game held. Off by default.
  docs/AUTOMAP.md. `--debug-at automap@V` opens it without holding the game, for scripted pictures.
- Holyland's design: its three parts (game side reading the meshes and the player each frame; host side with the
  plan, fog and settings; the view), its plan (cells, up to four floors one over another, a seen bit a floor), its
  names. Its minimap settings (corner, size, zoom, opacity), its full map holding the game.
- Interface added: `port/include/port/automap.h` (`PortAutomapSettings`, `port_automap`, `port_automap_defaults`,
  `port_automap_set_on`; `port_automap_full_open`, `_set_full_open`, `_toggle_full`, `_toggle_full_for_tools`,
  `_holds_game`; `PortAutomapLayer`, `PortAutomapPlan`, `port_automap_plan`; `port_automap_build_begin` / `_floor` /
  `_wall` / `_end`, `port_automap_show`, `port_automap_forget`; `PortAutomapPlayer`, `port_automap_set_player`,
  `port_automap_player`); `port/ui/automap_draw.hpp` (`MapView`, `MapRect`, `MapArrow`, `automap_full_view`,
  `automap_mini_view`, `automap_rects`, `automap_arrow`); `port/ui/automap_view.hpp` (`register_automap_element`,
  `ui::AutomapView`); the game's `Automap_Poll` (ui.h); `PortSettings.automap`; `ACTION_AUTOMAP`. Changed while
  implementing: `port_automap_clamped` dropped (settings.json clamps each key); `_toggle_full_for_tools` added (the
  held game stopped a scripted run); the player's "in play" goes stale on the host side after 10 vblanks.
- Deviations: the game side hands triangles to the host, which rasterises them (Holyland builds in game/automap.c),
  so the plan is unit-tested alone; the plan is in each area's own frame (STA shifts its world between areas); the
  cell is 100 units (STA's areas are up to ~15,000 across); RmlUi rectangles, north up, no rotating minimap; "Area N"
  titles (the names are Japanese); no hazard kinds (STA's floor types not named yet).
- Not yet (next rounds): markers (doors, items, enemies, ways out), the fog kept with the saves and forgotten on a new
  game (now it lasts the run: a new game or another save in the same run keeps what was seen), cheats.
- Checked: the 8 default dumps byte-identical to a stash-built base; a temporary dump of area 10's and 12's plans
  matched their caves with the player in place; in a window, the minimap (edges, arrow) and the full map in area 12.
  ctest 46/46 (new `automap`, `ui_automap`; settings_test reads, clamps and round-trips the "automap" object);
  ASan+UBSan 46/46, and game runs with the automap in areas 10 and 12: nothing in the new code (area 12 shows
  findings in the original actor.c:929 and enemy_list.c:216, the same without the automap); clang-tidy on the
  changed lines: a null check, two widening casts, a narrowing and two static colours fixed (RmlUi's own headers
  not linted). No Vulkan validation (no renderer change).
- Next: 14 goes on: the automap's markers and the fog kept with the saves.

### Round 26 (2026-12-09 09:03): the automap's map kept with the saves (backlog 14, under way)

- What was explored of each area now outlasts the run, as Holyland's: `automap/live.bin` in the data folder (5 s
  after a change, and at the end), a copy beside each quick save and its history copy (`<file>.automap`), and one
  with each memory card save (`automap/card<port>_<slot>.bin`); loading any of them brings its map back, a new game
  forgets every area's. docs/AUTOMAP.md.
- Holyland's design: its files and their times (live.bin, 5 s, at exit, per save, beside quick saves, removed with
  them), the fog as bytes read whole or not at all, "a save made with the automap off leaves the map as it is".
- Interface added (port/include/port/automap.h): `port_automap_serialize`, `port_automap_deserialize`,
  `port_automap_fog_version`; `port_automap_files_poll`, `port_automap_new_game`, `port_automap_card_saved`,
  `port_automap_card_loaded`, `port_automap_beside_saved`, `port_automap_beside_loaded`,
  `port_automap_beside_removed` (port/platform/automap_files.c, new). Changed inside: an area keeps its fog (seen
  and walked bits, walked now kept apart from the layers) across a rebuild of the same shape, and an area's fog can
  be held before the area is built; plan versions are never reused; freed places are reused (a test showed 200
  loads of an unbuilt area used up the 64 places before).
- Deviations: a new game is the game's own `Save_StartNewGame` (Holyland watches for the title); a run's first use
  of the files decides whether live.bin is read (found while checking: a new game or a load before the first poll
  would have had live.bin read over it); the card files are named by card port and slot (STA has two cards);
  no save state hook (Citadel's exact quick loads go through quicksave.c, which brings the map back).
- Checked: the 8 default dumps byte-identical to a stash-built base; a walk with a quick save wrote live.bin and both
  `.automap` copies (340 bytes); a second run quick loaded from the title and its full map showed the corridor
  explored at once; a third, a new game with an old live.bin in place, started with nothing explored and wrote its
  own (188 bytes). ctest 46/46 (automap_test: round trip, rebuild keeping fog, reading onto built plans, damaged
  and foreign bytes refused with nothing changed, places reused); ASan+UBSan 46/46 and the save and load runs:
  nothing in the new code; clang-tidy on the changed lines: two assignments in a condition rewritten. Not run: a
  memory card save and load (they need the game's save menus driven; one call each). No Vulkan validation.
- Seen, not changed: the first area's corridor shows a comb of single cells along its east edge (thin floor
  triangles there); harmless, to look at with the markers.
- Next: 14 goes on: the automap's markers (doors, items, enemies, ways between areas).

### Round 27 (2026-12-09 09:22): the automap's markers (backlog 14, under way)

- Markers on the map where their place was seen: items placed in the area and still lying there, corpses to
  search, and breakables or containers with an item in them; done ones and those on another floor faint; a legend
  in the full map's heading. docs/AUTOMAP.md.
- Holyland's design: markers built by the game's side from the area's own records, a few times a second, kinds and a
  DONE flag, shown only where the fog was lifted, drawn over the plan.
- Interface added (port/include/port/automap.h): `PORT_AUTOMAP_MARK_ITEM`, `_REMAINS`, `_CONTAINER`, `_KINDS`,
  `PORT_AUTOMAP_MARK_DONE`, `PORT_AUTOMAP_MARKERS`, `PortAutomapMarker` (kind, flags, x, y, z),
  `port_automap_set_markers`, `port_automap_markers`; port/ui/automap_draw.hpp `automap_marker_rects`. Changed while
  implementing: an EXIT kind with a strip (x, z, width, depth, map) was built and taken out again (below).
- Deviations: STA's kinds (no doors, switches, saves, people or enemies: STA's trigger objects do not say which they
  are); breakables marked only when they hold an item (area 41 has 51, mostly empty scenery); no hover labels (the
  overlays take no mouse), a legend instead. No ways between areas: STA's area links are wide stretches of floor
  that stream the next area in (area 12's covered half its map as strips), not doorways; placing real ones needs the
  neighbouring area's floor. A probe of areas 10, 12, 22, 33 and 41 gave the counts.
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, area 12's remains and area 41's
  two items and remains, on the full map and the minimap. Not seen: a container marker (none in the parts walked;
  unit-tested), an item's marker going when it is picked up. ctest 46/46 (ui_automap: markers seen or not, faint
  when done or on another floor, bad kinds and places left out; automap: markers kept per area, the same list not
  drawn again, clamped, an empty or NULL list); ASan+UBSan 46/46 and game runs in areas 12 and 41 with the full map:
  nothing in the new code (a NULL-with-size-0 memcmp/memcpy guarded before it ran); clang-tidy on the changed lines:
  clean. No Vulkan validation.
- Next: backlog 14 is done as far as this round's scope goes (HUD fade, extended stats, the automap's map, fog
  kept, markers); ways between areas noted for later. Next round: backlog 15, the player menu's later parts.

### Round 28 (2026-12-09 09:38): the player menu's Key Bindings (backlog 15, under way)

- F1's menu has a Key Bindings section, as Holyland's: Reset to Defaults, then a row for each action under The
  Controller's Buttons, The Sticks and The Port's Own, each with its four slots (two keys or mouse buttons, two
  controller inputs). Left / Right choose the slot; Enter, Cross or a click waits for the next key or button (F1 or
  five seconds stop it), Delete or Square empties it; the keys along the bottom say so. It works at once and
  settings.json keeps it. docs/PLAYER_MENU.md, docs/CONTROLS.md.
- Interface added (port/include/port/controls.h): `port_controls_set_binding`, `port_controls_listen`,
  `port_controls_listening`, `port_controls_listen_cancel`, `port_controls_event` (Holyland's names; the SDL event
  taken first in window_sdl.c's loop). port/ui/settings_rows.hpp: `SettingRow::action`, `row_slot_text`,
  `row_slot_listening`, `RowSource::slot_text` / `slot_listening` (defaults: none). Changed while implementing: none.
- Also fixed: the menu's list had no scrollbar style, so RmlUi's took the list's whole width once a section was
  longer than the page, and every row shrank to its text (Holyland's scrollbar style added). settings.c now takes the
  bindings from the table in use (they were the file's only).
- Deviations: every action shown (Holyland: those in use); the help keeps its column (Holyland: an intro, no help
  column); slots read "Pad A" (no pictures yet); a right click is still Back (Holyland's empties the slot).
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, the section, a slot waiting
  ("..."), its prompts and note, the Display and Report sections unchanged by the style fixes, and Reset to Defaults
  run. Not checked in a run: a real key pressed into a slot (no way to send keys to the window here: unit-tested)
  and settings.json written (test runs keep no settings, by design). ctest 46/46 (ui_rows: the slots' RML, the
  chosen and waiting slot, Confirm and Clear; settings: a slot set, out of range ignored, a key and a controller
  button listened for, a key refused by a controller slot, Delete, F1, a release passing, cancel); ASan+UBSan 46/46
  and a game run through the section: nothing; clang-tidy on the changed lines: one finding (a static that could
  throw), fixed. No Vulkan validation (no renderer change).
- Next: backlog 15 goes on: controller pictures, the menu's sounds, the "how to open" hint, Pause While Open.

### Round 29 (2026-12-09 09:48): the player menu's controller pictures (backlog 15, under way)

- Once a controller is used, the menu's prompts show its buttons as pictures in its family's look (PlayStation's,
  Xbox's, a Switch's), and the Key Bindings' controller slots show the buttons as pictures (of the controller last
  used, or the first one open). docs/PLAYER_MENU.md.
- Holyland's module copied whole: port/ui/pad_glyphs.hpp/.cpp and tests/ui_pad_glyphs_test.cpp (only "kf4.rcss" read
  "menu.rcss" in comments); Kenney's three Input Prompts fonts (CC0) under port/ui/res/fonts, their license under
  third_party/kenney_input_prompts with a README.
- Interface added: `PadFamily`, `PadButton`, `pad_family`, `pad_button_of_binding`, `pad_glyph_rml`, `pad_fonts`
  (Holyland's, unchanged); `RowSource::slot_rml` (a slot as a picture, default none), `SettingsRows::set_pad_family`;
  `--debug-at menu-playstation` (the menu's input "pad-playstation", "pad-xbox", "pad-nintendo", "keyboard").
  Changed while implementing: none.
- Deviations: no section keys in Citadel's sidebar to draw; no first-start setup to show them in.
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, the Key Bindings page with the
  keyboard's prompts and then a PlayStation controller's (Cross Set, Square Empty, Circle Back, L1 R1 Section,
  Options Close), and the slots' pictures (a PlayStation controller was connected here, so they were its own from the
  start). ctest 47/47 (ui_pad_glyphs: Holyland's, each family's face buttons against SDL's own labels; ui_rows: a
  slot's picture written as RML, not escaped); ASan+UBSan 47/47 and a game run through the page: nothing;
  clang-tidy on the changed lines and the copied module: clean. No Vulkan validation (no renderer change).
- Next: backlog 15 goes on: the "how to open" hint, Pause While Open, the menu's sounds.

### Round 30 (2026-12-09 09:53): the menu's "how to open" hint (backlog 15, under way)

- At each start, until the menu is opened, a small plate in the top right corner shows F1 (or L3 + R3 as the
  controller's pictures) and "Settings": 8 s from the start of play, 5 s again when a controller is connected,
  following the input in use; never under --press. docs/PLAYER_MENU.md.
- Interface added: port/ui/menu_hint.hpp (`MenuHint`: `tick`, `pad_connected`, `used`, `found`, `disable`, `shown`,
  `waiting`, `rml`); `PlayerMenu::update_hint`; port/ui/res/hint.rml / hint.rcss. Changed while implementing:
  `waiting()` added (the controllers are looked up only until the hint starts), and `update_hint` split from `update`
  (the overlays draw nothing unless something shows, so the hint is ticked before that is decided).
- Deviations: the hint is its own small page (Holyland's is the menu's document with `body.closed`); the start of
  play is 120 vblanks of Citadel's clock (Holyland's two seconds of its game's clock).
- Checked: the 8 default dumps byte-identical to a stash-built base (scripted: no hint); in a window without --press,
  no hint at vblank 60, the plate with L3 + R3 (a PlayStation controller here) at 200, none at 760. ctest 48/48
  (ui_menu_hint: the start, 8 s and 5 s, the keys following the input, found, scripted); ASan+UBSan 48/48 and an
  unscripted game run with the hint and the menu opened: nothing; clang-tidy on the changed lines: clean. No Vulkan
  validation (no renderer change).
- Next: backlog 15 goes on: the menu's sounds (STA's own menu sounds), Pause While Open.

### Round 31 (2026-12-09 09:59): Pause While Open (backlog 15, under way); menu sounds put off

- Gameplay has a Menu heading and Pause While Open, as Holyland's: on (the default, as before), the menu holds the
  game; off, the game goes on under it, the menu still taking the keys and the controller. settings.json
  `"pause_when_open"` (Holyland's name). docs/PLAYER_MENU.md.
- Interface added: `PortOptions.pause_when_open`, `PortSettings.pause_when_open` (last, so the positional
  initialisers elsewhere stay right). Changed while implementing: none.
- Menu sounds put off (rule 7): Citadel's hold stops the sound driver whole (`hold_game` pauses the audio out), and
  the game's sounds start in `Snd_Update`, a game frame; Holyland's sends its menu sound to the driver at once. Doing
  it means letting the menu's sounds through the hold (the game's own `SndCh_PauseAll` for its voices, and a way to
  run the driver's commands with no game frame). Noted in docs/PLAYER_MENU.md; a later round may take it.
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, the row and its help. Not checked
  in a run: the game going on under the menu with the row off (menus opened by --debug-at never hold the game, and
  test runs keep no settings). ctest 48/48 (settings: the key read, a non-bool ignored, written back); ASan+UBSan
  48/48 and a game run turning the row over: nothing; clang-tidy on the changed lines: clean; clang-format rewrapped
  the settings initialisers it touched. No Vulkan validation (no renderer change).
- Next: backlog 15's remaining parts are the first-start setup and the mods page (Holyland's; Citadel has no mods);
  look at the plan's backlog for the next item.

### Round 32 (2026-12-09 10:04): the player menu's sounds (backlog 15, done)

- The menu makes STA's own menu sounds, as Holyland's makes King's Field IV's: the cursor's for a move, the choice's
  for opening and choosing, backing out's for closing a list or emptying a slot, the pause menu's close for closing
  the menu, the refusal for something that cannot be done; heard while the menu holds the game. docs/PLAYER_MENU.md.
- How (Citadel forces a different path from Holyland's): Citadel's sound driver runs only in game frames, and a held
  game has none, so the sound is played by the port's effects mixer from the game's bank directly:
  `work/src/game/ui/menu_sounds.c` (PC-only) finds the voice as `Snd_StartRequest` and `Se_SetVoiceParams` do (the
  sound's `snd_se_defs` entry, its group's port, the port's driver channel, set and sequence) at the volume
  `Snd_Update` and `Se_CalcVoiceParam` give a centred full-volume sound at the game's option; the mixer plays it on
  4 slots of its own into a new audio line, `AUDIO_LINE_MENU`, which `port_audio_out_pause` leaves playing (the other
  lines are unbound from the device, their queues kept, where before the device was paused); the window's hold loop
  mixes it while the game is held, the vblank otherwise.
- Interface added: port/include/port/menu_sounds.h (`PortMenuSound`, `port_menu_sound`, Holyland's names, STA's
  sounds, two kinds more: OPEN, CLOSE); port/include/port/se_player.h `SE_PLAYER_MENU_SLOTS`,
  `se_player_start_menu`, `se_player_menu_mix`; `AUDIO_LINE_MENU` (and its row in the developer menu's mixer);
  `--debug-at menu-sound`. Changed while implementing: `port_menu_sound` returns whether it played (for the debug
  action's log).
- Found while testing: the menu mix used the channel volumes before the mixer's first vblank had set them (silent);
  it sets them first now, as the vblank does.
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, a menu sound found and played at
  the title, in the game's options menus and in play (logged; not listened to here). Not checked in a run: the
  sound heard while the menu holds the game (only the player's F1 holds it; the test runs' menus never do), and the
  game's lines resuming after a hold (the unbind and bind are SDL's, their results checked). ctest 49/49 (new
  se_player_menu: a made-up bank's sound mixed onto the menu's line at its volumes, the game's slots and line
  untouched, the sound ending, more starts than slots, starts that find nothing); ASan+UBSan 49/49 and a game run
  playing nine menu sounds over the game's own: nothing; clang-tidy on the changed lines and the new game file: two
  findings fixed. No Vulkan validation (no renderer change).
- Backlog 15 is done; the backlog is done. Next: the parts left for later in earlier rounds (the automap's ways
  between areas first), chosen in the order they'd matter to a player.

### Round 33 (2026-12-09 10:16): the menu's Controls section (backlog 16, done)

- The backlog's first fifteen being done, items 16 to 21 added above: Holyland's menu rows for what Citadel already
  has (controls, the screen shader's settings, quick saves), then the parts left for later.
- F1's menu has a Controls section between Interface and Key Bindings, as Holyland's: Controller (Invert Right Stick
  X, Invert Right Stick Y, Trigger Press Point) and Mouse (Mouse Look, Mouse Sensitivity, Invert Y Axis; the last two
  dimmed with mouse look off). Each row sets a changed copy of the controls table (`port_controls_set`);
  settings.c now keeps the whole table when it changes (it kept only the bindings). docs/PLAYER_MENU.md,
  docs/CONTROLS.md.
- Interface: no new functions; `port_controls_set`'s comment allows the game's thread at any time.
- Deviations: no Controller Layout, Twin-Stick Controls, Stick Turn Speed, Instant WASD or Low-Latency Mouse Look rows
  (not ported, rounds 7 and 8); no Mouse in Menus rows (Citadel's menu has fixed mouse buttons).
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window, the section and Trigger Press Point
  stepped 50% to 55%. Not checked in a run: settings.json written (test runs keep no settings). ctest 49/49 (the rows
  use the tested row functions; nothing new testable alone); ASan+UBSan 49/49 and a game run stepping each row:
  nothing; clang-tidy on the changed lines: one rounding finding fixed (lround). No Vulkan validation.
- Next: 17, the screen shader's settings in the menu.

### Round 34 (2026-12-09 10:20): the screen shader's settings in the menu (backlog 17, done)

- Graphics in F1's menu shows the screen shader's own settings under its row, as Holyland's Display rows: with Hyllian
  CRT, CRT (Phosphor Mask, Curvature, Scanline Strength, Brightness); with Retro, Retro (Preset, Pixel Size, Colour
  Depth, Dithering, Dither Strength, Grayscale, Tint, Contrast, Gamma, Colour, Scanlines, Curvature, Vignette,
  Brightness) and VHS (Chroma Shift, Wobble, Tape Noise, Tracking, Slip, Head Switch). Holyland's labels, help,
  ranges and steps. A row sets its value in `port_options.screen_look` and hands the renderer the look again
  (`port_gs_set_screen_shader`); settings.c already kept every look value. One getter and setter for all the rows,
  templated on the look's number, where Holyland writes 46 functions. docs/SCREEN_SHADERS.md, docs/PLAYER_MENU.md.
- Interface: none new.
- Deviations: no "Queen's Domain" preset (Holyland's King's Field look); the presets are a row of values in the
  settings' own order rather than named fields; the rows show only with the scene renderer (the only one with
  shaders).
- Checked: the 8 default dumps byte-identical to a stash-built base; in a window with `--screen-shader retro`, the
  CRT preset chosen set its values (64 levels, contrast 105%, gamma 110%), Pixel Size stepped to 3 turned the preset
  to Custom, and the picture changed with it. ctest 49/49 (no unit test: the row tables call into the whole port, and
  the preset's copy and compare were checked in the run); ASan+UBSan 49/49 and a game run changing 14 rows: nothing;
  Vulkan validation over the same run: no errors, only round 12's known ShaderOutputNotConsumed warning; clang-tidy
  on the changed lines: one finding fixed (the preset list built at compile time). The test option takes 32 actions
  at most, so the VHS rows were not stepped in a run.
- Next: 18, quick save and quick load in the menu.

### Round 35 (2026-12-09 10:26): quick save and quick load in the menu (backlog 18, done)

- F1's menu has Holyland's quick save rows, under a Quick Save heading in Gameplay (Holyland's are in General, which
  Citadel's menu has not): Quick Save Slot (the slot F2 and F4 and the rows use; each slot says its HP and play time),
  Quick Save, Quick Load (dimmed with the slot empty), Earlier Save (the history's saves newest first, said by how
  long ago, the HP, MP and play time under the help) and Load Earlier Save. The rows ask as the keys do; the game
  takes the request when the menu closes (no vblanks while it holds the game). The slot is a new setting,
  `PortOptions.quick_slot` and settings.json's `"quick_slot"` (0 to 9, 0 by default: the keys' slot before), which
  F2 and F4 now use. docs/QUICK_SAVES.md, docs/PLAYER_MENU.md.
- Interface added: `SettingRow::range_max` and `row_range_max` (Holyland's: a number's top that changes, here the
  history's count); `PortSettings.quick_slot`, `PortOptions.quick_slot`.
- Deviations: no level in a slot's text (STA's quick save info has none: HP and play time instead); no area name
  under an earlier save (Citadel has no area names to show).
- Checked: the 8 default dumps byte-identical to a stash-built base; in play in a window, a quick save from the menu
  to slot 0 (written, kept in the history), Quick Load from it, and Load Earlier Save from the history, both loaded
  exactly from their states; the rows' text as above. ctest 49/49 (ui_rows: a number with a changing top steps up to
  it and fills its bar by it; settings: `quick_slot` read, and past the last slot the default); ASan+UBSan 49/49 and a
  game run saving to slot 1 from the menu and loading the earlier save: nothing; clang-tidy on the changed lines:
  findings fixed (the slots' list built at compile time; minutes counted in long long). No Vulkan validation (no
  renderer change). Not checked in a run: settings.json written (test runs keep none).
- Next: 19, the far-left band in a wide picture.

### Round 36 (2026-12-09 10:35): the far-left band in a wide picture (backlog 19, looked into: not code's)

- Reproduced at `--fov 90/100/110/120` in 4:3, the walk's corridor (vblank 6500). The cut's place measured: about
  42 to 46 degrees left of the view at every field from the same place, so it is an edge in the world (a piece's),
  not in the picture (a guard band, a clip region or the screen's edge would move in angle with the field).
- Ruled out, each by an experiment against the plain picture at 110 (all reverted, nothing kept): the game's culling
  (`Gfx_SphereInFrustum` answering "draw, clipped" for everything: byte-identical picture; `no_frustum_cull` set:
  the same); the guard band (its pieces clipped: the same); triangles reaching behind the camera (marked for the
  game's clipper: the same). Drawing every triangle unclipped is garbage, as expected, and says nothing.
- Conclusion: most likely the level's art; the trunk's model ends where STA's 75-degree view never looked, and the
  darker wall behind shows. Holyland has nothing on it (its fov.c scales the projection only). Not fixable in code
  without new art; docs/FIELD_OF_VIEW.md and docs/WIDESCREEN.md say so. Nothing committed but the notes.
- Checks: the tree back to the commit's after the experiments (`git status` clean but the notes); no build change.
- Next: 20, the first-start setup.

### Round 37 (2026-12-09 10:43): the first-start setup, part 1: its pages and its flow (backlog 20, under way)

- Holyland's setup (port/ui/setup_pages, setup_model, tests/ui_setup_test.cpp, docs/port/PLAYER_UI.md "The
  first-start setup") ported in two rounds; this one the data and the moving about, the next the view (RML),
  its start at the first play, Run Setup Again, settings.json's `setup_version`, docs.
- Interface added (headers first, Holyland's but its emulator saves): port/ui/setup_pages.hpp (`Preset`,
  `SetupDevice`, `SetupOwn`, `PreviewKind`, `SetupRowRef`, `SetupPage`, `PresetValue`, `GrantedValue`, `RowFinder`,
  `setup_pages`, `preset_values`, `granted_values`, `preset_name`, `preset_text`, `setup_own_row`,
  `setup_problems`); port/ui/setup_model.hpp (`SETUP_VERSION` 1, `setup_due`, `SetupStart`, `SetupResult`,
  `SetupRows`, `SetupFlow`); `RowSource::row_classes` (Holyland's: the lit card); `find_setting_row` in
  settings_rows.hpp. The player menu logs `ui: setup: ...` at load for a table naming a row that is not there or a
  value it cannot hold.
- Citadel's pages: Welcome (Original, Balanced, Modern, Current Settings, Skip, Cancel); Controls (Input Device;
  the controller's: Invert Right Stick X / Y; the keyboard's: Mouse Look, Mouse Sensitivity, Invert Y Axis);
  Display (Frame Rate, Widescreen, HUD Placement, Field of View, Anti-Aliasing); Finish. The presets: frame rate 30 /
  the screen's / the screen's; widescreen off / off / Fill Screen; anti-aliasing FXAA / SMAA / SMAA; field of view
  75 in each (the game's). Given to everyone: Fullscreen, VSync, Anisotropic 16x.
- Deviations: no Gameplay, Quick Slots or Emulator Saves pages (King's Field IV's options; Citadel has no card
  import); no Language row; no SMAA T2x (Modern has SMAA); the given settings are Citadel's few (no scaling filter,
  internal resolution, texture LOD, PS2 video fixes or depth rows here).
- For the owner: the setup will show itself once at the first start of play (as Holyland's); test runs never show
  it, so the pictures stay the same. Rule 3's "off by default" read as for options that change the game's look.
- Checked: ctest 50/50 (new ui_setup: the tables against stand-in rows, the cards, pages, Skip, Current Settings,
  Cancel putting every row back, the Controls page by device, a list closed before the page moves); ASan+UBSan
  50/50; the tables against the real rows in a window (a misspelt label logged, the real ones clean); the 8 default
  dumps byte-identical to a stash-built base; clang-tidy on the new and changed lines: the static tables made
  compile-time. No Vulkan validation (no renderer change).
- Next: 20 part 2, the setup's view and its start.

### Round 38 (2026-12-09 10:49): the first-start setup, part 2: its view and its start (backlog 20, done)

- The setup now shows in the menu's window (`body.setup`): the steps down the sidebar, the page's title and words,
  its rows (the Welcome's cards framed, the matching one lit), and over the help the page's preview: what the sticks
  or keys do (Controls), a 16:9 screen with the picture at its shape and the gauges where the HUD goes (Display),
  each page's choices (Finish). Holyland's styles, less its King's Field pictures.
- It opens at the start of play, at the hint's moment and in its place, while settings.json's `setup_version` is
  below 1 (`STA_SETUP=1` forces it); never in a run with test options. It holds the game whatever Pause While Open
  says; F1 and L3+R3 don't close it; Start is its Next. Display has Run Setup Again (Cancel on its Welcome puts the
  settings back). `--debug-at setup@V` opens it for pictures.
- Interface added: port/ui/setup_view.hpp (`setup_steps_rml`, `setup_heading_rml`, `setup_rows_rml`,
  `setup_help_rml`); `PlayerMenu::in_setup`, `PlayerMenu::run_setup`; `port_overlay_menu_setup` (overlay.h);
  `port_settings_found` (settings.h); `PortSettings.setup_version` and `PortOptions.setup_version`;
  `take_setup_request` (settings_rows.hpp). rows_rml now writes `RowSource::row_classes` into a row's class.
- Deviations: as round 37's, and the Controls preview shows keys in boxes (Holyland draws key pictures). The
  setup's Start opens when the hint would; Holyland's opens with the window (Citadel's title has no settings to set
  before, and the hint's moment is the first frame that can take the menu).
- Checked: a window walked through each page with a shot each (cards, lit card, monitor preview, summary, Finish
  logging `setup_version 1`); open-ended runs: a fresh data folder opened it by itself, one with `setup_version: 1`
  did not; ctest 50/50 (settings: `setup_version` read, written, below 0 refused); ASan+UBSan: ctest 50/50 and a
  window run through the pages, Finish, the menu and the setup again, nothing new; the 8 default dumps byte-identical
  to a stash-built base; clang-tidy on the changed lines: clean. No Vulkan validation (no renderer change).
- Next: 21, the automap's ways between areas.

### Round 39 (2026-12-09 10:59): the automap's ways between areas (backlog 21, done)

- A way is where the player walked from one area into another: a hollow sea-blue square in each of the two areas
  (faint on another floor), "Way out" in the legend, and the full map's title names the areas the seen ways lead to
  ("Area 11 · ways to 22"). Kept with the fog (its bytes now version 2; version 1 still read). docs/AUTOMAP.md.
- Holyland's design: exits from the map's data, labelled with the next map. STA has no doorways in its data (round
  27: its links are wide strips), so the ways are the walked crossings instead: the game's side tells the crossing
  when the player's area changes while the one left is still loaded and still; the plan takes it only when the
  player was a step from there a moment ago (a load or warp is not a way), puts each end on its own area's nearest
  floor, and keeps one way per doorway (600 units), 16 an area.
- Interface added (port/include/port/automap.h): `PORT_AUTOMAP_WAYS`, `PORT_AUTOMAP_WAY_STEP`,
  `PORT_AUTOMAP_WAY_NEAR`, `PortAutomapWay` (to, x, y, z), `port_automap_crossed`, `port_automap_ways`;
  port/ui/automap_draw.hpp `automap_way_rects`, `automap_title`. Changed while implementing: placing a way on its
  own area's floor (the crossing point lay outside area 22's plan, so its square was not drawn at first).
- Deviations: only walked ways (Holyland marks all, from data); named by number in the title, no hover.
- Found on the way: the first scripted route into a second area: `--start-area 22`, the New Game presses, then
  `--press 5000:lleft:45 --press 5055:lup:2500` reaches area 11 (sweeps of turns from areas 10, 12, 22, 33; area
  10's start loops back on itself). A `shot` waits for the window's next new picture, so in a still scene it comes
  late or not before the run ends (seen, not changed: take shots while something moves).
- Checked: in a window, the crossing 22 -> 11 logged with its points, area 11's full map with its square and title,
  back in 22 its square at the west end and "ways to 11", the walk back not making a second way; ctest 50/50
  (automap: walked crossings, near ones one way, not walked (far, another area, long ago, no plan, not numbers,
  itself), at most 16, placed on the floor, kept and read back, version 1 read, a later version and a bad count
  refused; ui_automap: the squares, faint, not seen, not numbers, the title); ASan+UBSan: ctest 50/50 and the
  crossing run, nothing new; the 8 default dumps byte-identical to a stash-built base; clang-tidy on the changed
  port and test lines: one widening in the test, fixed. Not linted: the game side's Automap_Crossing (in work/,
  built from decomp_src). No Vulkan validation (no renderer change).
- Next: the backlog's items are done. Next round picks from Holyland's features not yet listed (logged there).

### Round 40 (2026-12-09 11:34): key pictures (backlog 22, done; the list above it done, 22 to 25 added)

- The keyboard's keys and the mouse's buttons are pictures now wherever the menu shows them: the keys along the
  bottom (the arrows as an Up and a Down key, as Holyland's), the Key Bindings slots (a key's or mouse button's
  picture, the controller's buttons as before), the F1 hint, the setup's Controls preview. docs/PLAYER_MENU.md.
- Holyland's code, as it is: port/gs/shared/key_pictures (the drawing) and key_letters (Barlow's letters baked by
  tools/make_key_letters.py, which regenerates the same data here) into port/ui/; port/ui/key_glyphs; the
  Recorder's `ImageSource` and `set_images` (ui_render.hpp). Formatted to Citadel's style.
- Interface added: port/ui/key_pictures.h (`pcr::key_width_u`, `key_label_text`, `KeyDrawing`, `KeyPicture`,
  `key_picture`), key_letters.h (`LetterGlyph`, `LetterFont`, `key_font`, `LetterText`), key_glyphs.hpp
  (`key_glyph_rml`, `is_key_glyph_source`, `load_key_glyph`), ui_render.hpp `ImageSource`, `Recorder::set_images`.
  The menu's `button()` takes SDL's key names now ("Return", "Escape"; "Up" both arrows).
- Deviations: no Xbox letters (Citadel's controller pictures are Kenney's fonts); no alpha masks in the Recorder
  (Citadel's menu has no mask pictures); the profiler overlay keeps its key boxes (Holyland's profiler does too).
- Checked: in a window, the menu's prompts (arrows, ENTER, ESC, Q, E, F1), the Key Bindings slots (arrows, BKSP,
  ENTER, F, T, SHIFT...), the setup's Controls page; the hint not seen (scripted runs never show it; its RML is
  unit-tested). ctest 51/51 (new ui_key_glyphs: Holyland's key tests, a key's image name and back, bad names
  refused, the image premultiplied; ui_menu_hint now expects the picture); ASan+UBSan 51/51 and a window run
  through the menu, its bindings and the setup: nothing new; the 8 default dumps byte-identical to a stash-built
  base; clang-tidy on the new and changed lines: two narrowings in key_pictures.cpp's sampling, fixed (the same
  values). No Vulkan validation (no renderer change; the window's 2D overlay drawing takes the image as any other
  texture).
- Next: 23, asking the system to run the game as a game.

### Round 41 (2026-12-09 11:41): the game run as a game on Windows (backlog 23, done)

- Holyland's play_priority, as it is: at the start, the process out of Windows 11's power throttling (EcoQoS and
  its ignoring the 1 ms timer); the game's thread and the scene renderer's in Windows's multimedia scheduling as
  "Games" tasks (MMCSS). Nothing elsewhere. docs/PACING.md ("On Windows").
- Interface added: port/include/port/play_priority.h (`port_play_process`, `port_play_thread`), in sta_profile
  beside the thread names, as Holyland's.
- Deviations: Citadel's threads the pictures wait for are two (the game's, the scene renderer's; Holyland's are
  five); its log lines say [port].
- Checked: Linux build without warnings; the Windows half compiled (-Wall -Wextra) for x86_64-w64-mingw32
  against llvm-mingw's headers (from a local container image; no Windows build of the whole program here); ctest
  51/51; the 8 default dumps byte-identical to a stash-built base; clang-tidy on the changed lines (Linux) clean,
  and on the Windows half: only clang-analyzer's Annex K "use fprintf_s" on its four fprintf calls (it flags every
  fprintf under a Windows target; Citadel uses fprintf throughout; left). Not run: on Windows (no machine), a unit
  test (only system calls), ASan (no memory or input handling).
- Next: 24, teleport for developers, if STA's map files hold the places.

### Round 42 (2026-12-09 11:46): teleport for developers (backlog 24, done: a map's start)

- `--teleport [V:]MAP` and the Shift+F1 menu's Game > Teleport put the player at a map's start keeping the game's
  progress: a quick load of the game as it is with the map changed, the session restarted on it, and the player
  placed by the game's own `Player_LoadStartPos` (where `--start-area` and a New Game+ load put the player).
  docs/QUICK_SAVES.md (Teleport), DEV_MENU.md.
- Interface added: port/include/port/teleport.h (`port_teleport_map_count`, `port_teleport_map`,
  `port_teleport_is_map`, `port_teleport_request`, `port_teleport_init`, `port_teleport_vblank`,
  `port_teleport_take`, `port_teleport_arrived`); game side `Quick_TakeTeleportStart` (core.h), asked by the
  session's load in game_main.c (PC-only lines in core.patch).
- Deviations: only a map's start (Holyland also has each map's items and largest floors, read from its map files;
  the port reads none of STA's yet); the maps are the 28 found by trying (tools/sta_runs.py's AREAS), not read from
  the disc; no way into dead-end maps (each of the 28 starts a session alone); no player-menu Cheats row (Citadel's
  player menu has no cheats: the developer menu has it).
- Checked: headless, a new game walked in area 10 then `--teleport 6000:22`: "in map 22 at its start (-2624, -946,
  -16999)", where `--start-area 22` begins; in a window, shots before (the forest) and after (area 22's cave,
  walking on); ctest 52/52 (new teleport: the maps, a request taken once, the last one wins, --teleport's forms and
  vblank, eleven bad forms refused and leaving nothing waiting); ASan+UBSan 52/52 and the teleport run, nothing new;
  the 8 default dumps byte-identical to a stash-built base; clang-tidy on the changed port and test lines: clean.
  Not checked: progress kept across it beyond the quick load's own (the same image path as F4's); the Game tab's
  row in a window (built; the dev menu needs a hand on it); not linted: the game side's lines (work/).
- Next: 25, pictures between the game's frames above 30: read Citadel's pacing first.

### Round 43 (2026-12-09 11:58): instant mouse look, part 1 (backlog 25 found done; 26 added)

- Backlog 25 is already in Citadel: its scene renderer draws pictures between the game's frames at 60 and up
  (docs/PACING.md, SCENE_RENDERER.md, merged 2026-12-08). What Holyland has on top, and Citadel's CONTROLS.md listed
  as missing for want of them, is instant mouse look: item 26, taken.
- Part 1: port/include/port/mouse_lead.h and port/platform/mouse_lead.c: Holyland's readings (the hand read with
  its time, mixed between readings, the turn a picture is ahead of its frames, a save state's earlier time, wrapped
  angles) with the spent total behind the lock too (Citadel's window thread reads it), and `port_mouse_lead_reset`;
  and Citadel's own part, since its scene has no camera to turn: `mouse_lead_turned` (the view's angles turned,
  the pitch held at the game's pi/3) and `mouse_lead_clip_turn`, the one matrix C a batch's clip (or screen)
  matrix is multiplied by to be drawn as if the view were turned about the eye (C = P^-1 Q P). Not called yet.
- Deviations: the view is Citadel's Camera_Update's (yaw, pitch, the fall's pitch, the roll), not Holyland's
  GameLoop_SetCameraMatrices; Holyland's mouse_lead_turn_view/turn_picture (its own camera's floats) are not
  ported, replaced by the clip turn; the pitch limit is STA's pi/3 (Holyland's 1.012).
- Checked: mouse_lead_test (new): the readings (mixed, ahead, since, wrapped past pi, an earlier time, more than
  kept), the pitch held, and the clip turn against the game's own view built with libvu0 as Camera_Update does
  (3 views x 4 turns, within 1e-4; first failed for yaw: the test's view did not wrap its angles as the game's WRAP
  does, and libvu0's sine is exact only within pi); ctest 53/53, ASan+UBSan 53/53; the Windows half compiled
  (llvm-mingw, -fsyntax-only); the 8 default dumps byte-identical to the base; clang-tidy on the new lines: clean.
- Next (part 2): carry with each game frame its spent total, its view angles and its two projections (frame_view_clip,
  view_screen) to the scene; feed the window's mouse readings and the game's spending; in each picture between turn
  every 3D batch's clip and screen matrices by C (moved, cut and come-into-view alike); a setting, off by default.

### Round 44 (2026-12-09 12:31): instant mouse look, part 2 (backlog 26: on, off by default; near walls left)

- Settings > Controls > Low-Latency Mouse Look (`"controls": {"mouse_lead": false}`, Holyland's name and row): each
  picture of the player's view, the pictures between and the game's own frames, drawn turned by the mouse's motion
  not yet spent. The game gives each frame a mark (Camera_UpdateView: the player's view angles from Camera_LeadView,
  the spent total, both projections), posted with its vblank to the renderer; the window's motion events are the
  hand's readings (the same rounded amounts the game spends); each batch's projection is found from its matrices and
  its screen and clip matrices turned by that projection's C. The game's culling frustum is widened by 0.3 rad a side
  while on (gs_packet.c).
- Interface changed from part 1: readings on the wall clock in seconds (`port_mouse_lead_moved`, `_dropped`, `_hand`,
  `_newest_s`, `MOUSE_LEAD_DELAY_S`) where Holyland's are vblanks and "waiting" (`port_mouse_lead_waiting` gone);
  added `MouseLeadFrame`, `port_mouse_lead_frame`, `_newest_frame`, `mouse_lead_projection_of`,
  `mouse_lead_wider_extent`, `port_mouse_look_lead` (mouse_look.h), `Camera_LeadView` (player.h), scn::turn_ahead
  (scn_between.h); the renderer's `ClippedMeshes` (a turned frame draws clipped meshes whole, as pictures between).
- Deviations: the game's own frames are turned too (Citadel shows them between its pictures between; a lead in those
  alone would fall back each frame); the hand from motion events, not read every half millisecond; only meshes turn
  (VU1's other programs' particles and the 2D as the frame has them); walls reaching behind the eye, drawn as VU1's
  clipper pieces in every picture, are not turned: a 20-degree probe left a hole in a near wall. Next for it: turn
  those pieces by the screen's turn (a homography; their depth from the GS's Z).
- Found on the way: a batch's matrices mismatched its projection only in the screen's Z column (the clip's z less its
  w loses precision, scaled by a million); VU1's unclipped draws carry another draw's clip matrix; unused slots are
  zeros. All three handled; the probe now turns every batch (0 through neither, from 163,371).
- Checked: mouse_lead_test (readings, frames, the clip turn against libvu0's own view, the projection found for
  synthetic and two of the game's batches, the widened extent), mouse_look_test; ctest 53/53, ASan+UBSan 53/53 and a
  probe run under it (nothing new); STA_MOUSE_LEAD_PROBE runs in a window at 20, 8 and -20 degrees beside a real
  turn (the world turned the right way, by about the right amount); Khronos validation with sync checks on a probe
  run (only the old ShaderOutputNotConsumed); the 8 default dumps byte-identical to the base; clang-tidy on the
  changed lines (one finding in the test, fixed); the Windows half compiled. Not checked: a real mouse in a window
  (none here: scripted runs have no mouse look), how it feels; not linted: the game side's lines (work/).
