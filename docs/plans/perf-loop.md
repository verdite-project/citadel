# The scene renderer's speed: the morning loop (2026-12-08, 08:00 to 12:30)

The owner's goal: where the scene renderer still does the GS's work the GS's way (memory in the GS's layout, copies
and decodes through it, one draw at a time), do it the PC's way; and find GPU time spent for nothing (Holyland's
lesson: its skinned parts alternated two pipelines draw by draw, so nothing could be merged) and consolidate it.
Branch `scene-perf` off `scene-renderer`, a draft PR stacked on PR #4.

## Rules (each round)

1. Read this file. Take the first item not done in the backlog (one blocked on the owner: skip it, note why under
   "For the owner").
2. Read Holyland's version first where it has one (memory: follow-holyland); deviate only where Citadel forces it.
3. Do the item whole: code, a unit test for logic testable alone, docs. Measure before and after (the walk, the
   profiler's GPU kinds and lanes; at 1x and at 3x where the item is pixel work). **The pictures must not change**:
   the walk's dumps (`--dump-at`, frame_test's vblanks and the turn) byte for byte against the branch's base, at 30
   and 60; where an item cannot be exact, motion_compare over every area no worse than the base. Checks: build,
   ctest, ASan + UBSan on changed C/C++ touching memory or parsing (out/linux-clang-asan), Vulkan synchronisation
   validation for renderer changes, clang-tidy (bugprone, clang-analyzer, performance) on the changed lines.
4. Commit on `scene-perf` (no Co-Authored-By, no session URL) and push. Never merge, never touch `main` or
   `scene-renderer`, never rewrite history.
5. Write the result in the log below, and the next round's starting point. Update the draft PR's description every
   few rounds, not every round.
6. After 12:00 start no new item that will not finish by 12:30. The last round: the PR's description, the memory note
   scene-renderer, and stop the loop.

Practical: disc ../sta-decomp/baserom/sta_jp.iso; --saves an empty scratch folder; recordings and dumps in the
scratchpad (quota ~6 GB). Measuring: the walk headless to 8000 with STA_PROFILE=1 STA_PROFILE_OUT=F,
tools/sampler/frames_report.py F --skip 5500; STA_SCENE_TRACE=V shows a vblank's steps.

## The base (3674a3a, the walk at 60, 1x, headless, vblanks 5500 to 8000, RX 9070 XT)

| lane | ms a picture | |
|---|---|---|
| GPU scene | 1.34 | draws 0.61 (80 calls), copies 0.37 (24), "CLUT loads" 0.33 (60: the texture decodes on the GPU), uploads 0.03 |
| sta-scene | 2.42 | packets taken in 1.81, a vblank built and recorded 0.60 |
| citadel (the game) | 1.76 | VU1 0x096 0.54, 0x372 0.27, 0x000 0.22, DMA 0.20 |

What the trace of vblank 6001 shows (one game frame of the first area):
- **One 16x16 texture decoded on the GPU 140 times**, each for a draw of one triangle (tbp 12608: written by a
  surface, so not decoded on the CPU). A GPU-decoded texture is "this draw's alone": never looked up again.
- **The frame copied whole before each of 12 sprites** (`feedback_copy` of the 640x448 frame: the draws read the
  frame they draw into, each after the one before wrote there).
- 211 draws, many of 3 to 30 vertices with the same state in a row; spills and fills (the GS's memory moved between
  surfaces through the GPU's copy in the GS's layout) around the scratch buffers.

## Backlog

### P. Waste: the same work done again
- [x] P1. GPU-decoded textures looked up again while their blocks have not changed (the 140 decodes a frame).
- [x] P2. Feedback copies: only the rectangle the draw reads, not the whole surface.
- [ ] P3. Draws merged: a run of draws with the same state (pipeline, texture, surfaces, scissor) one draw call.
- [ ] P4. Barriers: a full barrier after each step; only where the next step reads what the last wrote.

