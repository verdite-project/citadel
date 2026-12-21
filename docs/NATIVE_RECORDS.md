# Native model and effect records

Use `--renderer scene --draw native` to run the game through the record callbacks in
[gs_backend.h](../port/include/port/gs_backend.h). Use `--draw ps2` for the VU1 path.
The older `--native-draw` switch controls diversion of strips produced by VU1.

## Draw order and fallback

The game still builds the original tags. A VIF MARK identifies the mesh in the frame's layer chain.
The port reads referenced cameras, fog and point lights at frame send. At the MARK it selects the
camera and fog from the chain, and checks every batch before skipping any setup uploads. A missing
record, unsupported layout or failed conversion leaves the entire mesh on VU1. Unrelated programs
keep their own packets and double-buffer order.

Each MSCAL submits the corresponding batch after the preceding GS material writes. A light map
gets a second draw in context 2. Both draws share the setup, including the mesh's bones. The batch
index is the original strip number before culling. Layer 5's front slots are fixed to the view.
Model and particle identities are allocation serials kept in game memory. Pool compaction and
double buffering preserve them. Reallocation gives a fresh identity.

In comparison, GS recording and VU1 checking modes, VU1 runs alongside the native draws. Its kicks
for those batches go only to the reference or recording. A state load discards host record references.
Pending DMA can use its saved packets until the next complete frame.

## File textures

[model_texture.c](../port/platform/model_texture.c) decodes level zero from TTIX entries for RGBA32,
PSMT8 and PSMT4 with 32-bit CSM1 palettes. It validates the transfer dimensions and bounds, preserves
game alpha, and accounts for the palette's index order. The CPU cache follows the game's texture
slots. Installing another entry invalidates the slot, and already queued draws keep the old image.
The renderer keys its copies by image content. The game still uploads textures for the packet path
and shared consumers. Generated textures, including animated render targets and the second light-map
pass, use the scene's GS texture state. So do unsupported transfers and 16-bit palettes that depend on TEXA.

## Particles and shadow volumes

`Sfx_DrawMesh` uses the model path. `Sfx_DrawBillboard` marks each particle, retaining the game's
colour and fog, rotation, UV rectangle, size and depth bias. The callback receives active particles,
including those outside the current view. Both paths use the corrected first 48 bytes of `FxPrim`.
Its 64-bit model handle now follows the sprite data. Putting it in the rotation union had shifted
the remaining fields so VU1 read the wrong visibility bit. The full host record still occupies
64 bytes on x64, and copying the last frame includes the model handle.

A shadow mesh uses the same setup MARK. Each KAGG packet contains one V4-16 block of triangle
corners and bone indices. The scene projects the extruded prisms in float and uses the existing
depth-copy and mask-stretch draws to place the shadow pass. `STA_SHADOW_RECORD_FALLBACK=1` restores
VU1 extrusion with scene shadows. `STA_SHADOWS=ps2` selects the original packet mask as well.

## Running the experimental renderer

```text
citadel --disc PATH --renderer scene --draw native --render-size 2560x1440 --widescreen=16:9
```

The setting `"draw": "native"` selects this path on restart. The default is `"ps2"`. The independent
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

The picture between two game frames uses the stable instance lifetime, mesh and layer to pair poses.
Camera motion also applies to newly visible objects. The view-relative layer keeps weapons attached
to the camera. Duplicated or reused IDs do not borrow another pose. Native shadow prisms use the
casting instance, mesh, batch and source triangle. A culled face cannot shift the pairing of all
subsequent faces. The fallback path for old packets uses the previous pass-order rule.

## UI and screen passes

The game records sprite positions and UVs before sending the batch. A MARK identifies the draw in
its layer. A matching packet permits direct submission of the quads. The renderer keeps the original
draw order and uses logical bounds for the surface tracker. Widescreen anchors operate on the float
coordinates. The debug font and supported Draw_Prim triangles use the same callback. An unsupported
packet is counted separately and forwarded directly, since the original 0x786 program only forwards
its input. Recording and comparison still have the original packet stream.

The history surface keeps its logical 320x224 address and receives twice the density on each axis.
The copy and flash use the full image, with separate records for the brightness fade and letterbox
bars. Other effects can still use legacy framebuffer sampling. The screen and UI records are disabled
for dual rendering so the reference receives all original packets.

## Isolating differences

- `STA_NATIVE_MATERIALS=0` keeps the previous pixel arithmetic and depth format for geometry comparisons.
- `STA_NATIVE_D16=1` restores the original depth format independently of material shading.
- `STA_BILLBOARD_RECORD_FALLBACK=1` restores the VU1 billboard path for motion comparisons.
- `STA_NATIVE_UI=0` sends UI and screen draws through their original packets.
- `STA_SCREEN_RECORD_FALLBACK=1` isolates the screen passes while leaving UI records enabled.
- `STA_SCENE_MODEL_CHECK=1` runs the synthetic compute-shader comparison and fails startup if it cannot run or finds a mismatch.
- `tools/native_motion.py --out DIR --disc ISO --cases walk,area_10 --frame-rate 60` compares consecutive
  full-resolution pictures. It reports the maximum differences over the whole picture and over individual
  tiles, including changes between successive frames. Use the material switch above to isolate motion.
  Headless captures have one sample per vblank. Checking additional display phases requires a window.
