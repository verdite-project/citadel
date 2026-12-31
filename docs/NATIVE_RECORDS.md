# Native model and effect records

The scene renderer draws from the record callbacks in [gs_backend.h](../port/include/port/gs_backend.h) by default
(`--draw native`, since 28 December 2026). Use `--draw ps2` for the VU1 path.
`python3 tools/native_check.py --out DIR` checks all of it without a person and exits with pass or fail.
Its `wander` stage plays each area at random, the same way for the same `--seed`; another number finds other draws.
The older `--native-draw` switch controls diversion of strips produced by VU1.

## Draw order and fallback

The game still builds the original tags. A VIF MARK identifies the mesh in the frame's layer chain.
The port reads referenced cameras, fog and point lights at frame send. At the MARK it selects the
camera and fog from the chain, and checks every batch before skipping any setup uploads. A missing
record, unsupported layout or failed conversion leaves the entire mesh on VU1. Unrelated programs
keep their own packets and double-buffer order.

Each MSCAL submits its batch in the game's order. A light map
gets a second draw in context 2. Both draws share the setup, including the mesh's bones. The batch
index is the original strip number before culling. Layer 5's front slots are fixed to the view.
Model and particle identities are allocation serials kept in game memory. Pool compaction and
double buffering preserve them. Reallocation gives a fresh identity.

In comparison, GS recording and VU1 checking modes, VU1 runs alongside the native draws. Its kicks
for those batches go only to the reference or recording. A state load replaces the current run's
host references with records from the saved game. The packet chain remains available if the
requested draw mode or the restored resources cannot support a pending draw.

## Materials and file textures

The game supplies blend factors, alpha and depth tests, depth writes, fog, wrapping, sampling and
colour modulation. The game also supplies per-pixel blending for texture animation. Use
`STA_MATERIAL_CHECK=1` to compare effective draw state against the original registers. This check
retains the uploads. UI also checks inherited state during normal play and uses the compatible
material when a menu changes state outside the sprite queue. It accepts inherited state that leaves
the picture as recorded: either cover equation for an opaque untextured rectangle, and either wrap mode
for a sprite read from within its texture ([scn_ui_state.h](../port/gs/scene/scn_ui_state.h)).

[model_texture.c](../port/platform/model_texture.c) decodes level zero from TTIX entries for RGBA32,
PSMT8 and PSMT4 with 32-bit CSM1 palettes. It validates the transfer dimensions and bounds, preserves
game alpha, and accounts for the palette's index order. The CPU cache follows the game's texture
slots. Installing another entry invalidates the slot, and already queued draws keep the old image.
The renderer keys its copies by image content. The game still uploads textures for the packet path
and shared consumers. The native path also decodes RGB-only 16-bit palettes, copies the game's
16x16 light maps and composes animated textures from the game's scrolled and waved rectangles.
Unsupported transfers and alpha-bearing 16-bit palettes that depend on TEXA retain the GS path.

Native models use a table of 128 sampled images on devices supporting dynamically indexed sampler
arrays with sufficient per-stage limits. The table is immutable for each recorded picture. Slot
fences protect its descriptors. A draw that does not fit, or a device with lower limits, uses
per-draw descriptors. `STA_MODEL_TABLE_FALLBACK=1` forces that path. All 18 paired captures from
areas 22, 70 and 91 matched exactly. The highest occupancy in the 31-case tour was 35 entries.
A shared HUD atlas can still upload its palette. The renderer checks the source block versions
before reading the packed palette directly from the transfer cache.

## Particles and shadow volumes

`Sfx_DrawMesh` uses the model path. `Sfx_DrawBillboard` marks each particle, retaining the game's
colour and fog, rotation, UV rectangle, size and depth bias. The callback receives active particles,
including those outside the current view. Both paths use the corrected first 48 bytes of `FxPrim`.
Its 64-bit model handle now follows the sprite data. Putting it in the rotation union had shifted
the remaining fields so VU1 read the wrong visibility bit. The full host record still occupies
64 bytes on x64, and copying the last frame includes the model handle.

