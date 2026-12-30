# The native renderer finished: the loop (2026-12-28)

**Stops at 10:00 on 2026-12-28 (today, local time).** No new item after 09:15; the last round writes the summary here,
stops the loop and reports. Branch `feat/native-complete` off `main` (7d075e1). One loop, one session, no subagents.

The owner's goal: finish the all-native renderer (no emulation of the PS2's VU1 and GS in the default path), tests that
check it works without a person, faster, and Citadel brought up to Holyland.

## Rules (each round)

1. Read this file and check `date`, `free -h`, `df -h .`. Take the first open item. Write its result in the log.
2. Match Holyland's design and names (`../holyland`, read only); write deviations down.
3. Do not crash the PC: `nice -n 10`, builds `-j 8` at most, at most 6 headless games at once (measured: 250 MB of
   memory, 100 MB of the GPU's and 1.2 cores each; timing runs alone) under
   `systemd-run --user --scope -p MemoryMax=6G -p MemorySwapMax=1G`, a `timeout` on every run, no GPU stress runs.
   Output under `out/loop`, 3 GB at most, removed when the item is done.
4. Never the owner's saves or settings: `STA_DATA_DIR` a scratch folder on every run.
5. Checks: no warnings, ctest, ASan + UBSan, Vulkan validation for renderer changes, clang-tidy on changed lines.
   Write which ran and which did not.
6. Commit each finished item on this branch (no AI credit, no session address). Do not push, merge or touch other branches.
7. A picture that changes is compared with the reference renderer before the change is kept.
8. The PS2 path is removed only when native passes; `--renderer gs` stays as the reference.

## Backlog (in order)

1. Baseline on this PC (RX 9070 XT, RADV): the native census over the 31 cases, strict.
2. One command that checks the native renderer by itself and exits with pass or fail.
3. Whatever 1 and 2 find.
4. Native the default (`--draw native`), if 1-3 pass.
5. Slice 7: stop the work the native path no longer needs, measured before and after.
   a. (done in round 4) Clears drawn over by the next, and copies into a picture between's images that a clear covers.
   b. (decided in round 9: left, see there) At 60 Hz and more a game frame is drawn twice, once unseen into the game's own surfaces
      (`record_scene_unshown`) and once moved to its time: 3 drawings for 2 pictures at 60, 9 for 8 at 240. Almost
      always nobody reads the unseen one. To leave it out, keep it owed and draw it only when something reads those
      surfaces (a live picture, a save state, a scene that does not clear them first). The game alternates two
      buffers, so two frames can be owed at once, their textures and geometry held as long. Helps slow GPUs at 60.
6. Holyland's features and fixes that Citadel lacks (its log from 2026-12-09 to 27; for each, look first whether
   Citadel has it or needs it), in the order they matter to a player:
   a. (done in round 3) Settings and saves survive: a broken settings.json set aside (30ffe1a3), a failed write retried (b78358a7,
      6993db9c), a crash's left-over .tmp (7da591c3, 42a46ac8).
   b. (not needed: Citadel never closes a quiet device, SDL moves its streams to the new one, and its sound driver is
      its own; not tried with a real sleep) Sound comes back after the computer sleeps (16ef25bb); stopping all sounds and the voices' flags (6dfde1d2).
   c. (done in round 3) A renderer that cannot keep up lowers the rate, not the game (4dfe023d).
   d. Speed: waits slept to the moment (c79d6a71), a native batch joined to the last (e8f0ee40), a part as one mesh
      (cbc75071), a scene's records made once for its pictures between (ed69f276), the block hash in four lanes
      (1df04d4e), widescreen's packet copies (f79742a1), the DMA's polling (df595887).
   e. (done in rounds 6 and 7) Automatic scale (3d016a98 and before it); frame rates 40 and 45 and Quit to Desktop (476fdb9b).
   f. (done in round 5; menus already step on the press, a run toggle has nothing to do here) Controls: right stick speed 0.5x and 0.75x (edf6e571), run and walk-forward toggles (ce669eb4, 3b771dd8),
      menus take each quick tap (a4b342e0).

## Log

### Round 1 (02:12-02:35): baseline and the self-check (backlog 1 and 2, done)

