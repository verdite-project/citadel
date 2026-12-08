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
- [ ] A3. Motion cases (Holyland's motion_compare.py): menus, combat, creatures, shadows, effects, fades, each
      played by the scene renderer and by paraLLEl-GS and compared picture by picture; a report of the worst frames
      (crops and the differing pixels marked), and pictures between at 60/240 judged against their game frames.
- [ ] A4. The game's speed: game frames a second of play and vblanks a second against the PS2's (30 / 59.94), with
      and without pictures between; what an animation's step is per vblank. Find why animations run fast.

### B. Fix what A finds
- [ ] B1. The shadow artifacts (A3's worst frames): root cause, fix, the tour shows them gone.
- [ ] B2. The fast animations (A4): root cause, fix, the speed check shows the PS2's rate.
- [ ] B3. Whatever else A3 ranks worst, in order.

### C. Holyland's later scene renderer work, where Citadel needs it
- [ ] C1. Every pipeline made before play (no first-use hitches).
- [ ] C2. Kept textures held to a byte cap (Holyland's 256 MiB); the GPU's memory full does not draw black.
- [ ] C3. Fog rounded as the GS rounds it.
- [ ] C4. Holyland's black-screen fixes that apply (lost surfaces, stuck submits).
- [ ] C5. Anisotropic filtering (a setting, off by default).

### D. Slice 6 for players
- [ ] D1. settings.json (working folder): the F1 Picture tab's choices kept; the command line wins; headless and
      --press runs read and write none.
- [ ] D2. tools/pace_test.py: pictures on time at 60/120/240 in a window.
- [ ] D3. tools/map_tour.py on A2: every area compared with paraLLEl-GS at 1x, 2x and 3x.
- [ ] D4. A run on llvmpipe (no Intel or NVIDIA GPU here); Windows CI green.

## Done before the loop
- Slice 5 (15f4d2c); a vblank with nothing new shown again (e8fba28); CI's Windows link fixed (9ace6e7).

## For the owner

## Log

- 02:45 A1 done. `--clock` (Holyland's: the drive's clock fixed, run on with the EE's time), `--dump-at` (a list of
  vblanks, port/platform/vblank_list.c with its test), tools/sta_runs.py (the walk, a run with a fresh card and the
  clock) and tools/frame_test.py. PASS on the scene renderer and on paraLLEl-GS: 10 pictures and vblanks 6600-6620
  the same over two runs, the last alone the same (45 s a renderer). Next: A2, getting anywhere.
- 03:20 A2 done. `--start-area N` sets the game's start_area_id: a new game begins in map file N at its own start.
  Tried 0 to 159: 28 map files load (tools/sta_runs.py AREAS), a contact sheet of all looked right; in 41, 42, 52,
  64 and 80 creatures kill the player by 5600 (pictures at 4800, or an invincible switch later). A number with no
  file stops in File_GetBufSize (the game's own). Next: A3, motion cases against paraLLEl-GS.
