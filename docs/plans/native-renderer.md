# The native renderer: drawing the game's frame as a PC game would

2026-12-11. A plan to take the PS2 out of Citadel's renderer: the frame built from the game's own draw calls, not
from VU1's output and the GS's packets, and drawn with the GPU's own maths. Written after a survey of what the scene
renderer still emulates and how Holyland went further (`docs/plans/` there: `renderer-scene-not-gs.md`,
`scene-renderer-design.md`).

## The answer, short

- **Today's scene renderer draws natively but reads the PS2.** The GPU rasterises, tests depth and blends, but the
  frame reaches it as the PS2 made it: the game builds VIF/GIF packets, VU1's programs run whole on the CPU (as C),
  their strips are diverted into meshes, everything else is parsed as GS packets, textures are decoded from a copy of
  the GS's 4 MB in its own swizzled layout, and the shaders redo the GS's integer arithmetic (bilinear, fog, blend
  truncation, dither, 16-bit colour).
- **One choke point makes the rest possible.** Every 3D draw in the game goes through `model.c` (`Mdl_DrawMeshes`,
  `Mdl_DrawMeshesB`, `Mdl_DrawMesh`, `Mdl_DrawBoneMesh`; called by the map, map objects,
  enemies, items, the player and the effects), and the vertices it sends VU1 lie unchanged in the loaded model file.
  So, as Holyland's `game/native_draw/` does, the game can hand the renderer a **draw record** (the model, the mesh,
  its batches, its bones, lights, fog and material) where it now builds packets; the vertices go to the GPU once per
  model, and VU1's maths run in the vertex shader. VU1 does not run for them at all.
- **Then the PS2 parts fall away one by one**: textures from the game's texture tables, decoded once with mip levels
  (no GS memory); materials from the game's draw flags (no GS registers); the effects, 2D and screen passes as records
  of their own; pictures between and mouse look from the records' own matrices (no pairing by vertex shape, no
  turning of screen points).
- **Seven slices**, each one playable and checked, the old path kept behind a switch until the last slice shows the
  native path draws every area at least as well. About the size of the scene renderer's own slices 1-5.

## What "native" means here

The rule the shadows set (2026-12-09, "performant and native style, not emulating PS2"): **keep what the game means,
drop how the PS2 computed it.**

| Kept (the game's look) | Dropped (the PS2's arithmetic) |
|---|---|
| The game's draw order, its passes and layers | VU1's programs, the VIF/GIF stream, GS registers as the source of state |
| Lighting, morphs, the water's ripple, light maps, as VU1's formulas (in float) | FTOI rounding, 12.4 positions, the 16-bit XY wrap |
| Fog by the game's constants, per vertex | The GS's fog rounding `(C-FOGCOL)*F+128 >> 8` |
| Triangles the PS2 does not draw because their fog carried into ADC: still left out (rule: fully fogged triangles of those batches are not drawn) | The carry itself as a bit trick |
| Blend modes as the game chooses them (additive, alpha, subtract) | (A-B)*C+D truncation, COLCLAMP emulation, dither, 16-bit colour precision |
| Alpha test thresholds | GS alpha-test fail modes as two passes (where a plain discard gives the same picture) |
| The game's textures and their CLUTs | GS memory, swizzle, spill/fill, feedback copies, texture decode on GPU |
| Texture filtering: bilinear | The GS's 4-bit-fraction bilinear; gains mipmaps and anisotropy |
| Clipping | VU1's clipper pieces, the \|w\| mirroring |

Developer reference stays: `--renderer gs` (paraLLEl-GS) and the present scene path (as `--draw ps2`, below) until
slice 7.

## How the game draws today (what each slice replaces)

