# The scene renderer

By default it draws from the game's own records (`--draw native`); what follows here is `--draw ps2`. See [native renderer controls and coverage](NATIVE_RECORDS.md).

`--renderer scene` (port/gs/scene/). Holyland's direction for Citadel: draw the game's frames the way a PC game
draws, on the GPU's own rasteriser, depth test and blending, instead of emulating the GS pixel by pixel. Slice 1
(2026-12-07): the GS's stream drawn as a scene of passes and draws, matching paraLLEl-GS, at 1x, 2x or 3x. Slice 2
(2026-12-07): the window shows the picture from the GPU, so 2x and 3x cost no more than 1x. Slice 3 (2026-12-07):
native draws, VU1's mesh batches placed by the GPU from their vertices and matrices (`--native-draw`, on). Slice 4
(2026-12-08): pictures between the game's frames (`--frame-rate 60`, on): the game's 30 frames a second shown at 60.
Slice 5 (2026-12-08): pictures at their times, Holyland's formula: the renderer on a thread of its own, each picture
handed out with the time it is shown, the pictures between by pull, and rates above 60 (`--frame-rate 120|180|240`).
Since 2026-12-08 the scene renderer is the default (`--renderer native` for the compute renderer).

## Why

The native renderer (port/gs/native/) is the GS in compute shaders: the 4 MB of GS memory as one buffer in the GS's
own layout; every texel read and pixel write through its swizzle tables; depth test and blending by hand; each
pixel of a batch's rectangle looping over the batch's primitives; a barrier after every dispatch. Once VU1's mesh
programs were native C (b703400: VU1 7.0 to 0.9 ms a picture), that was the biggest cost left.

## How it works