A beam (`port_draw_beam`, the gun's laser: `docs/CHEATS.md`) is the port's own: its MARK (NUM 9) is all there is of it
in the chain, with no packet or VU1 program behind it, so `--draw ps2` has none. It goes to the renderer as a billboard
does: one bone, the aim's frame, and its ends, width and colour in the material's rows. `scn_model.vert`'s
`beam_vertex` makes the beam (4 triangles) and its spot (16 slices). Between two game frames the frame turns and the
ends move along it.

A shadow mesh uses the same setup MARK. Each KAGG packet contains one V4-16 block of triangle
corners and bone indices. A complete frame uses explicit begin and end records, bypasses the
depth copy and mask packets, and counts the extruded prisms against the native depth attachment.
A triangle with a corner off the picture is kept and the prisms are not clipped on the CPU, where VU1 drops the one and
cuts the other (`docs/SCENE_RENDERER.md`, "Shadows").
The original boundaries remain available with `STA_SHADOW_PASS_FALLBACK=1`. Across areas 10, 11,
41 and the area 61 menu, all 28 paired images were identical. `STA_SHADOW_RECORD_FALLBACK=1`
restores VU1 extrusion and `STA_SHADOWS=ps2` also selects the original packet mask.

## Between the game's frames

The game poses its models 30 times a second. A picture between two of its frames has every model part of the way
from the frame before ([scn_skeleton.h](../port/gs/scene/scn_skeleton.h), since 28 December 2026):

- The game hands over each model's whole skeleton, each bone with the one it hangs on (`port_draw_skeleton`). A joint
  is moved in its parent's space, turned at an even rate, and put back on the parent where that is by then. A limb
  swings in an arc and stays on its body. Moved each on its own in a straight line, as before, the bones of a fast
  creature came out up to 75 units too short, and a mesh with one bone turning more than 46 degrees in a game frame,
  or going more than 128 units, was not moved at all: a creature's arm jerked through its blow at 30 a second.
- Joints on the root are moved on their own. The root of the player's arms turns with the view, and the joints on it
  turn back.
- A joint stays where the frame has it on its parent when it went more than 600 units (the fastest projectiles go
  500, a teleport thousands) or turned more than 2.8 radians.
- As the player comes into another area the game moves its whole world to that area's origin (`Map_RecenterWorld`).
  The frame before is moved by as much (`port_world_moved`, `move_world`), so the pictures go on through it.
- When the game changes to another animation without blending into it (the player's arms as an attack starts), the
  new pose is there at once, as on the PS2, unless it is close to the old one.
- A mesh come into view is moved too: its skeleton was known in the frame before.
- Map parts and particles have no skeleton and are moved each on its own, within the same limits.
- The light, the fog and the water's waves are moved with the model, and so are a batch's colours and a particle's
  colour, size and spin. A particle's picture on its sheet and animated textures change as the game changes them.

`STA_MOTION_CHECK=1` measures it: of every three game frames the outer two are taken as if the middle one had not been
drawn, and the pose half way is compared with the game's own middle one. Over 40 seconds of random play in each of the
28 areas the joints were 1.8 units off on average, 8.0 had they not been moved, though the gap is twice the real one.
`native_check.py`'s `motion` stage holds it there. The PS2's path (`--draw ps2`) moves its batches as before.

## Running it

```text
citadel --disc PATH --renderer scene --draw native --render-size 2560x1440 --widescreen=16:9
```

The setting `"draw_path": "ps2"` selects the VU1 path on restart. The default is `"native"`. The independent
`--renderer native` switch selects the older compute renderer. A fixed `--render-size WIDTHxHEIGHT` accepts
640 to 3840 pixels across and 448 to 2160 down, including non-integer multiples of 640x448. The 3D targets,
depth, UI and post-processing use this raster. Set the widescreen shape separately. Omit the fixed size
to retain the existing live integer scale control. The default UI layout still uses 640x448 logical units.

The game thread copies model poses and shares immutable geometry and file images with the renderer.
The scene keeps a converted vertex stream and uploads a block again only when its GPU buffer or
cached copy changes. A buffer replaced while commands are pending is released after the slot's fence.
The GPU clips in homogeneous coordinates. A separate plane rejects triangles suppressed by the
original draw or by fog carry. The GPU check treats a visibility mismatch as a failure even if the
fog intensities match exactly.

The maps draw many faces twice, in two meshes, one over the other: the same three corners, often in
another order. The GS's whole-number Z ties there and the later mesh shows; native's 16-bit depth does the same.
A triangle's corners are taken in the strip's order, as VU1's clipper takes them. (While the depth was D32F they were
sorted by place, or area 33's glowing cracks flashed. That moved the diagonals of a face clipped at the picture's edge,
and with them its light: a wall of area 60 twice as bright in one corner. With D16 the cracks are as still either way.)

Since 2026-12-28 native drawing has the 16-bit depth of the game's own Z buffers (`D16_UNORM`; Holyland's
`depth-by-layers.md` came to the same). Whole numbers tie by themselves, wherever two surfaces come within a level, and
the later draw shows. D32F lost layers the maps lay over a surface as meshes of their own: the moss on area 61's
pillars. Over 1,344 pictures of random play in 28 areas, where the two depths drew differently D16 was nearer the PS2's
way in 2,844 blocks of 4 by 4 pixels and D32F in 4; pixels that flicker (standing, turning and walking, 60 Hz, 3x) were
as many with either. `STA_NATIVE_D32=1` brings D32F back to compare (its
cracks flash), and the rest of this section, up to the pairing of poses, is about it.