| What | Game code | Reaches the renderer as | Slice |
|---|---|---|---|
| Map, map objects, enemies, items, player, held item | `model.c` → VU1 0x000 / 0x096 / 0x094 / 0x372 | meshes (strips diverted), clipper pieces as packets | 2 |
| Textures | `texture.c` (`Tex_Bind`, `Tex_Upload`, `Tex_SetTex0`), `texture_anim.c` | uploads into GS memory, every frame | 3 |
| Materials, depth test, blend | `Mdl_BindMaterial`, `Mdl_SetTestMode`, `GsPkt_SetReg` | GS register writes | 3 |
| Effects' meshes and billboards | `sfx_draw.c` → VU1 0x4E2 / 0x4EE | GS packets, turned as screen points | 4 |
| Shadow volumes | `ScreenFx_DrawModelOverlay` (screen_fx_draw.c) → VU1 0x678 | GS packets recognised by `scn_shadow` | 4 |
| HUD, text, menus, debug shapes | `ui_draw.c`, `font_draw.c`, `draw.c` → VU1 0x786 | GS packets | 5 |
| Glow, radial blur, colour filter, water warp, shift, flash | `glow*.c`, `screen_fx*.c` | GS packets, frame copies | 6 |

## The slices

### 1. Census (developers only)