| part | file | what it does |
|---|---|---|
| front end | port/gs/native/gs_front.c (shared) | GIF packets to primitives with their registers, transfers, copies, CLUT loads |
| builder | scn_build.cpp | a vblank's work as a `scn::Scene` (scn_scene.h), in the stream's order: surfaces, textures, draws in batches, the moves of memory between them |
| CPU copy of GS memory | scn_memory.cpp | transfers written in the GS's layout; CLUT loads; textures decoded to RGBA8 |
| who holds each block | scn_blocks.cpp | per 256-byte block: a version, and which holders (the CPU's copy, the GPU's copy, each surface) are in sync |
| blending | scn_blend.cpp | the GS's (A-B)*C+D as the GPU's blend: the source's part in the shader, the destination's by dual-source blending |
| drawer | scn_vulkan.cpp, shaders/ | Vulkan 1.3 dynamic rendering: records the scene at the vblank, three slots in flight as the native renderer |
| meshes | port/platform/vu1_mesh.c, scn_build.cpp, shaders/scn_mesh.vert | --native-draw: VU1's mesh batches as meshes, placed by the GPU |
| pictures between | scn_between.cpp (pairing, moving), scn_vulkan.cpp (the frame kept, stand-ins) | --frame-rate 60: the frame drawn again with its meshes moved half way |
| window | port/platform/window_sdl.c | SDL's Vulkan renderer on the drawer's device: the picture's image drawn as a texture, the overlays and the menu over it |
| its thread | scn_vulkan.cpp (`Inbox`, `ScanoutRing`), port/platform/gs.c | the renderer on `sta-scene`; the pictures shown at their times by the game's thread |
| pull | scn_pull.h, scn_budget.h | which picture between to draw, and when to begin it (Holyland's pcr_pull.h and pcr_budget.h) |
| shown again | scn_repeat.h | a vblank with nothing new: the last picture handed out again, no GPU work (Holyland's scanout_unchanged) |

- **Surfaces.** Each frame or depth buffer drawn into (FRAME's or ZBUF's base, width and format) is an image of its
  own: RGBA8 for colour, D16 for the 16-bit Z buffers, D32F for 24/32-bit Z. Depth is the GPU's: Z as a fraction of
  the format's largest, clamped per pixel by the depth clamp, GEQUAL/GREATER as ZTST says.
- **Textures** are decoded on the CPU from its copy and kept by their content. STA re-uploads the same textures
  every frame; an upload of the same bytes to the same place with nothing written there since is skipped
  altogether, so the texture's blocks keep their version and the texture its image.
- **Memory shared between buffers** (the game does this a lot: a 16-bit scratch buffer drawn over its texture pool,
  the depth buffer read as a texture, a buffer used as a Z buffer then as colour) is handled by the books in
  scn_blocks: a surface that draws over blocks it is not in sync with first gets their content, through the GPU's
  copy of GS memory (a buffer in the GS's layout, the native renderer's): from the CPU's copy (`blocks_to_gpu`) or
  from another surface (`spill`), then `fill`ed into it; not for a depth buffer neither tested nor written. A texture that is a surface's buffer is sampled from the
  surface's image; one drawn into in another format is decoded on the GPU from its copy (`texture_decode`),
  only the texels the draw reads (and two more each side; all of it where a repeat or region wraps), once a vblank
  while its blocks and the GPU's copy of them stand (the first area drew a 16x16 one 140 times a frame,
  each a decode of its own).
- **A draw that reads the surface it draws into** (the frame's own strips) reads a copy made before it
  (`feedback_copy`) of the texels it reads and two more each side, made again only when an earlier draw wrote where
  it reads or it reads outside what was copied.
- **The alpha test's fail modes** are two draws over the same vertices: where it passes, and where it fails with
  AFAIL's writes.

- **The picture stays on the GPU.** Each slot's scanout writes an image of its own (2048 square up to 3x, larger
  above in steps of 512: 4096 at 6x; the picture at its top left, its last column and row repeated once for the window's filter). The drawer's instance has the surface
  extensions and its device VK_KHR_swapchain, and hands them out (`PortGsRenderer::device`,
  port/include/port/gs_backend.h); the window opens SDL's Vulkan renderer on that device and queue and wraps each
  slot's image as a texture (`SDL_PROP_TEXTURE_CREATE_VULKAN_TEXTURE_NUMBER`). The image is shader-read-only between
  vblanks; the slot's next scanout waits, by its barrier on the same queue, for the window's draws of it. If the
  window cannot open on the device (no presenting from that queue, no Vulkan renderer in SDL) it says why and takes
  pixels as before.
- **Pixels only when asked** (`PORT_GS_PIXELS`, `PORT_GS_SMALL`): read back with the slot's work when its vsync asks
  for them, so the flash recorder, which asks every vblank, never waits; asked now and then (`--dump-frames`) the
  picture is read late, with a wait. The flash recorder takes them at the GS's own size (a blit down), 1.1 MB a
  picture at any scale. The developer menu's Save PNG has the window read its picture back
  (`port_window_picture`).

- **Native draws** (`--native-draw on`, the default with this renderer). Where VU1's mesh programs (MSCAL 0x096 and
  0x372, port/platform/vu1_mesh.c) kick a batch's strip, the batch goes to the renderer as a mesh instead
  (`PortGsMesh`, port/include/port/gs_backend.h): its vertices in object space with their matrix index, S T Q
  before the divide, the colours as the program lit them, and the matrices from VU1's memory (screen and clip, by
  index, and the fog's constants). The program still runs whole, so VU1's memory and registers are as before;
  only where its packets go changes. The scene renderer gives the strip to the front end for the GS's state, with
  every triangle the mesh draws marked to be drawn, and the builder makes each triangle from the mesh's vertices
  (found by the front end's vertex serials): `scn_mesh.vert` transforms, divides by w and works out Z and the fog as
  the program does. The triangles 0x096 leaves to its clipper (about 7% in the first area) are drawn whole, clipped
  by the GPU against the same planes (clip distances from the clip matrix) in the pictures between, and in the game's
  own frame drawn as VU1's clipper pieces (below); for what they may cover and sample the builder takes the whole
  scissor rectangle and texture. The pieces also go to the renderers that take packets: `--compare-renderers`'
  reference and `--record-gs` get exactly what they got before (recordings byte for byte the same).
  Positions are the GPU's floats, not the GS's 12.4, so edges move by less than a sixteenth of a GS pixel.
  - **As the PS2 draws them** (2026-12-08, found by tools/motion_compare.py over 28 areas; each checked against
    VU1 wholly interpreted, and `STA_SCENE_MESH_CHECK=1` checks every drawn mesh vertex's place, Z, fog, colour and
    S T Q against the strip VU1 kicked): (1) VU1 puts its fog's FTOI12 shifted left by one into XYZF2's w, so a fog of
    4 or more (the game's "no fog" constants, in most areas) carries into bit 15, the ADC, and the GS draws no
    triangle there: a vertex is drawn only where neither the batch's ADC nor the strip's is set, the clipper's aside,
    and a clipped triangle is left out where its own fog carried (Vu.fog_carried). (2) The fog constants are read as
    the VU reads them (`vu_float`: exponent 255 a number, not the host's NaN or Inf) and FTOI12 saturates. (3) The VU
    clips by |w| (CLIP's test, its clipper by absolute differences), the GPU by w: a triangle the VU does not clip is
    placed as the GS reads XYZF2 (X and Y in 1/16 pixel, their low 16 bits) with w 1 and not clipped (one wholly
    behind the camera is drawn mirrored on the PS2); one it clips is drawn in the game's frame as VU1's own clipper
    pieces (`PortGsRenderer::frame_piece`, `Draw::shown` frame_only) and in the pictures between whole, moved with
    its batch and clipped by the GPU (`PORT_GS_MESH_BETWEEN_ONLY`, between_only), at the eye too where a corner lies
    behind it: such a triangle's attributes are interpolated in its own space (scn_mesh.vert's `v_whole`), as
    Holyland's whole_triangle.h has them, not on the screen as the GS's are (a corner behind the eye has no place on
    the screen: tools/between_check.py found area 70's lit passes dark and area 63 black so). Until 2026-12-11 those
    batches' pictures between drew VU1's pieces moved instead, made for the frame's view: a picture turned past it
    by instant mouse look showed nothing of the rest of a near wall. Mesh triangles wholly off the frame's picture,
    and the batches VU1 draws nothing of (every corner off one side of its clip volume, `port_gs_mesh_left_out`,
    lit for them on a copy of VU1's state), are drawn in the pictures between too, placed by their matrices and
    clipped by the GPU: a turn of instant mouse look shows the world past the frame's edge (Holyland's fast-spin
    drawing, 567fe3dd). Where instant mouse look turns a batch the GPU clips all of it, and a second instance of
    each clipped draw draws what the VU keeps behind the eye, mirrored (its clip place negated, scn_mesh.vert).
    The batches the game draws in layer 5's front entries (`GsPkt_SetLayer`'s: the first-person arms and held item,
    their effects, the HUD, `port/include/port/draw_layers.h`) are fixed to the view: instant mouse look leaves them
    where the game put them on the screen (`mesh_view_fixed`). Until 2026-12-12 they were turned with the world, and
    the sword swung away from the hand at each turn and came back as the game caught up; then, for a day, all of
    layer 5 was taken for the view's, and the map's see-through pass there (the water) slid with the camera.
    The world's triangles VU1 kicks as packets, not meshes (a batch in a mode the native draws leave to it, the
    effects' billboards: `PORT_GS_KICKS_WORLD`, `PortGsRenderer::world_gif`, outside the front entries) are kept as
    `Scene::world_points` and turned in each picture as the shadow volumes are (`turn_screen_points`, their S T Q
    divided by the turned w). They hold only what the frame drew: past its edge a turn shows none of them. The exit
    log counts them (`triangles VU1 placed on the frame turned`); a tour of the 28 areas' starts found none in play,
    every world batch there a mesh.
    VU1's 0x094 batches (a model drawn again light-mapped: the grass) are meshes too, both passes. Before them 15 of the 28 areas
    were 25 to 99% of pixels off paraLLEl-GS (whole areas drawn where the PS2 shows only the fog colour); after, every
    area's median at most 0.05%, every case's worst picture at most 0.69%.
- **The GS's arithmetic** (2026-12-08): textures filtered bilinear as the GS does (four texels weighed by 4 bits of
  fraction, truncated: scn_filter.glsl, Holyland's read_level) where the GPU's sampler weighs finer and rounds. Where
  the GPU's filter keeps enough of its sum (checked at the start, scn_filter_check.comp: a million points, clamped and
  repeated, far off the image too; RADV yes, llvmpipe no) it is done by the GPU's filter, the point moved to its 4
  bits of fraction and the sum truncated, one sample for four fetches (`STA_SCENE_FILTER=fetch4|unit` chooses); the
  blend's sum truncated as the GS's (the blend unit rounds: the shader moves the source part by just under half a
  level, `DRAW_BLEND_DOWN`/`UP`; each blended pass was up to a level bright, area 70 2 to 8 levels over the whole
  picture. Where the destination's factor is 0 or 1, C of 0 or 1 included, the shader makes the source part whole
  instead, down or up, and the sum is exact on any GPU: NVIDIA's blend unit (RTX 5080) does not keep a sum moved by
  0.484 of a level apart from the half, and sums of whole levels came out a level under, every such pass a level
  dark and the game's 16-bit shadow count losing each volume that adds, 2026-12-09); the fog FOGCOL + ((C - FOGCOL) * F + 128) >> 8 with F rounded (paraLLEl-GS's and Holyland's). Mean
  difference against paraLLEl-GS in area 10 0.68 to 0.18, area 83 1.69 to 0.76; the GPU's draws 0.06 ms more a
  picture at 1x.

- **Pictures between** (`--frame-rate 60`, the default with this renderer and native draws; `--frame-rate 30` as the
  PS2). Holyland's design (its `docs/plans/scene-renderer-design.md`, part 7: "the frame's scene drawn again" at time
  t), cut to what Citadel's scene has. In play the game draws a frame every second vblank into the buffer not shown:
  the scene of vblank V draws frame B while A is shown, at V and V + 1, and B is shown from V + 2. So at V + 1 the
  next picture is already drawn, and the picture between is B's scene drawn again with each mesh batch's matrices
  half way back toward A's: nothing is shown later than on the PS2 (no added lag), as Holyland's frame_interp.c.
  - **The frame kept.** A scene with mesh draws is a game frame: kept (swapped out, not copied) with what it lets go
    of held until it goes, so its textures and surfaces stay for drawing it again. A vblank that sends nothing after it
    (only textures let go of, which wait too) gets a picture between, at t = (vblanks since the frame) / (the frames'
    own interval, 2 to 4). Any other scene lets the kept frame go.
  - **Each batch found again** (scn_between.cpp): by its shape (its vertices' places and matrix indices hashed:
    `MeshInstance`, made where its first triangle is drawn). Where a shape is drawn more than once (a corridor's
    pillars), the pairs are taken nearest first by the first clip matrix over all of them, each of the frame before's
    taken once: taken in drawing order, one come into view took another's partner and that one a third's, the last
    left with one far off, moved half way to it and gone from its place for the picture between. Its matrices (those its vertices use) go t of the way,
    element by element: each is the same projection times a rigid move, so this is the move t of the way, a turn
    shrunk to cos(a / 2) half way (0.13% at 0.1 radians a game frame). Holyland slerps its camera; Citadel's scene has
    no camera of its own. A batch that turned more than 0.8 radians (Holyland's INTERP_MAX_TURN, as the projection
    sees it: the trace of clip(B) clip(A)^-1), whose origin came more than 128 nearer the eye or went 128 further
    (the player walks about 14 a frame; a turn leaves it as it is), or whose origin, in view in both, moved more than
    half the screen, is a cut, drawn where the frame has it; when more batches are cuts than moved, the vblank shows the frame before, as
    the PS2. Batches not in the frame before (come into view) are drawn where the frame has them.
  - **Native models** (`--draw native`) are moved by their skeletons, not by these rules: docs/NATIVE_RECORDS.md,
    Between the game's frames.
  - **Stand-ins.** The frame's steps are recorded again, and everything they write goes into a stand-in: each surface
    drawn or filled (copied from the surface as the frame left it), its feedback copy, the textures decoded on the GPU,
    the GPU's copy of GS memory (4 MB, copied for a kept frame's first picture between, after
    that only where the one before wrote; `STA_SCENE_STANDIN_WHOLE=1` copies it whole every time). The frame's own surfaces, textures and memory are never drawn into, so
    the next frame finds them as without pictures between (Holyland: no exact restore). The stand-ins' images are
    pooled by size and format. The picture is read out of the frame's buffer's stand-in (the buffer shown before the
    one shown now) where the PCRTC reads the buffer shown.
  - **The 2D** (the HUD, the menus; native draws only) is moved piece by piece: docs/NATIVE_RECORDS.md, UI material and
    motion coverage.
  - **Not moved**: what VU1's other programs draw (as packets): drawn as in frame B, a vblank early. Triangles VU1 culled for B (backs, outside) stay culled. A surface the frame
    reads before drawing it (none found in the first area) reads B's, not A's.
  - **Triangles off the picture** (2026-12-09): a mesh triangle wholly beside B's picture (inside VU1's clip region,
    so not clipped) draws nothing in B, and the builder left it out; but a picture between shows the view part of the
    way back toward A, so where the turn came from the picture's edge stayed empty: a black strip half a turn's step
    wide, in a turn back and forth at the edge the view swung back to (the first area's near wall at 15 degrees a game
    frame: 60 pixels; the pad's turn: up to 8). With pictures between on (`Builder::set_pictures_between`) such a
    triangle within `between_max_move_pixels` of the scissor rectangle is kept and drawn in the pictures between
    only (`Shown::between_only`, the whole scissor rectangle and texture as a clipped one); the game's own frames
    are as before (byte for byte), and at 30 nothing changes. Near the first area's walls, turning, about half again as many
    mesh triangles reach the builder (`totals`: "off the picture"; 21% more draws), a run 3% slower headless.
  - `STA_SCENE_BETWEEN_LOG=1`: each picture between's batches (moved, cut, not found), and why a vblank had none.
  - The game's own frames are the same pixels at 60 as at 30 (`--dump-frames`, the walk, byte for byte). In a turn the
    picture is half way: the left turn of the walk moves the picture 21 pixels a game frame, the picture between 11
    and 11. Over the walk, from the first area on every vblank between two frames had one (1,319); of the batches
    1.2% cuts (a thing spinning fast), 0.3% not in the frame before.
  - Its cost, in the window at 1x (the walk, vblanks 5500 to 10000, `--frame-rate 60` against 30): the renderer's
    vsync 0.70 to 0.96 ms a picture on average (about 0.5 ms a picture between: the scene recorded again), the GPU
    0.63 to 1.25 ms a picture (about 1.2 ms a picture between: the draws, the textures decoded again, the stand-ins'
    copies). The median picture is unchanged (18.4 and 18.0 ms with the pacing).

- **Pictures at their times** (slice 5, Holyland's formula: its kf4-pc, `pcr_pull.h`, `pcr_budget.h`, the scanout ring,
  `port_video_wait`; its `docs/plans/scene-slice5-results.md` and `pull-pacing.md`).
  - **Why.** Measured in slice 4's form at 240: the game's thread built and recorded each vblank (3 to 7 ms on a game
    frame's) and showed every picture, so its busy time came in two lengths, about 2 and 9 ms by turns. The vblank's
    picture was shown when the build ended, 10 and 23 ms apart by turns (60's pictures between too), and of the pictures
    at phases after it a third had their time come while the thread was busy.
  - **The renderer's thread** (`sta-scene`). The game's thread posts the GIF packets, the meshes (copied) and the vblanks
    to its inbox and goes on; it waits only when the renderer is two vblanks behind (Holyland's `wait_behind_at_most`),
    when the packets held reach 32 MB, or for pixels that must be a given vblank's (`--dump-frames`, comparing, a window
    that takes pixels). Each packet is built in its sender's float mode (an EE fiber's rounds toward zero), as before.
    The queue is shared with the window under a lock (`PortGsDevice::lock_queue`, Holyland's `pcr_queue_lock`).
    `STA_SCENE_THREAD=0` (developers'): each message done on the game's thread as it is posted, for comparing.
  - **Times.** The vblank's own picture is shown at the vblank's time on the pacing's clock (`port_vblank_due_s`): the
    end of the pacing's wait, with the window's events and the menu drawn. It is the vblank's own picture, not two
    vblanks old: the window's draw of it is queued after its work, so nothing waits for the GPU. Above 60 gs.c offers
    the moments between, at phases i / n of the vblank after it (n = 2, 3, 4 at 120, 180, 240), as Holyland's gs.c
    offers its phases. Each picture handed out goes into the scanout ring with its time; the game's thread takes the
    newest whose time has come while the pacing waits (sleeping until the next one's) and between its packets to the GS
    (a picture between only: no events, the menu and overlays as last drawn), the ones before it passed.
  - **Pull** (`scn_pull.h`). A picture between is begun no sooner than its cost before its time (`scn_budget.h`: the last
    32 of each kind, the 90th percentile 1.1 times over, the GPU's time by timestamps), the game's packets queued behind
    it taken in meanwhile (Holyland's `take_packet_ahead`: never past a vblank; the pictures between draw the kept frame,
    which the packets do not touch until their vblank); once the GPU has only the picture before it in flight; and left
    out only when its moment has passed or the next moment offered would be ready no later (`pull_choice`). Nothing is
    left out for a predicted cost, nothing retried. Each is drawn into a slot of its own (eight, with their images), the
    kept frame moved to (vblanks since it + phase) / its interval.
  - **The game first** (`gives_way` and `BetweenRest` in `scn_pull.h`, 2026-12-28; Holyland's issue 397). The game waits
    for a renderer two vblanks behind, so on a GPU too slow for the rate chosen every picture of no new game frame
    slowed the game. While more than one vblank waits behind the one being drawn, those are left out: the pictures
    between, and the vblank's own where it shows no new frame (the window keeps the one it has). Where half of them go
    in half a second they rest (1 s, doubling to 16), and each game frame is drawn once as it is, as at 30; at 60 and
    more it is drawn twice. Only a window's timed pictures: dumps, comparing and `--fast` draw all. Measured on
    llvmpipe with four cores, 400 vblanks of play, the game's speed against full:

    | | area 70 at 30 / 60 / 240 Hz | area 12 at 30 / 60 / 240 Hz |
    |---|---|---|
    | before | 71 / 29 / 27 % | 74 / 30 / 29 % |
    | after | 69 / 73 / 67 % | 73 / 77 / 71 % |

    On the RX 9070 XT (3x, SMAA, 16x anisotropy, 16:9, 240 Hz, areas 12, 70 and 91) none is left out for it: 1,346 of
    1,350 pictures between made, or 1,347.
  - **Measured** (RX 9070 XT, the walk, a real window at 1x; 10,000 vblanks; the profiler over vblanks 5500 to 10000):

    | | committed (slice 4) at 60 | slice 5 at 60 | slice 5 at 240 |
    |---|---|---|---|
    | the vblanks' pictures apart: median / 99th percentile / most (ms) | 15.81 / 26.95 / 42.25 | 16.68 / 16.78 / 17.03 | 16.68 / 16.77 / 17.54 |
    | pictures shown after their time: median / 90th percentile (ms) | | 0.06 / 0.06 | 0.06 / 0.06 |
    | ... more than half a vblank late | | 4 of 9,999 | 1 of 26,877 |
    | pictures between made / offered with a frame to move | | | 16,881 / 16,892 (10 passed, 1 nearer) |
    | the game's thread busy a vblank | 3.99 ms | 1.75 ms | 1.96 ms |
    | `sta-scene` busy a vblank | | | 3.83 ms (0.91 the vblank, 1.38 three pictures between, 1.54 packets) |
    | GPU a vblank | 1.12 ms | 1.14 ms | 1.10 ms (the pictures between's on their own slots: 0.73 ms each) |

    The 13,108 moments offered with nothing to make at 240 are the title, movies and menus (no game frame kept). A
    picture is shown a vblank and more sooner than before: the vblank's own at its time, not two vblanks on.
  - **Exact**: headless (`--dump-frames`, the walk, every 37th vblank to 7600) the same bytes as the committed version at
    30, 60 and 240. Vulkan's validation with synchronisation at 240 in the window: nothing reported. ASan and UBSan: only
    the decomp's misaligned `ScrVal` (known). ThreadSanitizer (a build of its own, `-DSTA_SANITIZE=thread`): no race in
    Citadel's code; two lock-order reports inside PipeWire's and D-Bus's libraries at SDL's start and close.
  - Before exit the renderers are closed (`port_gs_shutdown`): exit's handlers (the flash recorder's, the Vulkan layers')
    must not take down what the thread is using.

- **A vblank shown again** (`scn_repeat.h`; Holyland's `scanout_unchanged`, its slice 5). A vblank whose scene sends
  nothing (no draw, copy, upload or fill, no surface made, no texture decoded), lets go of no buffer the PCRTC reads,
  and reads out the same as the last vblank's own picture is that picture again: its slot handed out once more under
  the vblank's time, with no GPU work, and the flash recorder's newest pixels given again. At 30 that is the second
  vblank of every game frame; in the title, menus and movies' still frames, every vblank with nothing new; at 60 and
  above, a vblank whose picture between is a cut. Not for pixels that must be the vblank's own (dumps, comparing),
  and not where the vblank's own picture was a picture between. `STA_SCENE_REPEAT=0`: every picture made, as before.
  `STA_SCENE_REPEAT_CHECK=1` (developers'): each picture that would be shown again made all the same, both read back
  and compared byte for byte.
  - Citadel's test is whole-scene where Holyland's is per rectangle (its builder forgets the last scanout where a
    write meets it). Citadel's frames draw into the buffer shown next, so a scene that draws anything is a game
    frame's and is made; a scene drawing only away from what is shown would be made again needlessly (none seen).
  - **Measured** (the walk headless, 8000 vblanks, `STA_SCENE_REPEAT_CHECK=1`): at 30, 3,995 vblanks would be shown
    again, every one byte for byte the picture made; at 60, 2,182 (the title, menus and movies), all the same. In a
    real window at 30 (10,000 vblanks): 4,996 shown again; the GPU's time a picture 0.67 to 0.56 ms (the scanout 0.17 to
    0.08 ms: one a game frame); pictures taken 0.06 ms after their times as before.

Not done (counted in `BuildStats`, said when met): DATE, PABE, region clamp/repeat wrap modes, FBMSK masks other than
whole bytes, C = Ad blends, lines and points by the GS's rules (drawn as thin quads), mipmapping, COLCLAMP off. The
first area uses none of them.

## Shadows

The game's shadows are shadow volumes, done as a PS2 can do them (no stencil buffer): each game frame it copies the
frame's depth down to 256x256, counts the volumes into a 16-bit buffer against that copy (faces one way add, the
others subtract), turns the count into a mask and stretches the mask over the frame. On the PS2, and in paraLLEl-GS,
that gives blocky shadows, and blotches over the characters where a volume meets the body that casts it (the count
decided by a level of the copied depth). The scene renderer draws them the PC's way instead (`scn_shadow.h`,
`Step::Kind::shadow`):

- `ShadowWatch` recognises the three parts among the primitives: the depth copy (a sprite reading a Z-format texture),
  the volumes (triangles adding or subtracting into a 16-bit buffer whose ZBUF is the copy), the stretch (that buffer
  sampled onto the frame with `(Cs - Cd) * As + Cd`, TEXA's TA0 0; the vertex black: Enemies_DrawAll sets only its alpha, `patches/game/enemy.patch` the rest to 0).
  The volumes are placed on the frame by the copy's sprite.
- At the stretch, in its place: the volumes counted into an R16 float image at the frame's own size, against the
  frame's own depth; then the frame darkened (toward the stretch's colour, its vertex's times the mask's white texel,
  248: black) where the count says shadow, the edge softened by a 3x3 tent of about a GS pixel.
- The count is of the faces **behind** the frame's depth, not of those in front as the game's is. A closed volume's
  faces add up to 0 along any line of sight, so the two say the same, but the faces behind are never near the eye.
  Where the light is behind a body its shadow runs toward the player and past them: counted in front, everything
  hung on the volume being closed right at the eye.
- The frame's depth is first taken a little nearer than it is, so that a face lying about on a body's skin counts as
  behind it: 16 levels of Z, and nearer than Z 2000 the same distance in the world, 4.2 units (without it near-ties
  blotch the bodies; 64 levels far off began to take real shadows; a corpse at the player's feet flickered under its own
  volume as it breathed). Seen from the dark side a body is therefore steadily in its own shadow, as in paraLLEl-GS. The
  sum is made pixel by pixel, a distance off w, into a depth image of its own (`scn_shadow_depth.frag`,
  `shadow_nearer_z`), so that the count keeps its early depth test (written from the count's own shader it cost 0.8 ms
  at 2560x1440).
  - Until 2026-12-30 it was subtracted from the volumes' Z at each vertex, as a multiple of Z squared: past Z 250,000 (4
    units from the eye) more than Z itself. The volume's end at the eye fell out of the depth's range, behind
    everything, and was not counted: a person swaying a step away, the light behind them, flipped between dark and lit
    as their volume's corners passed the eye, and what lay outside the volume but behind its near faces was darkened:
    sheets of shadow with straight edges over walls far from the body, for a picture or two.
- The native prisms (`docs/NATIVE_RECORDS.md`) are placed homogeneous and whole: the GPU clips them. The game leaves
  out a triangle with a corner off the picture and ends each edge at the first clip plane it crosses; a body's shadow
  came apart as it went over the picture's edge. A face adds or subtracts by the way it is turned in the picture drawn.
- In a picture between (`--frame-rate` 60 and up) the prisms move with the meshes: each corner t of the way from where
  the frame before had it, before anything is clipped or divided by w, whichever way its triangle faced the light then.
  With instant mouse look they are turned as the batches are (`turn_points`: each corner turned by the picture's turn
  about the eye; the frame before's first seen from the frame's view). The volumes from the game's packets
  (`STA_SHADOW_RECORD_FALLBACK=1`) are already divided and clipped: paired by the pass and its number of vertices,
  turned by `turn_screen_points`. Where the frame is darkened is found from where the volumes are in that picture
  (`shadow_box`). Until 2026-12-12 they stayed where the game's frame had them while the world under them turned to
  the hand: shadows dragged behind a turn and caught up.
- The shadow's colour was the PC's stack (Enemies_DrawAll's `Vec v` had only its alpha set): a dark blue on Windows,
  black on the PS2, where those stack words hold a return address and GsPkt_Flush's saved 0xE, denormals that come out
  0. Taken only when black, the blue one was left to the game's own stretch, drawn by the scene renderer as a long
  blue smear across the floor (its count of the 256x256 volumes against the copied depth came out unlike
  paraLLEl-GS's on NVIDIA: the depth copy, `Cs * FIX`, and the counting, `Cs * FIX + Cd` and `(Cd - Cs) * FIX`, each a
  level under in every 5-bit channel, by the blend's half-level move above; with the source made whole the mask is
  paraLLEl-GS's to 12 pixels of 65,536 and `STA_SHADOWS=ps2` draws the game's shadow as paraLLEl-GS does).
- The game's own copy and volumes still draw (256x256: small); only its stretch is replaced. The step costs about 26 us
  of GPU at 1x and 47 at 3x (RX 9070 XT), less than the stretch it replaces. The depth image and the volumes past the
  picture's edges (2026-12-30) add about 0.1 ms at 2560x1440 with a body filling a third of the view and its shadow
  all of it (1.2 ms the whole picture, RTX 5080).
- `STA_SHADOWS=ps2`: the game's way, byte for byte as before. `STA_SHADOW_BIAS=Z`: another bias; `STA_SHADOW_BIAS_REF=Z`: another Z where it begins to grow (0: never).
- The log at the end says how many shadows were drawn so.

## Measured (2026-12-07, RX 9070 XT, the scripted walk into the first area, vblanks 5500 to 10000)

Slice 2, in the window (the flash recorder on, as it is by default):

| | slice 1, 1x | slice 2, 1x | slice 1, 3x | slice 2, 3x |
|---|---|---|---|---|
| median picture (game thread) | 4.12 ms | 2.25 ms | 6.30 ms | 2.30 ms |
| mean picture (game thread) | 3.91 ms | 3.29 ms | 6.62 ms | 3.27 ms |
| window: the picture shown | 0.63 ms | 0.08 ms | 0.85 ms | 0.08 ms |
| the renderer's vsync | 0.63 ms | 0.62 ms | 2.16 ms | 0.61 ms |
| GPU a picture | 0.65 ms | 0.65 ms | 2.47 ms | 1.19 ms |
| ... the scanout (with what is read back) | 0.16 ms | 0.17 ms | 1.43 ms | 0.20 ms |

Pictures against paraLLEl-GS are as before (0.0 to 0.3% off by more than 8 over the walk); the window's picture read
back is the dumped one, byte for byte.

Slice 1, headless:

| | native | scene 1x | scene 3x |
|---|---|---|---|
| GPU a picture | 1.77 ms | 0.63 ms | 2.28 ms |
| ... of it drawing | 1.41 ms | 0.18 ms | 0.38 ms |
| ... the picture read out to the CPU | 0.17 ms | 0.16 ms | 1.44 ms |
| median picture (game thread) | 1.28 ms | 1.87 ms | 2.77 ms |
| pictures off paraLLEl-GS by more than 8 | | 0.0 to 0.6% (title, menus, movies, prologue, the area) | |

The game thread is a little slower than with the native renderer: the builder's CPU work (about 1 ms a game frame:
the ownership books, textures, uploads into the CPU's copy) against the native renderer handing everything to the
GPU. Streaming a new area's textures shows as spikes of 15 to 30 ms (decoding new textures on the CPU).

At 3x the drawing is cheap; the cost was reading the picture back to the CPU for the SDL window (10 MB a picture),
which slice 2 took away.

## Changing the scale in play

Graphics > Resolution in the player menu (Automatic, 1x to 6x), the developer menu's Picture > Scale, or `--debug-at scaleN@V`
change the scale live (`PortGsRenderer::set_scale`, `port_gs_set_scale`). The game's thread asks at a vblank's start;
the window first lets go of its textures of the renderer's pictures (`port_window_forget_pictures`), then the
renderer's thread, with the GPU idle, saves the GS as a save state into memory, lets go of every image a picture's or
a surface's size (the slots', the pictures between, SMAA's, the screen shader's, the stand-ins, the texture pool's
spares), makes the slots' pictures at the new size and loads the state back, which makes the surfaces and textures
again at the new scale. The pictures handed out and not yet shown are dropped, so the change shows one frame late.
When the new pictures cannot be made (GPU memory full) it says so and goes back to the old scale. The other
renderers draw at the scale they started with (the row is dimmed for them).

**Automatic** (`--scale auto`, `"scale": "auto"`; a new player's choice; Holyland's): the scale follows the size the
window shows the picture at (`port/include/port/auto_scale.h`): 2x at 1080 lines, 3x at 1440, 5x at 2160, with no more
pixels across than the window shows; at most 2x on a GPU in the processor and 1x on a software one. A new size is
taken once it has stayed for a quarter of a second. A scale chosen before stays as it was.

## Using it

```
out/linux-clang/citadel --disc ...                    # the scene renderer, 1x, 60 pictures a second
out/linux-clang/citadel --disc ... --scale 3          # 3x (1920x1344); 1 to 6, Graphics > Resolution in play
out/linux-clang/citadel --disc ... --frame-rate 30    # each game frame shown twice, as the PS2
out/linux-clang/citadel --disc ... --frame-rate 240   # four pictures a vblank, the three between by pull
out/linux-clang/citadel --disc ... --compare-renderers --dump-frames DIR --dump-every 251
```

In the developer menu (Shift+F1), Picture: the frame rate, native draws and PS2 scanout change live; the renderer and the
scale are shown (chosen at the start).

settings.json in the working folder (beside saves/ and captures/; Holyland's settings, cut to these) keeps the
player's renderer, scale, frame rate, native draws, PS2 scanout, fullscreen and sharp pixels: read at the start in
place of the defaults, the command line winning for its run, and written when the menu or F11 changes one (a value
given on the command line is never written). A test's run (--headless, --press, --frames, --dump-frames, ...) reads
and writes none. The menu's Next Start row chooses the renderer and scale the next start takes. Kernel: VU1's programs (C, interpreted, compared) change live.

Developers' tools:

- `--record-gs FILE [--record-from V]`: what the GS is given (GIF packets and vblanks), port/include/port/gs_stream.h.
  About 1 MB a vblank in the area.
- `gs_replay FILE native|scene|gs [--compare NAME] [--dump DIR] [--every N] [--from V] [--scale N]`: a recording played into
  renderers without the game: to compare, dump or time them.
- `gs_census FILE [FIRST LAST]`: what the recorded frames hold (targets, textures read from targets, blends, depth,
  uploads, CLUT loads).
- `--clock YYYY-MM-DDTHH:MM:SS`: the PS2's clock fixed at the start (it runs on with the EE's time), so a run is the
  same every time; `--dump-at V,A-B,...`: only those vblanks' pictures dumped.
- `--start-area N`: a new game begins in map file N at its start (Holyland's `--teleport MAP`, cut to a map's own
  start). 28 map files are on the disc (`tools/sta_runs.py`, AREAS); a number with no file stops the game.
- `tools/motion_compare.py --out DIR [--cases a,b] [-- --scale 3]` (Holyland's): the walk and each of the 28 areas a
  new game can begin in (`--start-area`), the turn, a walk, an attack, played once with `--compare-renderers`, a
  field-1 picture every second vblank compared with paraLLEl-GS, the worst ranked and marked (report.md). At 2x or 3x
  the scene's picture is averaged down first (a check for gross errors: texture detail differs at a scale). 2.5
  minutes at 1x.
- `tools/between_check.py --out DIR` (Holyland's motion_compare judges its pictures between so): at 60, each picture
  rated by (d(P, A) + d(P, B)) / d(A, B) against its neighbouring game frames: about 1.6 moved half way, 1.0 repeated,
  well above for something left standing or garbled.
- `tools/pace_test.py [--rates 60,120,240] [--area N]` (Holyland's): in a window, the pictures' lateness after their
  times, the pictures between made and left out, the vblanks shown again.
- `tools/frame_test.py [--renderer scene|native|gs]` (Holyland's): the scripted walk headless with the fixed clock,
  twice, pictures at set vblanks and a stretch of the turn compared byte for byte, and the last dumped alone. Every
  comparison tool stands on it. `tools/sta_runs.py`: the walk and the run, shared by the tools.
- `STA_SCENE_TRACE=V`: vblank V's scene on stderr (surfaces, steps, draws, the builder's counts).
  `STA_SCENE_STEP_TIMES=V`: vblank V's picture's steps timed on the GPU (a timestamp after each; a picture between's
  too, with the stand-ins' copies before them), the time by kind of step and the 40 dearest steps, a 2D draw with the area of its triangles at 1x (the pixels it shades, overlaps counted again).
  Times swing with the GPU's clock: compare runs made alike. The profiler's GPU lane splits the scene renderer's work into draws, spills, fills, feedback copies, texture decodes
  and uploads.
  `STA_SCENE_STEPS=N`: each scene's first N steps only.
- `STA_SCENE_MODEL_CHECK=1` (the native renderer's step 2b): at the start, the draw records' maths in the shader
  (`scn_model.glsl`) against the C's (`port/platform/model_maths.c`) on 20,000 made-up batches in every mode, on the
  GPU; the count of vertices unlike on stderr (RX 9070 XT: 383,338 vertices, none unlike).

`ctest -R scn_core`: the CPU side without a GPU (transfers in every format against gs_swizzle, CLUT and texture
decoding, block lists, the books, every blend against the GS's formula, the builder on a small stream).

## Next

1. ~~Present from the GPU~~ (slice 2).
2. ~~Native draws~~ (slice 3). Left: the program's transform, fog and clipper still run on the CPU for VU1's state;
   a mode that skips them (when nothing reads what they leave) would save their time.
3. ~~Pictures between game frames~~ (slice 4). ~~Rates above 60, pictures at their times, on a thread of its own~~
   (slice 5). Left: rates that are no multiple of 60 (a 144 or 165 Hz
   screen: moments by the screen's clock, Holyland's picture clock); mouse look from the scene. ~~A vblank with
   nothing new shown again without GPU work~~ (Holyland's `scanout_unchanged`, its slice 5: done 2026-12-08).
4. The builder's CPU time: decode new textures on the GPU when they are big, and fewer fills and spills for the
   scratch buffers (a draw that covers a whole page needs no fill).