Objects set into the map lie in its planes too: a wall that breaks can cover the map's own wall and ceiling around
the hole (area 43), cut into other triangles and placed by a matrix of its own. The game draws an area's parts
first and its objects after them, so on the GS the object shows wherever both come to the same whole Z. One level
of Z is distance^2 / 2^20 units, 0.18 at 430. In D32F the two depths differed by rounding alone,
either way, and the ceiling came through the wall in patches that changed as the camera moved. Every native mesh
that is not a map part (`model_draw_over_map`, from `PORT_DRAW_MAP_PART`) is therefore taken as half a level nearer
(`nearer_levels` in `scn_model.vert`); particles keep their depth. Half, since whole numbers put a surface d levels
behind another (0 <= d <= 1) at the same Z in a share 1 - d of the places: up to half a level the object shows more
often than not. D16 ties by itself and gets none.

Still left to rounding: two parts of the map that overlap without sharing their corners, and two objects that do.
Where two areas are loaded, the second's parts are drawn after the first's objects and would win those ties on the
GS; here the object does.

The picture between two game frames uses the stable instance lifetime, mesh and layer to pair poses.
Camera motion also applies to newly visible objects. The view-relative layer keeps weapons attached
to the camera. Duplicated or reused IDs do not borrow another pose. Native shadow prisms use the
casting instance, mesh, batch and source triangle. Every triangle's place is kept, those facing the light too, so one
that has only now turned from it moves with the rest. The fallback path for old packets uses the
previous pass-order rule.

## UI and screen passes

The game records sprite positions and UVs before sending the batch. A MARK identifies the draw in
its layer. A matching packet permits direct submission of the quads. The renderer keeps the original
draw order and uses logical bounds for the surface tracker. Widescreen anchors operate on the float
coordinates. The debug font and supported Draw_Prim triangles use the same callback. An unsupported
packet is counted separately and forwarded directly, since the original 0x786 program only forwards
its input. Recording and comparison still have the original packet stream.

The history surface keeps its logical 320x224 address and receives twice the density on each axis.
The copy and flash use the full image, with separate records for the brightness fade and letterbox
bars. Radial blur and glow sample one full-resolution image for every ring, including the tint and
optional softening. The water pass uses the game's 10x7 grid, interpolated offsets and letterbox
bounds. Echo and colour filter draws remain in layer order; the flicker filter is an echo half a pixel off, and the
TV mode's shift draws the even rows of the frame before. An in-place layer takes a single
snapshot. Movie frames go straight to transient RGBA textures. Native clears replace the two
environment sprites and ten depth strips. Dual rendering retains the original packets.

## Isolating differences