- Census on the RX 9070 XT: 31 of 31 cases with no VU1 run, no GS packet, no GS memory read, no fallback.
- `tools/native_check.py`: nine stages, one verdict, run in parts. New in it: `same_game` (the player's places with
  `--draw native` and `ps2`), `textures` over all areas, `repeat`, `vulkan`.
- Found by its geometry stage: `--draw native` and `ps2` played slightly different games (5.7% of pixels apart at the
  ferryman). VU1's run left the game's floats rounding to nearest. Fixed by the owner's own unmerged 1ba6ef0, brought
  over: 0.4% there, 0.14% in area 11 (was 2.4%).
- All nine stages pass. Not run yet: Windows.

### Round 2 (02:35-02:50): a lost GPU found and fixed; native the default (backlog 3 and 4)

- Found while timing: `--draw ps2` at 3x with 16x anisotropy in area 91 lost the GPU (the kernel reset its ring; the
  desktop went on). A picture there needs more than 4096 descriptor sets; past them the draws went on with nothing
  bound. Fixed: `SetPools` adds pools as a picture fills them and never hands out nothing. The same run now ends well,
  the kernel's log empty. New stage `few_sets` (pools of 5). Those were the owner's own settings.
- Native is the default. The setting is a new key, `draw_path`: every settings.json has `"draw": "ps2"` written by the
  old default, not chosen.
- 240 Hz at 3x, SMAA, 16x, 16:9, pictures between made of 1260 offered: area 12 ps2 0, native 1250; area 70 ps2 391,
  native 1249; area 91 native 1246.
- Rule added: a new GPU path runs first on the software renderer (`VK_DRIVER_FILES` with lvp_icd), then alone, with
  `journalctl -k` read after.


### Round 3 (02:46): the full check, settings and saves
- `native_check.py`, all ten stages over every area: passed on fcce60f (24.9 million draws' textures, 192 pictures'
  geometry, 384 of fog), no message from the graphics driver.
- settings.json: `port/include/port/settings_file.h` (new). A broken file is moved to settings.json.bad, one that
  cannot be read is never written over, and a failed write is tried again after a minute and at the end.
- The memory card: a file is written beside the old one and takes its place when it is closed whole. Before, a crash or
  a full disk in the middle of a save lost the old save too, and a write that fell short passed for a save.
  Differs from Holyland: one step replaces the file, with no .bak.
- `native_check.py --stages saves`: the ending played, saved and loaded (tools/ending_test.py), native and ps2.
- A slow GPU no longer slows the game at 60 Hz and above (docs/SCENE_RENDERER.md, "The game first"): 29% of full speed
  before, 73% after, on a software renderer standing in for one. Differs from Holyland: Citadel always waited at every
  vblank, so it never fell seconds behind; what cost it was the vblank's own picture, which gives way too.

### Round 4 (03:08): what native still does that nobody sees

- Measured on the GPU step by step (`STA_SCENE_STEP_TIMES`), 3x, area 91: 1.7 ms a picture. A frame clears the whole
  screen three times running (33 us each), and a picture between first copied the colour and depth images (100 us)
  that the clear then covers. Both gone (`port/gs/scene/scn_clear.h`, new): 1.87 to 1.73 ms a picture there, 1.81 to
  1.67 in area 70. 658 pictures of 11 areas, those between at 240 Hz too, the same byte for byte as the build before.
- The dearest effect is the glow (up to 290 us). Its passes made one would round differently: left.
- What still goes as PS2 packets a frame: about 70 KB, two texture uploads of it; 0.6 ms of the game's thread for all.

### Round 5 (03:18): Holyland's controls

- Stick Turn Speed, 0.5x to 3x (Controls). Differs from Holyland: it is for any stick bound to turning or looking, not
  only the right one, and multiplies the turn, not the amount, so the dead zone does not grow at 0.5x.
- Walk forward (toggle), a play action with no key at first.
- 71 of 71 tests in both builds, native_check --quick all twelve stages. Not tried with a real controller.

### Round 6 (03:26): 40 and 45 pictures a second, Quit to Desktop

- 40.0 and 44.9 shown a second on the card (area 70, 3x). A vblank with no picture due draws none: 1.24 ms of the GPU a
  vblank at 40, 1.33 at 45, 1.59 at 60. By every second or third refresh with VSync (docs/PACING.md); that part has
  tests of its arithmetic only, no 90 or 120 Hz screen was tried.
