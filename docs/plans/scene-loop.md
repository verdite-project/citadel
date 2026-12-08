# The scene renderer to Holyland's quality: the overnight loop (2026-12-08, until 06:30)

The owner's goal: Citadel's scene renderer as good as Holyland's. Known problems: visual artifacts with shadows, and
animations that run a bit fast. Citadel's checks cover one walk (title to the first area) and compare a picture now
and then; Holyland's cover every map and the game in motion. So the tooling comes first: with it the loop can find
the bugs itself and prove each fix.

## Rules (each round)

1. Read this file. Take the first item not done in the backlog (an item blocked on the owner: skip it, note why
   under "For the owner").
2. Read Holyland's version first (its tools/, docs/plans/, later commits) and port its design; deviate only where
   Citadel forces it, and say where (memory: follow-holyland).
3. Do the item whole: code, a unit test for logic testable alone, docs. Checks before committing: build, ctest,
   ASan + UBSan on changed C/C++ that touches memory, parsing, input or threads (out/linux-clang-asan), Vulkan
   synchronisation validation for renderer changes, clang-tidy (bugprone, clang-analyzer, performance) on the
   changed lines. Measure what the item claims.
4. Commit on `scene-renderer` (no Co-Authored-By, no session URL) and push. Never merge, never touch `main`,
   never rewrite history. Never retire the native renderer (the owner plays it first).
5. Write the result in the log below (what was done, numbers, what is left), and the next round's starting point.
6. After 06:00 start no new item that will not finish by 06:30. The last round: update PR #4's description (slices
   and this night's work), the memory note scene-renderer, and stop the loop.

Settled with the owner: settings.json goes in the working folder (beside saves/ and captures/); push after each item.

Practical: disc ../sta-decomp/baserom/sta_jp.iso; runs with --saves pointing at an empty scratch folder; keep
recordings and dumps in the scratchpad, not the repository (quota ~6 GB); the scripted walk and measuring as in
docs/SCENE_RENDERER.md and the memory note.

## Backlog