- `STA_NATIVE_MATERIALS=0` keeps the previous pixel arithmetic and depth format for geometry comparisons.
- `STA_NATIVE_D32=1` gives native drawing a float depth instead of the game's 16 bits.
- `STA_BILLBOARD_RECORD_FALLBACK=1` restores the VU1 billboard path for motion comparisons.
- `STA_NATIVE_UI=0` sends UI and screen draws through their original packets.
- `STA_SCREEN_RECORD_FALLBACK=1` isolates the screen passes while leaving UI records enabled.
- `STA_SCENE_MODEL_CHECK=1` runs the synthetic compute-shader comparison and fails startup if it cannot run or finds a mismatch.
- `tools/native_motion.py --out DIR --disc ISO --cases walk,area_10 --frame-rate 60` compares consecutive
  full-resolution pictures. It reports the maximum differences over the whole picture and over individual
  tiles, including changes between successive frames. Use the material switch above to isolate motion.
  Add `--phases` to request every scheduled image, including intermediate pictures above 60 Hz.
  The tool reports a missing phase if either path skips a picture, for example on a camera cut.
  Ordinary headless captures still have one sample per vblank. Use a window for timing.
- `tools/state_test.py --disc ISO --build out/windows-clang --draw native --check-pending --area 91 --frame-rate 60 --near 3`
  checks the first 14 delivered pictures as well as the regular samples and tests for packet fallback.
  Also try `--save-at 5001` to exercise the other field.

## Checking a run

- `STA_DRAW_CENSUS=FILE` counts native batches, second passes, billboard particles, shadow records,
  skipped VU1 calls and fallbacks. `STA_DRAW_CENSUS_FROM=4800` excludes the startup sequence.
- `STA_SCENE_RECORD_CHECK=1` compares model inputs against VU1 memory and checks the transformed
  vertices of its emitted strips. Use frame captures to compare whole pictures.
- `STA_MODEL_TEXTURE_CHECK=1` compares each newly cached file image to the GS texture decoder.
  `STA_MODEL_TEXTURE_FALLBACK=1` forces the scene to use its GS texture path.
- `ctest --test-dir out/windows-clang -R "draw_record|draw_layers|model_texture|scn_core"`
  exercises the callbacks, fallback, layer tracking, texture decode and shadow projection.

## Integrated Windows checks, 20 December 2026

The native census uses the Japanese disc, a fixed clock, isolated profiles and the scripted inputs
from [motion_compare.py](../tools/motion_compare.py). It covers the walk including the movies, 28
area starts and two pause menus. Each area starts counting at vblank 4,800 except 52 and 64, where
the player can die before then. Those two start at 4,460. The walk starts at 500.

Run `python tools/native_census.py --out out/native-census --strict` with `STA_DISC` set. The report
contains each run's log, frames and census, with one summary row per case. Use this ordinary native
run separately from the VU1, reference and texture checks, which deliberately enable original
transfers. The renderer reports the byte coverage of GS blocks read, including fills, texture
decodes, cache checks and CPU staging. Palette counts use entry size. Native frame snapshots are
counted separately. The census excludes save serialization. It counts GS memory copied to
interpolation scratch space, including partial copies. Frames using only native steps skip that
buffer entirely. With `STA_SCENE_STANDIN_WHOLE=1` the control run copied 4 MiB per extra picture.
All 18 paired captures in areas 22, 70 and 91 matched with those copies enabled and disabled.

| Across the 31 cases at 60 Hz | Count |
|---|---:|
| Model batches | 3,686,138 |
| Active particles | 344,864 |
| Shadow batches | 85,618 |
| Explicit shadow passes | 8,927 |
| 2D batches | 135,404 |
| Screen passes | 75,257 |
| Texture transfer bytes skipped | 8,831,359,424 |
| UI triangles using inherited state | 10 during the walk, zero in the area and pause-menu windows |
| UI material mismatches and world material fallbacks | 0 each |
| GIF primitives received, VU1 runs, GS bytes read | 0 each |

These are draw and read counts. The game still constructs fallback DMA and sends register writes
and some shared uploads. The renderer retains the reference path, menu state checks and GS storage
for pending DMA and old save semantics. These counters cannot certify visual parity.

### Performance and presentation