Count, per game frame, what reaches the renderer and from where: records-to-be by caller (map, objects, enemies,
effects), VU1 batches by entry and mode, GIF primitives by caller, uploads, render-to-texture reads. A counter set in
the exit log and `STA_SCENE_CENSUS=FILE`, run over the 28 areas' starts and the walk. It fixes the order of the
slices and gives each slice its number to bring to zero ("GIF draws left in the world pass", "bytes read from GS
memory").

**Done 2026-12-12** (`port/include/port/draw_census.h`, `tools/draw_census.py`). The walk (from vblank 5500) and the
28 areas' starts (600 vblanks of play each), a game frame's mean:

| Count | Walk (most) | Areas (range) | What it says |
|---|---|---|---|
| Model meshes drawn (slice 2's records) | 126 (220) | 26-303 | a few hundred records a frame at most |
| VU1 mesh batches (0x094, 0x096, 0x372) | 383 (697) | 47-805 | all handed over as meshes: none as packets, no VU1 run interpreted |
| Billboard draws / 0x4EE runs | 7 / 2 | 4-76 / 0-134 | slice 4 |
| Shadow volume runs (0x678) | 2 (37) | 0-62 | slice 4; their sides are the "PATH1 other" qwords (up to 4,812) |
| 2D (0x786) runs / qwords | 31 / 113 | 13-191 / 14-1,714 | small; large where a message box or menu is up (22, 71, 90-92) |
| Texture uploads | 20 (30) | 3-39 | the same textures sent again every frame |
| Texture bytes | 750 KB (1.4 MB) | 0.2-1.4 MB | all of PATH2: slice 3 makes it zero after the first frame |
| PATH3 qwords | 30 | 30 | the swap's clears and set-up: fixed |

Areas 52 and 64 drew no models (the player dies there before vblank 5600: `sta_runs.py`). The order of the slices
stands: the models are nearly all of the frame.

### 2. Model draw records (the big one)

The game side (`patches/game/model.patch`): where `model.c` builds the bones', lights' and batches' packets, with the
native path on, it calls the port instead:

The sketch as first planned (what 2a wrote, and why it differs, is under 2a below):

```c
/* port/include/port/draw_record.h (to write first, as the design step) */
typedef struct PortModelKey { const void *file; uint32_t mesh; } PortModelKey; /* the loaded file and mesh: a GPU
                                                                                    buffer made once, freed by Mdl_Free */
typedef struct PortDrawRecord {
    PortModelKey model;
    uint32_t first_batch, batch_count;   /* the batches drawn (culled ones left out by the game, as now) */
    const float (*bones)[16];            /* this mesh's bone matrices, the game's frame (world space) */
    uint32_t bone_count;
    const float *morph_weights; uint32_t morph_count;
    PortLights lights;                   /* what Mdl_UploadLights sends, in the model's space */
    PortFog fog;                         /* the game's constants */
    PortMaterial material;               /* slice 2: the GS state at the call; slice 3: the game's own */
    uint32_t flags;                      /* PORT_DRAW_RIPPLE, PORT_DRAW_LIGHT_MAP, PORT_DRAW_NO_CLIP_TEST: VU1's mode
                                            word read once into named flags, not passed on as bits */
    uint32_t layer;                      /* draw_layers.h: world or the view's (arms, held item) */
    const void *identity;                /* the MdlInst: what pictures between pair by */
} PortDrawRecord;
void port_draw_model(const PortDrawRecord *record);
```

- **Vertices**: each model file's batches **converted once, when the file is loaded**, from the packed integers or
  floats VU1 unpacks into one plain vertex format (float position, normal, colour, texture coordinates, bone indices
  and weights, morph targets as a second stream), uploaded to a GPU buffer, kept by the file, freed with it. Today
  they are copied every frame; with the conversion the GPU never sees the PS2's packing either. (Owner, 2026-12-12:
  convert at load, not unpack in the shader. Costs a little more memory than the packed form; a few hundred meshes a
  frame make it small.)
- **Vertex shader** (`scn_model.vert`): an ordinary skinning and lighting shader over the plain vertices: VU1 0x000's
  set-up and 0x096 / 0x372 / 0x094's transform, morph, lighting, ripple and light map, in float, from `vu1_mesh.c`
  (already checked bit for bit against the interpreter, so it is the reference). The unpacking lives only in the load
  converter, in C. Clipping by the GPU. The fog-carry rule as a cull of the batch's fully fogged triangles.
- **Material in this slice**: still the GS state the GIF front end tracks at the call (`Mdl_BindMaterial` and
  `Mdl_SetTestMode` still emit their register writes), so slice 2 changes geometry only.
- **What goes**: for these draws, VU1's C programs, the strip diversion, `frame_piece` and `between_only`,
  `world_points`, pairing by vertex-shape hash (`scn_between.cpp`). Pictures between take each record's bones from
  this frame and the last by `identity`: exact pairing, bones interpolated. Instant mouse look turns the camera
  matrix, not the pictures' points.
- **Checked**: `STA_SCENE_RECORD_CHECK=1` runs VU1 beside the record and compares each vertex's place (within 1/16
  pixel), colour (±1) and S T Q, as `STA_SCENE_MESH_CHECK` does today; then `tools/motion_compare.py` against the PS2
  path, every area under 0.7% (today's bound), the rest looked at.
- **Switch**: `--draw native|ps2` (settings `draw`), native the default once the check passes.
- **Where VU1's inputs come from** (the record must carry each; found 2026-12-12 by the VIF unpack addresses the
  game writes): 0x00-0x13 the camera's matrices (`gs_packet.c`, the frame's set-up); 0x18 on the bones and 0x38 the
  morph weights (`Mdl_UploadMeshBones`, `Mdl_UploadBone`); 0x28 the mode word and 0x29 the default light (the same);
  0x2A-0x34 the lights (`Mdl_UploadLights`, from the `MdlFrame` or an `MdlLights`); 0x3C on the point lights
  (`Glow_UploadList`); 0x56 (`sfx_draw.c`), 0x59 (`light.c`: the fog), 0x5B-0x5E (`gs_packet.c`). The batches' vertices
  are the model file's (`Mdl_EmitBatches*`: `verts + vertex_offset * 16`, `vertex_qwc` qwords).
- **In steps**, each checked before the next:
  - 2a. The records made beside the packets (nothing drawn from them): `STA_SCENE_RECORD_CHECK=1` compares each
    record's bones, lights, fog, mode and vertices with VU1's memory at the batch's run. Proves the record holds
    everything. **Done 2026-12-12** (below).
  - 2b. The load converter (the file's packed batches to plain vertices) and the record's maths over them in C
    (float, plain: the reference for the shader), checked against VU1's output vertex by vertex; then the shader
    (`scn_model.vert`) from it, the converted vertices in GPU buffers.
  - 2c. The draws from the records; the game no longer sends those batches to VU1 (`--draw native`).
  - 2d. Pictures between and instant mouse look from the records (identity, bones, camera).

### 3. Textures and materials

- `Tex_Bind` / `Tex_SetTex0` / `TexAnim_*` hand the renderer a texture handle (the `Texture`'s table entry in the
  loaded file: its texels and CLUT), decoded once to RGBA8 **with mip levels**, kept by the file, in a bindless table.
  Animated and scrolling textures as a frame index or a texture offset, not drawn into memory.
- The material from the game's own flags (`MdlDrawFlags`, `MdlDrawMode`, `MdlMaterial`): blend (Vulkan blend
  factors), alpha test (discard at `alpha_test_refs`), depth test and write, fog on or off, PABE where the game uses
  it.