### N. The GS's way done the PC's way
- [ ] N1. (first step done: each only over the pages its blocks are in) Spills and fills (a surface's content moved to another through the GS-layout buffer): image to image
      where the two have the same layout (a copy or a draw), the buffer only where the formats differ.
- [ ] N2. (half kept: the depth part) A draw that covers whole pages of a surface needs no fill of them first (SCENE_RENDERER.md's Next 4).
- [ ] N3. (uploads compared byte for byte, the front end's image in one call, the late readback: done) The renderer thread's packets (1.81 ms): where it goes (the front end, the upload copy into the CPU's GS
      memory, the hashing), and the biggest piece cut.
- [ ] N4. The texture decodes on the CPU for big new textures: on the GPU (SCENE_RENDERER.md's Next 4).

- [x] N5. The GS's bilinear by the GPU's filter where it is exact (found by STA_SCENE_STEP_TIMES; done 09:23).

### M. Measure at the owner's settings
- [ ] M1. The same tables at 3x (pixel work), in a window, at 60 and 240.

## For the owner

## Log

- 08:22 P1, 13463d8: a texture decoded on the GPU is looked up again (by its key, as the CPU's) while its blocks' newest version
  is the one decoded and the GPU's copy still holds them all. The walk at 60, 1x: GPU 1.34 -> 0.86 ms a picture
  ("CLUT loads", the decodes, 0.33 -> 0.04; draws 0.61 -> 0.41: the decodes' barriers between them), sta-scene's
  build and record 0.60 -> 0.42. Pictures byte for byte the base's at 30 and 60 (53 dumps each). ASan + UBSan and
  sync validation on the walk clean; tidy clean. tests: test_gpu_texture_reused.
- 08:39 P2, 9798b86: a feedback copy takes the texels the draw reads and two more each side (the whole surface where a
  region clamp or repeat or texels outside it may be read), and stands for later draws only inside what it took.
  The profiler's "gpu copies" split into spills, fills, feedback copies and texture decodes (new GpuWork kinds).
  The walk at 1x: feedback copies 0.127 -> 0.069 ms a picture (21 a picture); at 3x the saving is 9 times the
  pixels. The rest of "copies" is the spills (0.157, 12) and fills (0.144, 14): N1 next. Pictures byte for byte the
  base's (walk at 30 and 60); motion_compare over all 31 cases the same numbers as the base's.
- 08:54 N1 (first step), 4b2e50d: a spill's dispatch and a fill's draw cover only the pages its blocks are in (blocks_rect),
  not the whole surface: spills 0.157 -> 0.141, fills 0.144 -> 0.133 ms at 1x (most move whole buffers). Pictures
  byte for byte. Tool: STA_SCENE_STEP_TIMES=V, each step of vblank V timed on the GPU, the dearest listed. At 3x it
  showed one draw, a glow (four offset copies of a 256x256 buffer over the frame, 4 screens of pixels), 0.40 ms of
  the frame's 1.73, shading at 25 Gpixel/s against the clear's 130: the GS's bilinear done as four fetches.
- 09:23 fda3d56, the GS's bilinear by the GPU's filter (new item, from the step times): the point moved to its 4 bits of
  fraction, one sample, the sum truncated; exact where the GPU's filter keeps 1/256 of a level, so checked on the GPU at
  the start (scn_filter_check.comp; RADV exact, llvmpipe rounds: it keeps the four fetches). Found on the way: the
  sampler's own wrap of a far-off coordinate (a sliver of a triangle, area 40's swing) differs from the integer wrap;
  the texel is now found as the four fetches find it, and the check covers far-off points. The glow draw 0.40 -> 0.10
  ms at 3x. The walk: GPU at 1x 0.88 -> 0.81, at 3x 2.38 -> 1.87 ms a picture (the base 3.19). Pictures byte for byte
  the base's: the walk at 30, 60 and 3x, llvmpipe, area 40's swing; motion_compare's 31 cases the same numbers.

- Uploads compared byte for byte, not hashed (N3, part): an upload of the same bytes to the same place is skipped;
  it was found by hashing every upload (mix64, 7% of the renderer thread); now the last bytes sent to each place are
  kept (swapped in, no copy; 64 MB at most) and compared. Packets taken in 1.80 -> 1.69 ms a picture. Pictures byte
  for byte. Tried and left out: the texture lookup kept for the last 8 textures, not the last one (98.7% of lookups
  hit the last already; the misses are the dear ones, after the books change).
  The renderer thread's CPU (sampled, the walk): GIF packets to primitives and draws 41% (claim 13.5%, the texture
  lookup's misses 11%), uploads 26%, meshes 19%, recording 13%.

- 10:20 5f15e05: the GS front end gives an IMAGE tag's qwords in a packet in one call (it gave them 16 bytes at a
  time: a vector insert and a memmove each, found by gdb's stacks of the renderer thread; the in-house sampler's
  frame-pointer walk loses a leaf memcpy's caller).
- 10:24 da7789c: **the flash recorder's small pixels read the whole picture back late, every vblank in a window**:
  give() took a request without the image for a renderer that cannot keep the picture on the GPU, so the renderer
  thread waited for the GPU to finish and copied the full picture each vblank (5.2 ms a vblank at 3x; the flash
  recorder kept 0.4 s of full-size pictures instead of 2 s). The wait is a zone of its own now.
- In a window, the walk (vblanks 5500 to 8000), base 3674a3a against now:

  | | 60, 1x: base / now | 240, 3x: base / now |
  |---|---|---|
  | GPU ms a vblank (its own picture) | 1.50 / 0.98 | 2.77 / 2.02 |
  | a picture between on the GPU (planned, 90th percentile) | | 2.98 / 2.06 |
  | sta-scene busy ms a vblank | 2.45 / 2.01 | 11.43 / 3.52 |
  | ... a vblank built and recorded | 0.67 / 0.60 | 7.83 / 0.52 |
  | ... packets taken in | 1.78 / 1.41 | 1.77 / 1.37 |

- N2: a sprite that writes every pixel of whole pages (no blend, no masked bits, no destination alpha test, each alpha
  test outcome writing the whole colour, each depth test passing, every line, not 24-bit) is not given those pages'
  old content first; a depth buffer neither read (ZTST always) nor written is not brought in sync at all. The walk:
  fills 10,630 -> 8,765, 2 M blocks not filled; draws 137k -> 128k (fewer batches cut by fills). GPU at 1x 0.81 ->
  0.74 ms a picture (spills 0.141 -> 0.108, fills 0.133 -> 0.088), at 3x 1.87 -> 1.73. Pictures byte for byte (the
  walk at 30, 60, 3x; motion_compare's 31 cases the same). tests: test_overwrite_no_fill.

- A texture decoded on the GPU decodes only the texels its draw reads, two more each side (all of it where a repeat
  reaches an edge or a region wraps), and brings only their blocks into the GPU's copy. The frame's end read the
  640x448 frame as a 1024x1024 texture (to halve it): a row past the frame surface made it decode all 1024x1024 from
  the GPU's copy after spilling four surfaces into it. The walk: spills 9,805 -> 7,930, fills 8,765 -> 7,129; GPU at
  1x 0.74 -> 0.72, at 3x 1.73 -> 1.71 ms a picture. Pictures byte for byte; motion_compare's 31 cases the same.

- Pictures between: the stand-in of the GPU's copy of GS memory (4 MB) copied whole for a kept frame's first picture
  between only; after it only the blocks the one before wrote (its spills and blocks copied in; whole again where it
  wrote by a transfer or a copy). On the RX 9070 XT the 4 MB copy is about 12 us, so nothing to see here; on a GPU
  with a tenth of its bandwidth it is a tenth of a millisecond a picture between. Checked: at 240 and 3x in a window,
  F8's 120 pictures byte for byte those of STA_SCENE_STANDIN_WHOLE=1 (whole every time). Sync validation could not
  exercise it: under validation no picture between is made in time.

- 11:45 N2's page half taken out again: the final check on llvmpipe found vblank 6001 (a picture between) 822 pixels
  off the base in its top rows (bisected to 76e6fd5). llvmpipe does not draw every pixel of a sprite that the GS's rule
  covers, so a page left unfilled kept stale pixels there; RADV covers them all. Pictures that hang on the GPU's
  rasteriser are not exact, so pages a sprite overwrites are filled again as before. Kept: a depth buffer neither
  tested (ALWAYS) nor written is not brought in sync. After it: llvmpipe 6 of 6 the base's, the walk at 30 and 60
  byte for byte, motion_compare's 31 cases the same. GPU at 1x 0.72 -> 0.78 ms a picture (the walk, headless).

## The end state (5a2cf78, in a window, the walk, vblanks 5500 to 8000)

| | 60, 1x: base / end | 240, 3x: base / end |
|---|---|---|
| GPU ms a vblank (its own picture) | 1.50 / 0.95 | 2.77 / 2.00 |
| a picture between on the GPU (planned) | | 2.98 / 2.05 |
| sta-scene busy ms a vblank | 2.45 / 1.93 | 11.43 / 3.45 |

## Next (not started)

- The glow (first area, 4 offset copies of a 256x256 buffer added over the frame, 4 screens of pixels: still the
  dearest draw, ~0.25 ms at 3x): one pass sampling the four. Exact only if the shader's coverage and texture
  coordinates match the rasteriser's to the last bit; Holyland's like fusion (KF4_SCN_FUSE_280) stayed off.
- N2's pages, exactly: skip a fill only where the drawer's sprite is known to cover the pages on this GPU (a start-up
  check, as for the filter), or draw such sprites so their coverage is the GS's on any rasteriser.
- Spill-then-fill between surfaces of the same format as image copies page by page (the layout within a page does not
  depend on the buffer's width): fewer passes, and at 2x and 3x the detail kept (a spill takes the top-left pixel).
- The frame's end: full-screen triangles scissored one row past the picture (to 448) make the frame surface 480 rows,
  over the Z buffer's first pages, so they are filled and spilled back and forth each frame.
- A picture between copies each surface the frame writes into its stand-in (~70 us at 3x a picture between).
- The renderer thread: uploads' swizzled writes (16% of it), the per-primitive claim and texture lookups (a mesh
  batch could claim once for its box).
- Tools: the in-house sampler's frame-pointer walk loses a leaf function's (memcpy's) caller; gdb's batch stacks of
  the thread found it (ptrace is allowed here; perf is not, perf_event_paranoid 2).