### A. Tooling: see the bugs without the owner
- [x] A1. The same run every time: a fixed clock (the game's RTC and anything time-seeded) and input scripts beside
      --press if needed; tools/frame_test.py (Holyland's): two runs' pictures at set vblanks byte for byte the same.
- [x] A2. Getting anywhere: a teleport (Holyland's --teleport MAP:PLACE) or loading a memory-card save, so a case
      can start in any area. Find Citadel's map-change call in the decomp first.
- [x] A3. Motion cases (Holyland's motion_compare.py): menus, combat, creatures, shadows, effects, fades, each
      played by the scene renderer and by paraLLEl-GS and compared picture by picture; a report of the worst frames
      (crops and the differing pixels marked), and pictures between at 60/240 judged against their game frames.
- [x] A4. The game's speed: game frames a second of play and vblanks a second against the PS2's (30 / 59.94), with
      and without pictures between; what an animation's step is per vblank. Find why animations run fast.

### B. Fix what A finds
- [ ] B1. The shadow artifacts (A3's worst frames): root cause, fix, the tour shows them gone.
- [ ] B2. The fast animations (A4): root cause, fix, the speed check shows the PS2's rate.
- [ ] B3. Whatever else A3 ranks worst, in order. (Done so far: the fog's ADC, twice; the clipper's |w|.)
- [x] B4. The clipper's pieces moved in pictures between: a batch whose clipped triangles reach behind the camera
      draws VU1's pieces (exact) but they stand still at 60+; each piece corner is a mix of its triangle's corners,
      so it can be put back in object space (the clip matrix's inverse) and drawn as a mesh that moves.

### C. Holyland's later scene renderer work, where Citadel needs it
- [x] C1. Every pipeline made before play (no first-use hitches).
- [x] C2. Kept textures held to a byte cap (Holyland's 256 MiB); the GPU's memory full does not draw black.
- [x] C3. Fog rounded as the GS rounds it, once the blend truncated as the GS's (the bias that hid it).
- [x] C6. The GS's own bilinear (Holyland's read_level: 4 bits of fraction, truncated) in place of the GPU's.
- [ ] C4. Holyland's black-screen fixes that apply (lost surfaces, stuck submits).
- [ ] C5. Anisotropic filtering (a setting, off by default).

### D. Slice 6 for players
- [x] D1. settings.json (working folder): the F1 Picture tab's choices kept; the command line wins; headless and
      --press runs read and write none.
- [x] D2. tools/pace_test.py: pictures on time at 60/120/240 in a window.
- [x] D3. tools/map_tour.py on A2: every area compared with paraLLEl-GS at 1x, 2x and 3x.
- [x] D4. A run on llvmpipe (no Intel or NVIDIA GPU here); Windows CI green.

## Done before the loop
- Slice 5 (15f4d2c); a vblank with nothing new shown again (e8fba28); CI's Windows link fixed (9ace6e7).

## For the owner
- **Area 40's fog colour from a NaN (the game's code, not the renderer).** Under UBSan, area 40 (its start, the
  turn, the attack): decomp light.c:39, Fog_SetReg, converts the fog colour's floats to integers and they are NaN.
  The PC gives 0 (a black fog colour); the PS2's FPU has no NaN (exponent 255 is a number there), so the console
  would give some other colour. paraLLEl-GS gets the same register from the same code, so the comparisons cannot
  see it. A question of the EE's float rules in the decomp (like VU1's fog tonight), not looked into.
- **Fast animations (B2): need an example.** Measured: in play the game runs at exactly 30 game frames a second (the
  walk, vblanks 5500 to 8000: every second vblank sends nothing new), as the PS2 does when it keeps up; the game
  flips only on an odd field (Gfx_FlipBuffers: sceGsSyncV until field 1) and its animations step a fixed amount a
  game frame (the EE timer feeds only its own profiler). So Citadel does not run the game fast; it does not slow down
  where the PS2 did (busy places at 15 or 20 frames a second would be slower on the PS2). An F8 capture of an
  animation that looks too fast, and where, would tell which.
- **Shadows: need an example.** The game names nothing "shadow"; the fog and lighting bugs fixed tonight (whole
  areas drawn unfogged, lit passes dark and tinted in area 70) may be what was seen. Pictures between at 60 looked
  right in the first area's turn. An F8 capture would pin it down.

## Log

- 02:45 A1 done. `--clock` (Holyland's: the drive's clock fixed, run on with the EE's time), `--dump-at` (a list of
  vblanks, port/platform/vblank_list.c with its test), tools/sta_runs.py (the walk, a run with a fresh card and the
  clock) and tools/frame_test.py. PASS on the scene renderer and on paraLLEl-GS: 10 pictures and vblanks 6600-6620
  the same over two runs, the last alone the same (45 s a renderer). Next: A2, getting anywhere.
- 03:20 A2 done. `--start-area N` sets the game's start_area_id: a new game begins in map file N at its own start.
  Tried 0 to 159: 28 map files load (tools/sta_runs.py AREAS), a contact sheet of all looked right; in 41, 42, 52,
  64 and 80 creatures kill the player by 5600 (pictures at 4800, or an invincible switch later). A number with no
  file stops in File_GetBufSize (the game's own). Next: A3, motion cases against paraLLEl-GS.
- 03:05 A3 done: tools/motion_compare.py (the walk and 28 areas, both renderers in one run, field 1 every second
  vblank, worst pictures marked). First run: 15 of 28 areas 25 to 99% off paraLLEl-GS.
- 03:40 B3, three fixes found by it, each checked against VU1 wholly interpreted: (1) VU1 puts the fog shifted into
  XYZF2's w and a big fog carries into ADC, so the GS draws no triangle there; native draws drew them (16d7405).
  (2) The same for triangles left to the clipper (972c82b). (3) The VU clips by |w|, the GPU by w: batches whose
  clipped triangles reach behind the camera now draw VU1's own clipper pieces (7% of the walk's batches; the pieces
  do not move in pictures between: B4). STA_SCENE_MESH_CHECK=1 checks every mesh vertex against VU1's strip. Now
  every area's median is at most 1.43% off (most 0.02%), the worst picture 5%.
- 03:50 A4 done: the game runs at exactly 30 game frames a second in play, animations step a fixed amount a frame;
  nothing in Citadel speeds it up (notes for the owner above; B2 waits for an example).
- 04:20 C1, C2 measured, not needed: 21 draw pipelines on the walk, 21 ms in all cold; at most 263 textures, 34 MB
  (the builder keeps them by place in GS memory). C6: the GS's bilinear in the shader: every area's median 0.00 to
  0.58% off (most 0.00), the worst picture 4.9%; draws 0.18 to 0.24 ms a picture on the GPU at 1x. C3 waits.
- 04:15 The blend rounded where the GS truncates (half a level up for each blended pass, area 70 brighter by 2 to 8
  levels everywhere); fixed in the shader, then the GS's fog rounding (C3) on it. motion_compare: every median at most
  0.16%, the worst picture under 2.4% but area 40's attack (4.7%); mean difference area 10 0.63 to 0.18, 70 2.41 to
  1.64, 83 1.51 to 0.76.
- 04:40 Native draws place every triangle VU1 did not leave to its clipper as the GS reads XYZF2 (16-bit X and Y,
  w 1, nothing clipped: the VU passes a triangle by |w|, so one wholly behind the camera is drawn mirrored on the
  PS2). Every median now at most 0.05%. Left: four single moments (area 40's swing 4.66%, 91 2.32, walk 1.78, 43
  1.56) where VU1's clipper cuts a triangle in front of the camera differently from the GPU. Drawing every clipped
  batch from VU1's pieces brings them to 1.04, 0.08, 0.51, 0.14, but the pieces stand still in pictures between:
  not done until B4 moves them. Scratch space: motion_compare keeps 3 pictures a case (the quota ran out once).
- 04:25 D4: the walk on llvmpipe (VK_DRIVER_FILES=.../lvp_icd.x86_64.json; no Intel or NVIDIA GPU here) runs and
  draws: against the RX 9070 XT at 0.003 to 0.06% of pixels off by more than 8. Windows CI green since 9ace6e7.
  Synchronisation validation in the window at 240 in area 70 (the turn, the walk, the attack): only the known
  ShaderOutputNotConsumed. Next: D1, settings.json.
- 04:50 D1: settings.json (port/platform/settings.c, settings_json.c with cJSON 1.7.18 vendored from Holyland,
  settings_test). Checked by a player's run in a scratch folder: scale 2 and 30 a second taken from the file, the
  file left alone. Later: F1 > Picture > Next Start chooses the renderer and scale for the next start.
- D2: tools/pace_test.py (the walk or an area, in a window, at each rate; the renderer's own counts). The walk:
  at 60, 6999 pictures, late 0.06 ms median and 90th, 6.2 at most, none half a vblank late, 2182 shown again; at
  240, 14881 pictures, the same lateness (6.7 at most), 7885 pictures between made of 21000 offered (13110 with none
  to make: title, menus, movie), 3 passed, 0 for lack of room.
- D3: --compare-renderers at --scale 2 or 3 averages the scene's picture down to the GS's size (picture_shrink.c,
  with its test); motion_compare -- --scale 3 over the 28 areas and the walk: medians 0.6 to 4.7% (most 0.6), the
  worst 14% (area 10); looked at: texture detail and edges sampled finer at 3x, nothing missing or misplaced. A check
  for gross errors at 3x, not of exactness (map_tour.py's role; Citadel has no map tour beyond the area starts).
- B4 done another way: every batch with a clipped triangle now draws, in the game's frame, VU1's own clipper
  pieces (exact), and in the pictures between the triangles whole as the mesh, moved (Draw::shown: frame_only,
  between_only; PortGsRenderer::frame_piece; PORT_GS_MESH_BETWEEN_ONLY). The behind-the-camera test is gone.
  motion_compare: every median at most 0.05%, every worst picture at most 0.69% (area 40's swing 4.66 -> 0.69, 91
  2.32 -> 0.08, the walk 1.78 -> 0.51, 43 1.56 -> 0.14). Pictures between at 60 in area 70's turn looked at.