- `tools/state_test.py --disc ISO --build out/windows-clang --renderer scene --draw native --near 3`
  checks save and reload on the same build. Check the first few frames separately when diagnosing a
  transient, since the usual 50-vblank sampling skips them.

## Checking a run

- `STA_DRAW_CENSUS=FILE` counts native batches, second passes, billboard particles, shadow records,
  skipped VU1 calls and fallbacks. `STA_DRAW_CENSUS_FROM=4800` excludes the startup sequence.
- `STA_SCENE_RECORD_CHECK=1` compares model inputs against VU1 memory and checks the transformed
  vertices of its emitted strips. Use frame captures to compare whole pictures.
- `STA_MODEL_TEXTURE_CHECK=1` compares each newly cached file image to the GS texture decoder.
  `STA_MODEL_TEXTURE_FALLBACK=1` forces the scene to use its GS texture path.
- `ctest --test-dir out/windows-clang -R "draw_record|draw_layers|model_texture|scn_core"`
  exercises the callbacks, fallback, layer tracking, texture decode and shadow projection.

On the Japanese disc, a direct comparison against the scene's GS decoder matched all 121,920,528
texels in 3,697 supported TTIX images. Eight 16-bit palettes and one empty indexed image used
fallback. A model-only check across the 28 area starts at 5,600 vblanks each recorded 5,827,181
file draws and 160,431 fallback draws, with no image mismatches. That count predates the billboard
and shadow handoffs. Coverage is limited to those images and scripts.

The shadow check compared native projection with VU1 extrusion on 17 area starts. From vblank
4,800 through 5,322 the native run replaced all 74,826 shadow program calls. Of 238 captures,
223 matched exactly. At worst 0.0293% of the pixels differed by more than three levels in a channel.
The number of completed shadow passes differed by one in each of areas 42, 63 and 81, whose sampled
pictures matched. In area 91, saving at vblank 5,000 and loading in a fresh process reproduced all
11 captures at 20-vblank intervals through 5,220, with either extrusion path.

## Integrated Windows checks

The RTX 5080 run used the Japanese disc at 1x, the scripted walk through vblank 7,600, all
28 area starts through vblank 5,320 and the two menu cases through vblank 5,700. Inputs came
from `tools/motion_compare.py`, with the scene renderer alone, a fixed clock, 60 Hz and
`STA_MODEL_TEXTURE_CHECK=1`. Totals include startup on each run. Use `tools/draw_census.py --draw native`
for a shorter coverage check that omits startup from its per-frame means.

| Draw type | Result across the 31 cases |
|---|---|
| Model batches | 6,152,246 from records |
| Active billboards | 580,918 from records |
| Shadow batches | 160,265 from records |
| 2D | 2,539,083 batches from records and 606,700 packets forwarded from VIF unpack memory |
| Screen passes | 16,243 from records |
| Sampled images | 28,106,589 draws from file images, 191,788 via the GS texture path |
| VU1 | No program calls in the sampled runs. The census counted 144,583 empty setups skipped. |

The image check compared new cache entries against the existing decoder and reported zero
differences. The fallback counter includes render targets and screen passes. Static texture
uploads are still issued for other consumers. A zero VU1 count does not imply zero GIF packets
or GS memory traffic.

The Japanese and English launchers both ran through vblank 5,480 at 2560x1440, with SMAA,
16x anisotropy and 240 Hz requested. Headless checks cannot establish presentation at 240 Hz.
The separate fixed-size tests included 1365x769 and 3840x2160. The save-state check at vblank
5,000 matched 12 of 20 captures exactly on reload, and all 20 were within three channel levels.
Dense sampling can still show transients immediately after a load.

### Visual issues still under review

With the original material arithmetic, the walk turn peaked at 0.130% of pixels differing by
more than eight channel levels over 32 consecutive pictures at 60 Hz. The area 10 turn exceeded
the 0.7% target on three pictures, peaking at 2.336% at vblank 4,844. Restoring the VU1 billboard
path reduced the peak over vblanks 4,838 to 4,847 to 0.103%. The native path moves the particles
with the camera between game frames.

Close-wall lighting still differs from paraLLEl-GS. With the geometry path isolated at 30 Hz,
area 70 reached 48.02% at vblank 5,161 and area 91 reached 27.09% at 5,021. Changing to linear
screen-space interpolation of vertex colours and fog introduced larger errors in other views.
Keep both reference paths available while investigating near-plane lighting, the remaining
feedback effects and the transition from saved DMA to a fresh frame.

### Area 22 ferryman

The covering below the eyes uses negative vertex alpha. A value of -7 is drawn as 249
because the original vertex format takes the low byte after truncating towards zero.
Convert negative alpha on the vertex before interpolation. Clamping the signed value
in the fragment shader makes the covering disappear and reveals geometry behind it.
Leave nonnegative fractional alpha intact. `STA_SCENE_MODEL_CHECK=1` includes signed
alpha and byte-boundary probes.

To reproduce the view from a new game without a saved boat position, set
`STA_NATIVE_MATERIALS=0` and run the following comparison with `STA_DISC` set.

```text
python tools/native_motion.py --cases boatman --frame-rate 30 --tile 32 --out out/ferry-check
```

The case boards at the initial dock and captures 32 consecutive frames during dialogue.
The tile check catches an error confined to the lower face even when most of the frame matches.