The following local measurements used an RTX 5080 and a hidden SDL Vulkan window on a 240 Hz
desktop. `STA_HIDDEN_WINDOW=1` exercises presentation and the extra phases between vblanks.
`STA_PROFILE_OUT=FILE` records the CPU and GPU zones. Start from an area 70 state saved at 4,800
for the same executable and draw mode. Load with `--state-load 0 --frames 5204 --widescreen=16:9`
and the area's scripted turns. Leave fast and headless modes off. Keep the data directory isolated.

| Native at 2560x1440 | Pictures taken by window | Extra pictures made / offered | Median lateness | 90th percentile |
|---|---:|---:|---:|---:|
| 60 Hz | 403 | n/a | 0.28 ms | 0.48 ms |
| 120 Hz | 805 | 403 / 404 | 0.29 ms | 0.50 ms |
| 144 Hz | 965 | 563 / 567 | 0.32 ms | 0.62 ms |
| 240 Hz | 1,608 | 1,206 / 1,212 | 0.29 ms | 0.53 ms |

In the earlier comparison at the same `--scale 4` widescreen raster (3840x1792), the median GPU work recorded for a vblank
at 60 Hz was 1.56 ms with native draws and 6.53 ms with PS2 draws. The median render-thread work
was 2.44 ms and 5.88 ms respectively. These timings omit the first 16 profiler frames after loading.
At 240 Hz the window took 1,585 native pictures and 703 PS2 pictures in the same stretch. The
presentation counts include startup. This short run measures one machine, without visible scanout
or a human moving the mouse.

### Visual review

The clipped-polygon shader interpolates light and fog in screen space after clipping the model
in homogeneous coordinates. UVs remain perspective-correct. With the original filtering, the area
70 wall at 5,161 dropped from 48.02% to 0.00% of pixels differing from paraLLEl-GS by more than
eight channel levels. In area 91 at 5,021 the result fell from 27.09% to 0.10%. Devices without
geometry-shader support keep hardware clipping with perspective interpolation for these models.

For a geometry-only comparison set `STA_NATIVE_MATERIALS=0`, `STA_TEXTURE_UPLOAD_FALLBACK=1`
and `STA_SCREEN_RECORD_FALLBACK=1`. The diagnostic path reproduces wrapped billboard corners
and the original per-vertex and particle colour conversion. When VU1 also runs it reads the point
lights at the same instant as the reference. Normal rendering uses frame-stable light records, unwrapped particle
positions, floating-point shading, D32F (until 2026-12-28) and the native screen layers.

With those layers isolated, 32-frame 30 Hz runs of `tools/native_motion.py` with 32-pixel tiles
passed the default spatial and temporal thresholds for the boatman and areas 11, 70 and 91. With
native glow enabled and original filtering, the ferryman and area 70 exceeded the geometry-only
threshold. The brighter glow needs review in motion.

The owner reviewed the area 43 turn in side-by-side captures and in game on `f6b2ad9` and
preferred the corrected native lighting. The following measurements use the original fog inputs
for comparison. Original packets there contain projected depths over
16 million and non-finite texture coordinates. At pixel (280, 100) the valid wall projects to
depth 3,736 and the glow to 5,594, closer to the camera. Replacing native billboards with the
original VU1 billboards still leaves the glow visible. The coverage trace cannot determine which
fragment passes the final GS depth and alpha tests. The reference briefly goes dark here. At 5,301 the difference reached 47.57% of
pixels. The preceding sample at 5,281 differed by 5.67%. In area 83, matching the reference's
per-vertex colour conversion in comparison mode brought the peak from 0.92% to 0.58%. The
30 Hz geometry run of `tools/motion_compare.py --every 10` stayed below 0.7% on the walk,
both menu cases and 27 of the 28 area starts. Area 43 was the exception. For further playtesting,
check close walls, water, flash, HUD transitions and instant mouse turns on a visible display.

### Fog and high-refresh checks, 21 December 2026

In `Light_UpdateFog`, the ambient light and all nearby lights can contribute zero weight on entry
to an area. Dividing by that sum put NaNs into the blend. The vector maths turned them into huge
negative ranges that fed back into the player and the default fog. The fog carry then culled
different groups of meshes each frame. In area 63 the camera stayed still and the input count
held at 5,444 triangles. Between zero and 3,906 survived the strip and fog checks. The world was enabled
throughout that sequence.

