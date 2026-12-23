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
- [x] C4. Holyland's black-screen fixes that apply (lost surfaces, stuck submits).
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
- **Update, 21 December 2026.** A later area 63 trace showed the world enabled during the flicker.
  A zero light-weight sum caused invalid fog, followed by large changes in which meshes survived
  fog culling. The [native fog fix and regression test](../NATIVE_RECORDS.md#fog-and-high-refresh-checks-21-december-2026)
  cover that case. The observation below describes the earlier build.
- **Area 63 flickers its 3D at 15 Hz, in the game, not the renderer.** With a new game begun in area 63
  (--start-area 63), from vblank 4852 on every second game frame draws no world: Frame_RenderGame skips it while
  Hud_IsWorldActive() is false, and hud_draw.c sets hud_world_active only when the menu event is MENU_EV_IDLE, which
  here it is every other frame. paraLLEl-GS shows it too. It may come from starting a game in an area that way (a
  developer's start) rather than from play; worth a look if it is ever seen in play.
- **Area 40's fog colour from a NaN: looked into, harmless.** UBSan flags decomp light.c:39 (Fog_SetReg) in area 40:
  an enemy's fog colour is 0xFFFFFFFF (the PS2's largest negative number, the PC's NaN), drawn with fog constants so
  large there is no fog. Both give 0 a channel, and with no fog the colour is not used. Left as it is.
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

(Times are the commits'. Each entry's numbers are in its commit message.)

- 02:39 e8fba28: a vblank with nothing new shown again with no GPU work (before the loop); 9ace6e7: Windows CI fixed.
- 02:50 A1, 2a05f84: --clock, --dump-at, tools/frame_test.py (PASS on scene and paraLLEl-GS).
- 02:55 A2, f696d72: --start-area N; 28 map files load (tools/sta_runs.py AREAS).
- 03:12 A3, 4592742: tools/motion_compare.py. First run: 15 of 28 areas 25 to 99% off paraLLEl-GS.
- 03:12 to 03:32 B3: 16d7405 (the fog carried into ADC), 972c82b (the same for clipped triangles), 09c137e (the
  clipper's pieces where a clipped triangle reaches behind the camera; STA_SCENE_MESH_CHECK=1).
- 03:35 A4, 1de9e3e: the game runs at exactly 30 game frames a second in play; animations step a fixed amount a
  frame; nothing in Citadel speeds them (B2 waits for an example: For the owner).
- 03:37 C1, C2, 738752e: measured, not needed (21 pipelines, 21 ms in all cold; at most 263 textures, 34 MB).
- 03:53 C6, 9ee7f4e: the GS's bilinear. 04:01 C3, 12c4d0b: the blend truncates as the GS's, then the GS's fog
  rounding.
- 04:13 49fe35f: triangles VU1 does not clip placed as the GS reads XYZF2, not clipped by the GPU.
- 04:18 D4, 18d00dd: llvmpipe draws as the RX 9070 XT does (0.06% at most); validation at 240 clean.
- 04:21 D1, 62c83cc: settings.json. 04:47 177ef08: F1 > Picture > Next Start.
- 04:26 D2, 1e14b2e: tools/pace_test.py (every picture on time at 60, 240).
- 04:33 D3, 5c6818c: comparing at 2x and 3x (averaged down; texture detail differs, nothing missing).
- 04:44 B4, 5b019c7: game frames draw VU1's clipper pieces for every clipped triangle, the pictures between the
  triangles whole and moved. Every area's median at most 0.05% off paraLLEl-GS, every case's worst picture at most
  0.69%.
- 04:51 17e2784: docs/SCENE_RENDERER.md brought up to date (ae7c392's message named it, its edit had not applied).
- The walk at 60 in a window at the end: GPU 1.24 ms a picture, sta-scene 2.45 ms, the game's thread 1.70 ms; the
  pictures 16.68 ms apart (16.81 at most).
- C4: a lost GPU ends the game with a message (it went on behind a black window); a surface that cannot be made
  (GPU memory full) is made again at the next scene instead of drawing black for good (tested by failing the first 6:
  the walk's picture at 5601 byte for byte the normal one; what was drawn while one was missing stays lost until drawn
  again).
- 05:05 tools/between_check.py (pictures between against their game frames: (d(P,A) + d(P,B)) / d(A,B), about 1.6
  for a picture moved half way over textures, 1.0 for one repeated). It found area 70's lit passes dark and tinted
  again in the pictures between: a clipped triangle reaching behind the camera is cut wrongly by the GPU whole or
  moved. Such a batch now draws VU1's pieces in every picture (standing), the others as before (pieces in frames,
  triangles moved between): area 70's worst 2.84 -> 1.76, median 1.85 -> 1.09. Area 63's 8.4 is the game's (above).
- 05:35 Texture images pooled: the renderer thread spent a quarter of its time making and freeing texture images in
  the driver (the game re-uploads its textures all the time); released ones are now kept (64 MB at most) and reused.
  The walk at 60: 620 made, 77,456 reused; sta-scene 2.45 -> 1.99 ms a picture (a vblank built and recorded 0.91 ->
  0.53). Pictures as before; validation at 240, ASan + UBSan on the walk at 60 clean.
- 05:40 The end state, motion_compare over all 32 cases (the walk, 28 areas, 2 pause menus... and area 63): every
  median at most 0.05% of pixels off by more than 8, every worst picture at most 0.69% (area 40's swing).

## Next (not started)
- The renderer thread's CPU: the upload copy into the CPU's GS memory (scn_memory.cpp upload: about 10% of the thread,
  a pixel at a time already by tables: a block at a time would need SIMD) and the uploads' content hashing (mix64,
  about 6%). Together about 0.2 ms a picture.
- The 2D moved in pictures between (Holyland's gif_moves.h; its older interpolation machinery: a port of its own).
- Rates by the screen's clock (144, 165 Hz), Holyland's picture clock.
- Anisotropic filtering (a setting) on top of the GS's bilinear: needs the texture's levels made on the PC.