- The shaders' GS arithmetic goes for native draws: GPU bilinear with mipmaps (anisotropy becomes a cheap setting),
  float fog, no truncation, no dither, no 16-bit precision.
- **Depth**: D32F (more precise than the PS2's 16 bits). Ties: a mesh drawn twice (light-map pass, the second mesh at
  `no_depth_write`) has the same vertices and the same maths, so equal depth and GEQUAL keep "the later draw wins".
  Measured over the tour; where far-off surfaces now fight that the 16 bits made ties, D16 stays as the fallback.
- **Checked**: the census's "bytes read from GS memory" is zero in the world pass; motion_compare, now with an
  expected difference (filtering, fog) the owner judges once on F8 captures side by side.

### 4. Effects and shadow volumes

- `Sfx_DrawMesh` uses the slice 2 record. `Sfx_DrawBillboard` hands a list of quads (position, size, rotation, colour,
  texture handle) drawn instanced, facing the camera in the vertex shader: they move and turn in pictures between.
- `ScreenFx_DrawModelOverlay`'s shadow volumes (the model's kagg triangles and bones) as a record into `scn_shadow`'s counting (today it recognises 0x678's
  packets; the native shadows keep their look).

### 5. 2D

- `ui_draw.c`, `font_draw.c` and `draw.c` hand a 2D list: sprites and quads with texture handles, colours, blend, in
  the game's order, in the game's 640x448 space.
- Drawn at the window's resolution (crisp at any scale), laid out for widescreen by anchor (left, centre, right)
  instead of `gs_squeeze`'s rewrite of packets. Moved in pictures between by identity (what `gif_moves.h` does for
  Holyland, without guessing pairs).

### 6. Screen passes