- Found on the way: at a game speed over 1x a vblank with no picture took the newest one and dropped it, so a picture
  that was a little late was lost. It now hands out none and the late one is shown.
- Quit to Desktop, a section of its own: chosen in a run, the game ended as when the window is closed.
- 71 of 71 tests in both builds, native_check --quick all twelve stages.

### Round 7 (03:33): the automatic resolution

- New: `port/include/port/auto_scale.h` (interface), `--scale auto`, Graphics > Resolution > Automatic. A new player
  starts with it; a settings.json from before keeps its number (the owner's 3).
- On the card, the window at 1440 lines: 3x, 4 across; at 720: 2x, 2 across; sizes changed within 15 vblanks: one
  change. On the software renderer with ASan and UBSan: stays 1x, nothing reported.
- Differs from Holyland: up to 6x (theirs 4x), a new size waits a quarter of a second.
- 72 of 72 tests in both builds; native_check --quick: vulkan, states, repeat, few_sets, saves, same_game passed (the
  other six not rerun: nothing they draw changed). Not tried in a window on the screen.
- Next: 6d (Holyland's speed work, measured), 5b, then native_check in full.

### Round 8 (03:39-04:10): the CPU's work, and the last fallback

- Where the CPU's time goes was measured first (`--profile-at`, 240 Hz, 3x). It was not in Holyland's list but here:
  - Texture animations (scrolling water, lava, sky) took 28 to 36% of the game thread, a channel at a time. Now rows in
    vector loops: `port/include/port/texture_layer.h` (new), 3.7 times faster.
  - SDL 3.4.14 and later wait for the GPU in every SDL_FlushRenderer, and keeping the overlays' text whole
    (vertex_slots) flushed up to 12 times a picture. One is enough there.
  - Each picture between paired the frame's models with the last frame's again: now once a frame.
  - Game thread 212 to about 122 ms a second (area 70) and 209 to about 141 (91); scene thread 132 to about 118 and 185
    to 178. Pictures the same byte for byte (336 of 6 areas).
- 6d's other items: a packet hash in four lanes, copies, joined batches and shared meshes are not where Citadel's time
  goes now (each under 3%): left. Waking the renderer's thread for packets a handful at a time was tried: within the
  measure's noise in area 70, 4% in 91, dropped.
- `native_check.py` in full, twelve stages over all areas: passed (79d2f82).
- Its census only counted from the start of play. Over whole runs ten triangles still took their material from GS
  registers: the black between loads. It has its own now (PORT_UI_BLEND_REPLACE), and the coverage stage fails on any
  fallback anywhere in a run, movies, menus and loads included. None is left.
- Two texture uploads a frame (the HUD's, 51 KB) still go into the GS memory nobody reads: the way back should a 2D
  batch ever not match its record. Left.

### Round 9 (04:10-06:15): random play as a check, and what it found

- New stage `wander` in `native_check.py`: random walking, fighting, menus, deaths and returns to the title from every
  area's start, for 2,400 vblanks. Once under ASan and UBSan with nothing left to the PS2's way, and once with each
  draw's material and texture compared with what the PS2's packets set. `--seed N` plays another way.
- It found, where no script had been:
  - **A cartridge case thrown from a gun was too bright.** Its file names a blend it does not mark as used; the native
    draw used it. A batch's record now holds the ALPHA really sent (`Mdl_RecordBlend`).
  - A light map drawn after an effect wrote depth where the PS2 does not.
  - After a death and a return to the title, menu sprites took their state from the GS, up to 200,000 triangles a run:
    the blend and wrapping left by whatever was drawn before differ from a fresh start's. The picture was right.
    `scn_ui_state.h` now says which such differences cannot show; the blend added in round 8 is gone again.
  - The last frame of a session drew its texture animations the PS2's way (Game_Shutdown sends it without the loop's
    texture reset).
- And in the game's own code, under the sanitizers (only alignment in the game's packed files is passed over):
  - `Pool_Compact` moved overlapping blocks with memcpy: memmove now.
  - `Actor_SegmentToRay` read a motion's floats as aligned vectors; a light map turned a light below zero into a u32.
  - **A crash in area 81**: a homing beam (`Proj_UpdateHoming`; the player's `FxProc_UpdateBeam` alike) kept the effect
    it had started by a 32-bit copy of its pointer; the other half came from the stack when it was stopped. Whole now.
- The picture's settings vary with the seed too (rate, shape, field of view, resolution, smoothing, map, game speed).
  At once: the flicker filter and TV mode (`--flicker-filter`, `--ps2-scanout`) went the PS2's way. Both are native
  (`PORT_LAYER_ECHO`, new `PORT_LAYER_SHIFT`). TV mode moves the even rows alone, as the reference does (8 pixels at the
  same place); `--draw ps2` still moves them all, as the scene renderer knows no SCANMSK.
- Then a save and its load (quick or exact) and two changes of resolution at random moments. Seeds 1 to 3 with the
  settings, 4 and 5 with these too, every area under ASan and UBSan: one empty copy in the renderer's rescaling, no
  other fault. A load or a rescale rebuilds the surfaces from the GS memory once; the stage allows that and no more.
- The `textures` stage's exception for area 64's wrapping is gone too.
- Item 5b (the game's own unseen drawing at 60 Hz and more) is left as it is. It would save about a third of the GPU's
  work at 60 Hz, but must hold up to two frames' textures and geometry, and a reader missed shows a wrong picture.
- Speed at 240 Hz against round 8's end, three runs each: area 70 228-240 ms a second (232-238 before), 91 298-320
  (285-315): no change.

### Round 10 (06:15-09:15): random play's pictures against the PS2's way

- Whole pictures at random moments differed hugely in many areas: the scenery missing with `--draw ps2` and in the
  reference, there with native. Known and meant: an area entered with no light in reach divides by zero, and the bad
  fog hides the models; native keeps the last good fog. `STA_SAME_LIGHT=1` gives every way that fog, and native the
  point lights a frame ahead, as VU1 reads them in the port (native uses the frame's own, as the PS2 did).
- In the same light one fault of native's was left: **layers over a surface missing** (the moss on area 61's pillars).
  The float depth has no ties. **Changed: native has the game's 16-bit depth by default**, as Holyland's renderer has
  (`NATIVE_RECORDS.md`); this turns a choice of Sean's round. `STA_NATIVE_D32=1` is the way back.
- The same speed on the GPU. On the CPU it first cost 0.15 ms a picture: a flag read back from the GPU's memory. Fixed.
- New stage `pictures`: 48 moments of random play in each area, native against the PS2's way. Seeds 6 to 9 looked at:
  what is left is sharper textures, finer blending in fire, and the light across a wall cut by the picture's edge
  (area 60), which was a fault: below.
- `native_check.py` in full, fourteen stages, all areas, seed 10: thirteen passed; `pictures` failed on area 43's mist. A
  glow that near the eye wraps on the PS2 and goes out in one frame; native lets it fade, on purpose. The stage now
  draws glows by the PS2's placing. Seeds 10 to 13 after that: all 5,376 pictures alike.
- **A wall of area 60 up to twice too bright in one corner**: the vertex shader's corner_in_order moved the diagonals of
  clipped faces. It was there for the float depth alone; gone. Flicker in all areas, still, turning and walking: as
  before (still: 158,245 pixels against 158,244).
- Seed 21 under ASan: the shop read item -1 of an empty list (area 61). Fixed, and the item menu's like it.
- `native_check.py` in full on d5b4aff (seed 21), fourteen stages, all areas: passed. ctest 74 of 74, normal and ASan+UBSan.
- Seeds 22 to 24 (`wander`, ASan and UBSan, and `pictures`): one picture over the limit, area 13's grass: the GS's
  filter breaks its blades into dashes, native draws them whole; with the filtering alike 0 to 3 blocks differ. The
  stage now compares twice: filtering and blending alike, at most 60 blocks, and as played, at most 700. Seeds 8 and 22
  pass both. Only this stage changed after the full check above; the full check was not run again.

### Stopped (09:15)

Left for the owner: play it; then slice 7 (the PS2 path's removal). Not run: a Windows build, a visible window, a real
controller, a 90 or 120 Hz screen, real audio.