Normal native rendering keeps the last valid blend for a zero-weight update and still publishes it
to the active buffer. The reference, packet recording, dual-renderer comparison and
`STA_NATIVE_MATERIALS=0` retain the original inputs. Consequently, use a normal native run to
judge the correction. `STA_SAME_LIGHT=1`, to compare whole pictures, gives
every way of drawing the corrected fog, and native drawing the point lights a frame ahead, as VU1 reads them. The before/after census captures changed in 18 area starts and the area 61
menu. All 20 paired PS2 draw captures from areas 43 and 63 remained identical.

Run `python tools/native_fog_test.py --out out/fog --render-size 2560x1440` with `STA_DISC` set.
The script captures 384 pictures over four rates in areas 43 and 63, including the phases between
vblanks. It checks full-resolution agreement at common timestamps across 60, 120 and 240 Hz.
It also runs the flash detector on 320-pixel-wide copies, checking up to eight neighbours on each
side. A flash affecting 0.2% of the image fails the test. At 640x448 the peak went from 48.340%
to 0.000% in area 43 and from 53.379% to 0.020% in area 63. The fixed 2560x1440 run peaked at
0.000% and 0.014% respectively. Every shared timestamp matched.

`STA_DUMP_PHASES=1` with `--headless --dump-frames DIR` requests same-vblank delivery and
synchronous readback of the scene renderer's intermediate images. A suffix such as `_250` means
one quarter of the way to the next vblank. The extra frames use the presentation renderer's
ordinary interpolation and Vulkan commands. The diagnostic skips the real-time deadline check.
It does not synthesize repeats for unavailable phases. For area 63 use `--at 5312:5327` with
`tools/native_motion.py --phases` for a lit stretch. The original PS2 draw path offered no
intermediate images in the earlier 4,816 through 4,847 stretch.

The area 10 flame enters the frame continuously in native motion while the VU1 version steps
forward on game frames. With the original filtering at 120 Hz, this produced a 4.009% peak
difference at 4,846. With `STA_BILLBOARD_RECORD_FALLBACK=1` to isolate geometry, 96-picture
240 Hz sequences in areas 10, 11 and 70 all passed the spatial and temporal thresholds.
At 144 Hz the camera-turn checks in areas 11 and 70 each captured all 39 expected samples
across 16 vblanks. These checks complement the visual playtest.

For an unattended input check use `STA_HIDDEN_WINDOW=1`, `STA_MOUSE_SWEEP=3000`,
`STA_MOUSE_LEAD_PROBE=1` and `STA_MOUSE_LEAD_LOG=FILE` on a timed state load without scripted
button presses. The probe enables lead with a constant one-degree offset even when the test
options bypass saved settings. The hidden window samples synthetic motion between vblanks without
taking focus or physical mouse events. In the area 70 sweep, after the first two seconds, neither
120 Hz nor 240 Hz reversed the 450-degree-per-second yaw. At 240 Hz the median lead was 4.53 ms.
This measures the renderer's chosen lead. It cannot establish display or physical input latency.

### Area 22 ferryman

The covering below the eyes uses negative vertex alpha. A value of -7 is drawn as 249
because the original vertex format takes the low byte after truncating towards zero.
Convert negative alpha on the vertex before interpolation. Clamping the signed value
in the fragment shader makes the covering disappear and reveals geometry behind it.
Leave nonnegative fractional alpha intact. `STA_SCENE_MODEL_CHECK=1` includes signed
alpha and byte-boundary probes.

To reproduce the view from a new game without a saved boat position, use the
geometry comparison settings above and run the following with `STA_DISC` set.

```text
python tools/native_motion.py --cases boatman --frame-rate 30 --tile 32 --out out/ferry-check
```

The case boards at the initial dock and captures 32 consecutive frames during dialogue.
The tile check catches an error confined to the lower face even when most of the frame matches.

## Texture and state validation after material migration