The game's screen effects as passes over the native frame, folded into the final pass where they are a colour
operation (Holyland's layers): the colour filter and fade (a layer), the radial blur and glow (a small blur chain at
the frame's resolution, not a 256x128 copy), the water warp (the frame sampled through its grid), the screen flash.
The flicker filter and the scanout shift stay drawn as now behind `--ps2-scanout`. The PS2 shadow mask path
(`STA_SHADOWS=ps2`) goes with slice 7.

### 7. Retire the PS2 path

When the census reads zero GIF draws and zero GS-memory reads outside the menus' fallback over the whole tour, and the
owner has played it: remove from the scene renderer `scn_memory`, `scn_blocks`, spill, fill, `feedback_copy`,
`texture_decode`, the GS-exact shader paths, `gs_squeeze`, and VU1 from the default path. The GIF front end stays as a
counted fallback for anything the census missed, and VU1 plus paraLLEl-GS stay for `--renderer gs` and save-state
compatibility. Save states then hold no GS memory: the renderer rebuilds from the game's state.

### 2a's results (2026-12-12)

The interface is `port/include/port/draw_record.h`; the records are kept by `port/platform/draw_record.c` and checked
by `draw_record_check.c` (test: `tests/draw_record_test.c`). Each model's set-up packet carries a VIF MARK naming its
record (where the first tag had a NOP), so the VU1 runs after it are tied to it whatever order the layers send the
chain in. At each batch's run VU1's memory is read back in the record's terms and compared bit for bit.

Over the walk and the 28 areas' starts: **2,081,057 records and 6,486,855 batches, every one alike**; no mesh run
without a record, no record batch left unrun. One difference is explained, not counted: a glow's colour the game
writes after the frame is sent (below).

What the check taught, and how the record changed from the sketch above:

- **The camera and the fog are the chain's state, not the record's.** Frame_RenderGame sends
  `FrameMatrices.vu1_world_screen` at the head of layer 0 and `.world_screen` at the head of layer 3, and each
  creature's fog (`Fog_SetReg`) goes in its own layer, so what a model has is what comes before it in the chain's
  order, not what the game set last while building. Like VU1, they are taken from the chain: the tags that send them
  carry a MARK of their own (bit 15 set). 2c names records, cameras and fogs to the renderer in the chain the same way
  (Holyland's GS register write), and the renderer keeps the camera and fog as state, as it keeps the GS's.
- **What the game sends by reference is read when the frame is sent** (`port_draw_frame_sent`, from Gfx_SendPacket):
  the game builds the packets, then computes the frame's camera (`Camera_UpdateView`) and only then sends. The camera
  at the build is the frame before's. The same for the default fog and the point lights (Glow regs).
- **Point lights: the port's DMA timing, found on the way.** `Glow_SetParams` writes both of a glow's
  double-buffered registers in the next frame's update; the port's DMA controller runs a sent chain at the next
  kernel call, which comes after that update, so VU1 lights a flickering torch's frame with the next frame's colour
  (9,180 batches on the walk, up to 8,358 in an area). The record keeps the frame's, as a DMA started at the send
  (the PS2's) reads it, but for the race with the next frame's update. The check counts these apart after confirming VU1 has the game's memory as it is
  at the chain's run.
- **Lights are read where they are as the packets are built**: `mdl_cur_lights` is where the frame's lights will be
  after the pool compacts (`dma_offset`), not where they are yet.
- **A batch's vertices are keyed by file and offset**, not pointer: `Pool_Compact` moves files between the build and
  the send. The check finds each batch's block among what the DMA controller sent; 2b converts it.
- **PRIM is the GIF tag table's rule** (`TexAnim_InitTables`): blending wins over antialiasing, and antialiasing
  blends.
- **Mode word as named fields**: `ripple`, `position_wave`, `screen_st`, `morph_count`, `morph_mode` (40.z, which of
  VU1's morph routines: 2b names it), `PORT_DRAW_CLIP_TEST`; up to 12 point lights (the game's most, not 8).
- `PortDrawRecord.layer` is not filled yet (2c). The file key (`mdl_record_file`) is set by the four `Mdl_Draw*`
  functions; 2b checks it holds for every caller before keying GPU buffers by it.

## What each slice saves (to measure, not promised)

- Slice 2: VU1's C on the game thread (0.9 ms a picture), the per-frame vertex copies, the GIF parsing of every
  strip; pictures between paired exactly (today's vertex-shape pairing is the source of most between-picture faults
  fixed this month).
- Slice 3: the renderer thread's upload copy into GS memory (about 10% of it) and CPU texture decode; the GS bilinear
  (4 fetches) becomes one sample.
- Slices 5-6: the frame copies for the screen passes, and the HUD's blur at 2x/3x.

## The owner's decisions (2026-12-12: the recommendations taken)

1. **Filtering**: the GPU's bilinear with mipmaps (anisotropy as a setting), not the GS's bilinear.
2. **Depth**: D32F; D16 only if the tour shows surfaces fighting.
3. **The 2D** drawn at the window's resolution.
4. **Fogged-out triangles** (the ADC carry): still left out.

## Risks and what is not known

- `model.c` writes GS state directly in places (`GsPkt_SetReg`) that other code may rely on; slice 2 keeps those
  writes, slice 3 must find every reader (the census lists them).
- Game code that reads back what it drew (the glow's copy, the water warp's frame copy, the shadow mask) needs its
  native pass before the PS2 path can go; the census finds any others.
- Fullscreen DATE and other uncommon GS features used outside the world: drawn by the fallback until counted.
- `model.c` is decompiled code: the patch adds a branch at each emit site, does not restructure it.
- The menus (24/32-bit Z, their own passes) are left on the fallback longest; they are cheap.