On the Japanese disc, all 122,067,984 texels in 3,705 nonempty TTIX images matched the GS decoder.
The empty `A_NULL` placeholder uses one transparent texel. With `STA_MATERIAL_CHECK=1` and
`STA_MODEL_TEXTURE_CHECK=1`, 28 starts through vblank 5,322 at 30 Hz produced 4,710,462 model draws,
106,410 light-map draws and 513,313 particles with no material mismatches or fallbacks in those
categories. The image check excludes animated composites and the empty placeholder.

`STA_TEXTURE_UPLOAD_FALLBACK=1` retains all transfers. Toggling it left 56 captures across areas
10, 22, 80 and 91 identical. After vblank 4,800, areas 22 and 70 retained two shared HUD uploads
per game frame (51,200 bytes). The census reports queued, skipped and transferred bytes separately.

### Restoring an in-flight frame

Version 2 states keep the live draw records and interpolation endpoints. File images resolve
through the restored texture slots. Generated images and displaced textures are stored once per
state, and converted geometry is rebuilt from the game's mesh blocks. A missing input disables
replay of the extra picture. The existing GS compatibility image remains available during the
transition, so a cold load can still perform surface fills. The census above is for uninterrupted
play. Use separate data directories for different builds.

At 60 Hz in areas 22, 70 and 91, a cold load of a state saved at vblank 5,000 and a load from a
running area 10 each reproduced all 17 sampled pictures from 5,003 through 5,100. These include
the first interpolated picture and the pending frame. The wider 12-run check compared 192 pictures.
Of these, 191 were identical. In the remaining picture (area 10, vblank 4,923), four pixels differed
by one level. This replaces the previous area 91 transient of up to 40 levels at 5,006 and 5,007.
In four additional runs during menu or camera movement, all 60 captures matched exactly. The
reference GS state test matched all four samples. The PS2 scene path differed by one level on
24 pixels in one of six samples.

### UI material and motion coverage

HUD sprites and glyphs submit their file atlas and the game's blend, filter and depth choices directly.
The menu renderer uses the compatibility material for inherited sampler or test state that differs
from its record. The startup logo selects repeat explicitly. Damage flashes, status tints, the
crosshair and scope use the game's overlay blend, depth and texture choices. Across nine area
starts the overlay change left all 36 sampled frames identical. Each run reported ten UI triangles
using inherited state including startup, with zero mismatches. Shared atlas uploads remain
available to compatibility draws.

The renderer moves every 2D piece between the game's frames, corners and colours (`scn_ui_motion.h`), and finds each in
the frame before by its name (`port/include/port/ui_record.h`). A list whose rows pass through the layout's places names
the row: the save and load wheels (their slot) and every `ui_anims` list. **A new list of that kind must call
`port_ui_row`**: its rows show the same plates, in a drawing order that shifts as it turns, and without a name slot 1's
plates went to its neighbour for a frame. Elsewhere the layout's element is the name (`Ui_DrawList`, `Ui_DrawElem`);
within either, sprites and letters are counted as drawn.

What is drawn outside these (messages, scroll bars, the screen's tints) has no name. It is found again by its texture and texture
coordinates and its place in the drawing order: the two frames' orders are laid along each other so that most pieces
match, in runs that move together. A match is believed when the piece has not moved, when the one drawn just before or
after moved with it, or when nothing else looks like it. Pieces the frame before did not
have, drawn one after another, go together with the nearest one matched, of their own list if it has any. Ambiguous pieces, other pictures and jumps of more than 128 pixels hold the current pose.

A picture at the very start of the way must be the game's previous frame. Against the same run at 30 a second, pixels
off by more than 8, on average: the pause menu coming in 13.0% before and 0.8% after (area 61), going out 12.1% and 0.7%
(area 10), the title's list 1.1% and 0.5%. What is left is mostly pieces in their first frame.
`tools/menu_motion_test.py` checks this over the title, options, save wheel, status, databook and shop (the `menus` stage
of `tools/native_check.py`): at most 0.6% on the save wheel, where rows without names made 21%.

With `STA_MATERIAL_CHECK=1`, loading state 4,799 and playing through vblank 5,334 yielded 13,250
to 13,300 direct UI triangles in each of areas 10, 61 and 91, with zero material mismatches.
The area 61 menu run interpolated 908 UI instances
at the 60 FPS setting.
