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
    (`scn_model.vert`) from it, the converted vertices in GPU buffers. **Done 2026-12-12** (below), but for the GPU
    buffers, which go with 2c's draws.
  - 2c. The draws from the records; the game no longer sends those batches to VU1 (`--draw native`). **Done
    2026-12-12** (below); `--draw ps2` stays the default until the owner has looked at the differences.
  - 2d. Pictures between and instant mouse look from the records (identity, bones, camera). **Done 2026-12-13**
    (below).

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
- **In steps** (2026-12-13), each checked before the next:
  - 3a. The textures from the game's files: each textured batch names the texture `Mdl_BindMaterial` bound (its
    TTIX entry), decoded once from the file into RGBA8 and kept by its bytes; the model batches sample it, not GS
    memory, with the GS's filtering still. Pictures byte for byte as before. **Done 2026-12-13** (below).
  - 3b. Filtering: the GPU's own filter for the model batches' textures, the GS's 4-bit bilinear gone; mip levels
    with anisotropic filtering as the setting has it. **Done 2026-12-13** (below).
  - 3c. The materials from the game's flags (`MdlDrawFlags`, `MdlMaterial`): blend, alpha test, depth test and
    write, fog; the GS's arithmetic goes for the model batches (truncation, dither, 16-bit). **Done 2026-12-13**
    (below).
  - 3d. Depth: D32F. **Tried 2026-12-13, kept D16** (below): the game's surfaces rely on equal depths.
  - 3e. The light map's texture and pass from the record, not GS memory and context 2's registers. **Done
    2026-12-14** (below).
  - 3f. The animated textures (`TexAnim`'s) drawn by the renderer into a texture of its own, not into VRAM. **Done
    2026-12-14** (below): no model batch reads GS memory now.
  - The effects' textures (`Sfx_*`, the glows, particles) move with slice 4, which draws the effects themselves.

### 3e-3f: the textures still read from GS memory (planned 2026-12-14)

After 3c, two kinds of model texture still come from GS memory, so those batches keep the GS path's filter and
arithmetic. They are 0.3-4% of the textured batches in areas 12, 61, 70, 71, 90, 91 and 92 (3a's count), none
elsewhere. Slice 7 can't remove the PS2 path until both have moved. The effects' textures are a third kind and go
with slice 4.

**3e. Light maps** (`LightTex_Bind`, `fx.c`; the 0x094 batches' second pass):

- What the game does: for a material whose light texture is named `TXFN####`, `LightTex_Bind` hashes the lights and
  colour into a key and looks the key up in this frame's cache (up to 64 a frame). When it's missing, it builds a
  16x16 PSMCT32 texture on the CPU (`LightTex_Build`: the lights' directions and colours over a sphere of normals)
  and sends it to one fixed place in VRAM (`light_tex_vram`). Every bind sends it there again.
- Native: the batch's record carries the texture by its key and a pointer to its 256 texels (already plain RGBA,
  no decode). The renderer copies them into a small image the first time it meets a key, keeps the image by its
  bytes as 3a keeps the file textures, and drops it after 600 unused frames. The light-mapped pass samples that
  image. Its blend and tests come from the record too (what `Mdl_BindMaterial` sets for context 2), so this pass
  also leaves the registers and the GS arithmetic, as 3c did for the lit pass.
- Checked: `STA_SCENE_TEXTURE_CHECK` extended to the light map's pass (GS memory at the draw against the record's
  texels), `STA_SCENE_MATERIAL_CHECK` to context 2's registers, then pictures of areas 12, 61, 70 and 91 against
  3c. Expect the 3c difference only: a level or two brighter.

**3f. Animated textures** (`TexAnim_*`, `texture_anim.c`):

- What the game does: up to 4 animations live at once, each with up to 8 layers. Each frame `TexAnim_DrawAll`
  takes a VRAM texture (`Tex_Resident`) and draws every layer into it as sprites (`TexAnim_DrawFrame`). Each layer
  has its own file texture, colour, GS blend (ALPHA and PABE; layer 0 replaces, the rest blend), a scroll that
  `TexAnim_Update` moves each tick (`TexAnim_SetScroll` lets map scripts change it), and an optional wave: a 4x4
  grid of sprites whose texture coordinates swing by sin². Models then bind the result as a `TEX_KIND_RESIDENT`
  texture (`Mdl_BindMaterial` clears `mat->texture` for it, so 3a's record can't name it).
- Native: `TexAnim_DrawAll` hands the port a list per animation instead of sprite packets: its size, and each
  layer's file texture (decoded by 3a's path), colour, blend, and the sprite rectangles with their texture
  coordinates as the game worked them out (wave included). The game keeps all the maths, so scripts and timing
  behave as before. The renderer draws the layers into a texture of its own at the start of the frame, before any
  model samples it: a small pass, one per animation, with the layers' blends as Vulkan blend factors. Then it makes
  that texture's mip levels (`scn_levels.comp`). A batch that binds the animation names it by its id (a new kind of
  texture in `PortDrawBatch.texture`), not by a VRAM address.
- Pictures between: the animation is drawn once per game frame, as on the PS2. Moving the scroll in pictures between
  would mean drawing it again at each between picture. Not planned unless the owner sees a stutter.
- Checked: a new check, `STA_SCENE_TEXANIM_CHECK`, compares the renderer's drawn texture with the GS's VRAM copy
  after `TexAnim_DrawAll` (within a few levels: the GS rounds its blend). Then pictures of areas 12, 61, 70, 71, 90,
  91 and 92 against 3e.

After 3f, no model batch reads GS memory. The census's "bytes read from GS memory" in the world pass then counts only
the effects, which slice 4 moves.

### 4. Effects and shadow volumes

- `Sfx_DrawMesh` uses the slice 2 record. `Sfx_DrawBillboard` hands a list of quads (position, size, rotation, colour,
  texture handle) drawn instanced, facing the camera in the vertex shader: they move and turn in pictures between.
- `ScreenFx_DrawModelOverlay`'s shadow volumes (the model's kagg triangles and bones) as a record into `scn_shadow`'s counting (today it recognises 0x678's
  packets; the native shadows keep their look).

### 4a-4d: the steps (planned 2026-12-14)

What is left of the world pass that VU1 or GS memory makes, after slice 3: the effects' meshes are already records
(`Sfx_DrawMesh` draws through `Mdl_DrawMeshesB`: slice 2's records, slice 3's textures). Left are the billboards
(`Sfx_DrawBillboard`: VU1 0x4EE, one run a particle, its texture bound by `Tex_Bind` into VRAM) and the shadow
volumes (`ScreenFx_DrawModelOverlay`: VU1 0x678, its sides found among the GS packets by `ShadowWatch`).

- **4a. Billboard records, checked against VU1** (as 2a and 2b were). `Sfx_DrawBillboard` hands the port its draw
  (the emitter's texture by 3a's `Mdl_RecordTexture` or 3f's animation slot, its pixels from `FxDraw`'s ALPHA, PABE
  and depth bits, the raise) and each particle by reference (`FxPrim`'s three qwords, read when the frame is sent, as
  the DMA reads them). Its MARK is a kind of chain state, before the particles' VU1 runs. The maths in plain C
  (`billboard_maths.h`: the particle through the chain's camera, its corners turned on the screen, its S T), checked
  at each 0x4EE run: VU1's input against the record bit for bit, its kicked corners against the maths
  (`STA_SCENE_RECORD_CHECK=1`). **Done 2026-12-14** (below).
- **4b. Billboards drawn from the records** (`--draw native`): the game sends VU1 no particle; the MARK hands the
  renderer the draw, its particles and its texture (decoded from the file, or an animation's). The renderer places
  each particle in a vertex shader (`scn_billboard.vert`, 4a's maths), two triangles a particle, drawn by the record's
  pixels in float (3c's `DRAW_FLOAT`), the texture by the GPU's filter. Placed through the chain's camera kept as a
  record's place, so pictures between move them with the camera and instant mouse look turns them as the models
  (the particles' own moves between game frames are not paired: they stay where the game frame has them in the
  world). Checked: pictures against 3f (the effects' areas: 12, 61, 70, 91 and the walk), expecting the float
  difference only. **Done 2026-12-14** (below).
- **4c. Shadow volume records, checked against VU1**: `ScreenFx_DrawModelOverlay` hands the port the overlay (the
  mesh's kagg triangles in the file, its bones as `Mdl_UploadMeshBones` sent them, the light's direction and the
  near and far `ScreenFx_DrawSprite` sends). The maths in C (`shadow_maths.h`: each triangle facing away from the
  light, its corners and their extrusions clipped and placed, which way each side faces), checked against VU1 0x678's
  kicked sides.
  **Done 2026-12-14** (below).
- **4d. Shadows from the records**: the volumes placed by 4c's maths at the frame's own size (not the 256x256 copy's)
  handed to `scn_shadow`'s counting where the game's stretch was; the game sends neither the depth copy, the volumes'
  packets nor the stretch with `--draw native`. Its pictures between and mouse look as today's (the volumes'
  vertices moved and turned). Checked: the shadow's darkened pixels against 4b's over the shadowed areas' starts.
  **Done 2026-12-14** (below).

After 4d the world pass's draws are all records but for the GS packets the screen passes and the 2D send (slices 5
and 6).

### 5. 2D

- `ui_draw.c`, `font_draw.c` and `draw.c` hand a 2D list: sprites and quads with texture handles, colours, blend, in
  the game's order, in the game's 640x448 space.
- Drawn at the window's resolution (crisp at any scale), laid out for widescreen by anchor (left, centre, right)
  instead of `gs_squeeze`'s rewrite of packets. Moved in pictures between by identity (what `gif_moves.h` does for
  Holyland, without guessing pairs).

### 5a-5c: the steps (planned 2026-12-14)

What the game does: three functions build every packet VU1's 0x786 kicks as it is (the census's 2D runs), on the EE,
in the GS's own coordinates; VU1 does no maths for them:

- `Draw_Prim` (`draw.c`, through `Draw_Rect` and `Draw_Sprite`): one triangle a packet, half a rectangle. The fades
  and fills (`gs_packet.c`), the HUD's splatter, the screen effects' sprites (`screen_fx.c`), TexAnim's layers.
- `Ui_FlushSprites` (`ui_draw.c`): up to 16 quads of one texture as a strip (`Ui_DrawSprite`,
  `Ui_DrawSpriteRotated`): the menus, the HUD, the text.
- `Font_DrawDebugText` (`font_draw.c`): the developer's text, up to 32 sprites a packet, context 2, its own font in
  VRAM.

Their pixels are the GS registers the callers (about 30 files) write themselves with `GsPkt_SetReg` (ALPHA_1, TEST_1,
SCISSOR_1, XYOFFSET_1 ...), not a table of the game's; their texture is the one `Tex_Bind` bound (a file's) or a TEX0
a caller wrote (a picture the GS drew: the dimmed world behind the menus, the screen effects; slice 6).

- **5a. 2D records beside their packets, checked.** Each of the three hands the port the packet it builds as a 2D
  record (`port_draw_flat`: PRIM, each vertex in the GS's pixels with XYOFFSET not taken off, its Z, colour, UV in
  texels and whether it draws; the texture `Tex_Bind` bound last, as a record names it), its MARK (chain state) in
  the packet's free VIF slot. The check (`STA_SCENE_RECORD_CHECK=1`): at each 0x786 run the GIF packet VU1 kicks is
  read back into vertices and compared with the record, bit for bit; every run has its record, every record runs.
  **Done 2026-12-14** (below).
- **5b. 2D drawn from the records** (`--draw native`): the game sends VU1 no 2D packet; at the MARK the renderer is
  handed the record (`PortGsRenderer::flat`). Its texture decoded from the file (3a) when the TEX0 there is the bound
  texture's; else the GS's (a picture the GS drew, the debug font: counted). Drawn by the GS's registers where it is
  (the callers' own state, as 4d's stretch is), its colour's maths in float (3c's `DRAW_FLOAT`), at the renderer's
  scale. The widescreen's squeeze moves the record's vertices by the packets' rules (`gs_squeeze.c`: a run at a
  time, the edges, the HUD's marks), not by rewriting packets. Checked: pictures against `--draw ps2` (the menus,
  the HUD, the title, an area's start, at 4:3 and 16:9), the texture check over the 2D's file textures. **Done
  2026-12-14** (below).
- **5c. Pictures between** for the 2D, by identity (the plan's "moved by identity"): only if a 2D piece is seen to
  move between game frames (today the pictures between draw the 2D as the frame has it). Measured first, after 5b.
  **Measured 2026-12-14: not needed** (below): in play the 2D does not move between game frames.

Not as the plan had it: the 2D's pixels come from the GS's registers where the record is drawn, not from the record
(the callers write them themselves, 30 files of `GsPkt_SetReg`; moving each into records would change no picture).
The layout by anchor is the squeeze's (the HUD's marks already place each piece by its side).

### 6. Screen passes

The game's screen effects as passes over the native frame, folded into the final pass where they are a colour
operation (Holyland's layers): the colour filter and fade (a layer), the radial blur and glow (a small blur chain at
the frame's resolution, not a 256x128 copy), the water warp (the frame sampled through its grid), the screen flash.
The flicker filter and the scanout shift stay drawn as now behind `--ps2-scanout`.

**The glow must survive, made natively, not emulated.** It is the look players notice first when it is missing:
PCSX2's hardware renderers lose it (a follower's captures, 2026-12-12: a sunlit canyon and a misty waterfall are
bright and soft in PCSX2's software renderer, dark and hard in its Vulkan one). What the game does
(`ScreenFx_DrawRadialBlur`, on in every area: `game_main.c` enables `blur[0]`; `point_light.c` sets each frame's
strength, tint, radius and angle from the area's lights through `ScreenFx_SetRadialBlur`):

1. the picture shown last (the other buffer of the pair) shrunk with bilinear filtering into a 256x256 buffer;
2. softened (a copy of itself at a small offset, half strength), dithered, and the area's tint added (r, g, b);
3. laid over the new frame as `copies` copies (2) offset by `radius` around the circle in `angle_step` steps, each
   fainter by `falloff`, at the area's `alpha`.

PCSX2's hardware renderer fails because steps 1-3 reach the picture through GS memory: a frame buffer read back as a
texture at its address, drawn into a buffer that is then itself a texture. The native pass takes none of that path:

- The game hands the pass its parameters (the `ScreenFxBlur` the call has: alpha, tint, radius, angle and step,
  copies, falloff, soften, dither), as a screen pass in the native list, in place of its GS packets (the patch
  branches at `ScreenFx_DrawRadialBlur`, as slice 2 did at the batch emitters). No GS packets parsed, no GS memory.
- Its source is the renderer's own image of the last picture shown (kept, as the pictures between already keep the
  frame), its buffers GPU images; the shrink, soften and copies are draws or a compute pass over them in float.
- At 2x/3x the shrink keeps the game's 256x256 at 1x's scale times the resolution, so the glow's size and softness
  stay the PS2's at any resolution; the 8-bit dither goes (decision 1's spirit: no GS arithmetic).
- Pictures between: the glow is redrawn from the moved picture with the same parameters, not carried over.
- **Checked** against `--draw ps2` (paraLLEl-GS does what the software renderer does, so it has the glow) over the
  areas' starts: the glow's strength measured in each (its share of the picture), and the two captured scenes found
  and added to the comparison set once a save reaches them. The census reads zero GS-memory reads for it.

The enemies' overlay (`ScreenFx_BeginOffscreen` .. `EndOffscreen`: the depth buffer copied as a texture into a
256x256 buffer, the enemies drawn into it, blurred, laid over) is the same kind of read-back; it is already native
in the scene renderer's shadows (`scn_shadow`) and goes with slice 4's record, not through GS memory. The PS2 shadow mask path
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

### 2b's results (2026-12-12)

The interfaces are `port/include/port/model_vertices.h` (the converter: a batch's block to plain vertices, kept),
`port/include/port/model_maths.h` (a record's set-up, made once a record, and each vertex placed, lit and fogged as
VU1's pass would) and `port/include/port/model_samples.h` (made-up draws in every mode, for the checks), in the
library `sta_model_maths`. The shader's maths are `port/gs/scene/shaders/scn_model.glsl`, line for line with
`model_maths.c`; `scn_model.vert` draws a batch's strip from them as a triangle list (not used yet: 2c).

Checked three ways:

- **Against the game**: `STA_SCENE_RECORD_CHECK=1` now also hands each strip VU1 is about to kick to the check, which
  places the batch's converted vertices by the maths and compares them vertex by vertex: the place to a sixteenth of a
  pixel, S/Q, T/Q and Q, the colours within VU1's truncation, F, which triangles are drawn. Over the walk and the 28
  areas' starts: **3,881,292 strips, 103,366,243 vertices, none unlike VU1's**; 126,790 vertices at w 0 (an area's
  first frames, before it has a camera) not compared; every block converted. Under ASan and UBSan, the walk's 20.4
  million vertices alike too.
- **Against VU1's programs, in the modes the game was not seen to use** (`tests/model_maths_test.c`, `ctest -R
  model_maths`): 20,000 made-up batches sent through VIF1 to VU1's C programs, 383,338 vertices: morphs (1 to 7
  targets, 1 to 3 qwords), S T from the screen (flat and waved), the ripple, the positions' wave, files in floats,
  one to four bones, with and without the clip test. None unlike.
- **The shader against the C** (`STA_SCENE_MODEL_CHECK=1`, at the scene renderer's start): the same 383,338 vertices on
  the GPU. On the RX 9070 XT (RADV) none unlike, 2 with the fog on a unit's edge (the GPU's float and the host's on
  either side of a unit of the fixed-point fog). A change of 0.1% in one term of the shader makes 35,178 unlike.

What it taught, and where it differs from the plan:

- **The fog is kept as the PS2's bits, not as a float.** The game's fog constants run far past F's 8 bits: an area's
  "most" is 300,000 to 500,000, the whole batch at it. The GS takes F from bits 3-10 of VU1's fixed-point fog
  (FTOI12) and the carry into bit 14 sets the vertex's ADC, so those bits, not the fog's size, decide whether a
  triangle is drawn and how a light-mapped one fades. "f at 4 or more is fogged out" was wrong in a quarter of the
  areas. The maths keep the bits (the fog in 1/4096ths, truncated, its low 16), so the picture stays the PS2's and
  decision 4 holds. Slice 3's float fog will need the game's constants turned to a range first.
- **Vertices are kept by a hash of their block's bytes, not by file and offset.** The pools free blocks and use them
  again in several places (`Mdl_Free`, `Pool_Compact`, an area's pools reset) and models share files: kept by
  content, a block can never be drawn with another file's vertices, and the `mdl_record_file` key needs no proof.
  The cost is hashing a batch's block (about 1 KB) at each draw. A conversion unused for 600 frames is dropped.
- **VU1's ways the maths keep**: the waves' phase in VU1's steps of 1/32768 (FTOI15 before the sine); without the
  clip test (0x17C) the kick bit is masked with what its matrix loads left (0x64), so every triangle is drawn.
- **A VU1 way the maths do not keep**: with morphs, 0x0B3 reads the mode word from vf31, where the morphs left their
  last blended qword, so a morphing batch gets a ripple, screen S T or a wave by accident of its last vertex's bits.
  The maths take the record's effects. The game was not seen to draw a morph; the record check would show one unlike.
- A batch's block ends before TOP + 0x82, where VU1 writes the strip while it still reads the targets (the samples
  keep to it as the game's files must).
- Point lights the game writes after the send (2a's 9,180 batches): the vertex check places those with the lights
  VU1 had, so the rest of the maths is still compared; the record keeps the frame's.

Left for 2c: the converted vertices and the records' set-ups in GPU buffers (kept by the hash, uploaded once), and
`scn_model.vert` in a pipeline.

### 2c's results (2026-12-12)

`--draw native` (settings `"draw": "native"`): the game's `Mdl_EmitBatches*` send, in place of each batch's packets,
one tag whose VIF MARK names the batch (`0xC000 | its number in its record`; a record's MARK has bit 15 clear, the
chain state's are `0x8000 | serial`). VIF1 hands each MARK to `port/platform/draw_native.c` as it meets it in the
chain, so a batch is drawn exactly where VU1 would have kicked it among the GS packets around it. There the batch's
vertices are converted (once: kept by content, `model_vertices.h`) and handed to the renderer the first time, the
record's set-up made at its first batch from the chain's camera and fog, and the batch handed over with its pass,
material and PRIM; a light map's batch (0x094) as two, the lit pass and the light-mapped one (PRIM 0x25C). The set-up
packet and VU1 0x000 still run (other programs read what it leaves); no batch's program does.

The renderer keeps the converted vertices in one 32 MB GPU buffer (`scn_model_store.h`: first fit in 64-byte units, a
place freed 16 vblanks after its conversion is dropped, so no picture in flight reads it again). A batch becomes a
`ModelDraw` (its set-up, place, pass, material) drawn by `scn_model.vert` from the record's maths, with its record's
four bones as a mesh's matrices: pictures between move them and instant mouse look turns them as they do a mesh's.
The GS state (blend, tests, texture) is still what the GIF front end holds at the MARK (slice 3 replaces it).

What it taught:

- **A colour below 0 wraps, it is not 0.** VU1 hands RGBAQ to the GS as FTOI0's whole number, and the GS takes its
  low 8 bits. A beam in the passage before area 2 has its alpha fall to -61 along its far edge: the GS draws it at
  195 and the alpha test (greater than 0) passes; held at 0 it was cut off along a ragged line. The shader takes the
  low 8 bits too (`gs_colour`).
- **The triangle a vertex does not kick is clipped away, not culled**: every corner's clip distance below 0. The cull
  distance needs a device feature the renderer did not ask for (the validation layer's one error).
- **Clipping is the GPU's** (as planned): VU1's clipper cuts by |w|, and where a triangle reaches far behind the eye
  that puts the cut almost at the vertex behind it. In area 70's start the player stands in a wall's corner; the wall
  fades to alpha 0 along its top, and its triangles reach to w -406. The GPU cuts them at the near plane, so the
  fade shows the green rock behind; the PS2 drew a huge brown triangle across the screen instead. That is the one
  large difference: area 70 is 12% off (40% at worst) from the PS2 path in its game frames. The owner judges it.
- Elsewhere the differences are a few levels on near surfaces that cross the edge of the view, where the PS2's
  pieces interpolate colour from their own corners.

Checked:

- The PS2 path's game frames (`--frame-rate 30`, where its clipped triangles are VU1's own pieces, so its pictures
  are paraLLEl-GS's: 0.00% apart in area 70 under `--compare-renderers`) against `--draw native` at the same
  vblanks, pixels off by more than 8: the walk 0.023% on average (0.199% at worst), every area's start under 0.33%
  but area 91 (0.405% average, one picture 5.5%) and area 70 (above); the two pause menus 0.007% and 0%. (Many area
  starts are near black on both paths; at a threshold of 2 the brighter ones stay under 1.6% on average but area 91,
  5.9%: the near-edge colours.)
- At 60 a second against the PS2 path's pictures between: the same but for those pictures' own way of drawing a
  clipped triangle (the PS2 path's are brighter than its frames there; native's stay as its frames). 2d is where
  pictures between are taken from the records.
- Counts over the walk (8,000 vblanks): 184,017 records and 884,016 batches drawn from them, 890 conversions handed
  over (1.5 MB in the store at most), none without a record, none unconvertible, none lost for room. The headless
  walk took 11.7 s against the PS2 path's 14.5 s.
- `STA_SCENE_RECORD_CHECK` with the new MARKs: the walk's 312,180 records, 1,160,068 batches and 31,377,890 vertices
  alike VU1's. `STA_SCENE_MODEL_CHECK`: the GPU's maths alike the C's (bindings moved: set-ups 1, vertices 2,
  targets 3).
- Tests: `draw_native` (the MARKs' handling: the set-up once from the chain's camera and fog, each pass, the light
  map as two, a lost batch, conversions dropped) and `scn_model_store` (places, holding, joining, refusing).
- ASan and UBSan over the walk with `--draw native` (one fault found and fixed: a copy of no morph targets from a null
  pointer). The validation layer: no errors.

### 2d's results (2026-12-13)

With `--draw native` the pictures between find each model record again by what the game drew, not by its vertices'
shape, and move its bones, not its finished matrices (`records_between` in `port/gs/scene/scn_between.h`; tested in
`tests/scn_core_test.cpp`):

- **The interface**: `PortGsRenderer::model` takes a `PortGsModelPlace` beside the set-up: the record's identity and
  mesh, its bones (to the world), the chain's camera (0 and 1) and the frame's view. The scene keeps a
  `RecordPlace` for each record that drew and a `SceneCamera` for each camera they are seen through.
- **Identity that holds from frame to frame**: the record's `MdlInst` moves when its pool compacts, which happens
  between the build and the send. `Pool_Compact` now calls `port_draw_moved` for each block it moves
  (`patches/game/core.patch`), and the records not yet sent move with it, so a record's identity is where the next
  frame's records will find it. Of several draws of one instance and mesh in a frame, the n-th pairs with the n-th.
- **The maths**: a record's camera goes t of the way element by element (the view's turn is already taken out,
  so two frames' cameras differ by the eye's move); its bones go t of the way by their own turn (slerp, Holyland's
  `part_moves` split into rotation and stretch) and move. Fixed to the view (the arms and the held item), the bones
  as the eye sees them (view times bone) go t of the way, through the frame's projection (camera times the view's
  inverse: checked in the walk, the projection found from one frame's camera and the next's agree to 1.5e-6 of its
  largest element). A record not found, or a cut, moves with its camera alone (before, it stood where the frame had it). Each is the frame's matrices plus a change worked in doubles, so at t 1 it is the frame's to the bit.
- **Instant mouse look** was already turning the records' matrices through their projection, which is the camera
  turned (`turn_ahead`); with records there are no screen points for models left to turn. Unchanged.

Checked:

- The walk (8,000 vblanks, 60 a second): 3,626 pictures between, as before; records moved 366,816, cut 180, not in
  the frame before 392 (counted by record). The shape pairing it replaces counted by batch: 1,735,074 moved, 34,392
  cut, 4,274 unpaired.
- `tools/between_check.py` over the walk and the areas, old pairing against new (both `--draw native`): the same
  rates in every case (median 1.415 on average for both); the sampled pictures alike to 0.00002 of a level.
- Every second vblank from 5600 to 7598 of the walk, old against new: 0.0035% of pixels more than 8 apart on
  average, 0.12% at most, all on the held weapon as it swings (now turned part of the way, not blended).
- Tests: `scn_core` (bone t of the way: turn, stretch, jumps refused; records paired n-th with n-th, a newcomer moved
  with the eye, the arm fixed to the view, t 1 to the bit, a camera that jumped), `draw_record` (identities moved
  with the pool's blocks), `draw_native` (the place handed over). All 62 tests pass.
- ASan and UBSan over the walk with `--draw native`: no reports.

### 3a's results (2026-12-13)

With `--draw native` a textured model batch samples its texture decoded from the game's file, not GS memory:

- **The game side** (`patches/game/model.patch`): `Mdl_BindMaterial` notes the texture it bound when it is a
  file's (`TEX_KIND_FILE`), and each batch's record carries it (`PortDrawBatch.texture`, `draw_record.h`): its TTIX
  table where the DMA controller reads it when the frame is sent (`file->dest + offset`, as the vertices'), each
  level's and the palette's chain, the formats they are sent in, TEX0 and TEX1.
- **The decode** (`port/include/port/model_textures.h`, `port/platform/model_textures.c`): each chain is what
  `Tex_Upload` sends the GS (a RET tag, a qword of VIF codes ending in DIRECT, an A+D packet with TRXPOS and TRXREG, an
  IMAGE packet). Every texture the models draw is sent in its own format, so the texels are read in the transfer's
  order straight into RGBA8, with no GS memory or layout: PSMT8 and PSMT4 with PSMCT32 palettes (CSM1: an 8-bit
  palette's entries 8-15 and 16-23 swapped in each 32), and PSMCT32. Found over the walk and the 28 areas: 8-bit
  and 4-bit with and without TCC, four 32-bit textures, four with a second level; no 16- or 24-bit texture, no CSA.
- **Kept by its bytes**, as the vertices are: a texture is hashed the first time it is met in a frame and found by
  its place after that (the walk: 21,490 hashes, 1.3 GB over 4,000 frames, about 320 KB a frame, less than the
  750 KB `Tex_Upload` sends the GS each frame); a decode unused for 600 frames is dropped. The texels are not kept
  on the game's side: the renderer takes a copy when one is decoded (`PortGsRenderer::model_texture`, a new image in
  its texture store) and the batch names it (`PortGsModelBatch.texture`). The light map's pass keeps the GS's
  (context 2, `LightTex_Bind`'s), and so do textures drawn into VRAM (`TexAnim`'s): 0.3-4% of the textured batches
  in areas 12, 61, 70, 71, 90, 91 and 92, none elsewhere.
- **Sampled as before**: the same size, the GS's filtering and wrapping from TEX1 and CLAMP at the MARK, so the
  pictures do not change; 3b changes the filtering.

Checked:

- `STA_SCENE_TEXTURE_CHECK=1` decodes GS memory with TEX0 where each model batch draws (once a vblank for each
  texture and TEX0) and compares texel by texel: over the walk and the 28 areas' starts, 332,833 comparisons alike,
  none unlike; 831 not compared (their sizes alike), where the CPU's copy of GS memory was not the newest (textures
  placed in VRAM a drawn surface had covered: areas 64, 71, 91 and a few elsewhere).
- Pictures (`--dump-frames`) of the walk (every 37th vblank from 5000) and areas 12, 61, 70 and 91 (every 13th of
  their first 550), before against after: byte for byte, all 238.
- Tests: `model_textures` (8-bit with the CSM1 swap, 4-bit, 32-bit with two levels, a short transfer, the chains and
  formats not decoded, kept and found again by place and by bytes, a changed byte, dropped), `draw_native` (a
  textured batch's texture handed over once and named by its passes but the light map's; dropped told).

### 3b's results (2026-12-13)

A model batch's bilinear texture from its file (3a) is read by the GPU's filter (`Draw::gpu_filter`), never the
GS's arithmetic (`gs_bilinear_fetch4`, 4 fetches with a 4-bit fraction):

- **Anisotropic filtering on** (2 to 16 taps; 16 is what players are given, `docs/PLAYER_MENU.md`): from the
  texture's levels, anisotropic, as every bilinear 3D texture already was (`DRAW_GRAZING`). Unchanged: the walk and
  areas 12, 61, 70, 91 at `--anisotropy 16`, byte for byte as 3a.
- **Off** (the PS2's look, the option's meaning, `docs/ANTI_ALIASING.md`): the GPU's bilinear at the first level.
  Trilinear without anisotropy was tried first, as decision 1 reads: at 1x it blurred every wall seen at an angle
  far past the PS2's picture (a pillar along the walk's corridor lost its grain), so off stays one level. Against 3a:
  within 8 levels everywhere but 0.08% of one picture in area 70, the GS's and the GPU's fractions apart.
- **The levels** are made on the GPU from the first (`scn_levels.comp`) for every model texture, kept with it (a
  texture is kept long now, so turning anisotropy on finds them ready). The four textures whose files hold a second
  level (TEX1 MXL 1) are not read at it: the GS path never did either (its decode is TBP's level).

### 3c's results (2026-12-13)

Each batch's record says how its pixels are drawn (`PortDrawPixels`, `draw_record.h`), as the game chose it, and
the renderer draws the model batches by that, not by TEST, ALPHA, PABE and TEX0:

- **Where the game chooses** (`patches/game/model.patch`): `Mdl_SetTestMode` from the model's `MdlDrawMode` (depth
  test or not; depth write or not; the alpha test's reference from `alpha_test_refs`, where the depth is written:
  the GS's "no depth write" is an alpha test that never passes and writes the frame alone, so every colour is
  drawn); `Mdl_BindMaterial`'s blend (a translucent or antialiased batch blends by its alpha, any other by its
  `MdlMaterial`'s A B C D and FIX) and PABE (as model.c last wrote it); the bound texture's TFX and TCC.
- **What occurs** (the walk and the 28 areas): the depth always tested (greater or equal); written, with the alpha
  test at 0 or 0x40, or not, with no alpha test and an additive blend (the glows); alpha blending or none; PABE
  never; the texture always modulated, its alpha used or not; the frame always 32-bit.
- **Checked first** (`STA_SCENE_MATERIAL_CHECK=1`, the record against the registers where each batch draws): over the
  walk and the 28 areas' starts, 5,824,025 model batches alike, none unlike.
- **Drawn by it**: the builder takes the depth test, write (with ZBUF's ZMSK, the frame's), alpha test, blend and
  texture function from the record for a model batch; the frame and depth buffers, the scissor, FBA and the fog's
  colour from the registers still (the frame's state, not the material's). The light map's pass (context 2) keeps
  the registers.
- **The GS's arithmetic gone** for them (`DRAW_FLOAT`, `scn_draw.frag`'s `main_float`): the texture's function,
  the fog and the source's part of the blend in float (no `>> 7`, no fog rounding, no truncation toward the blend
  unit), the alpha test on the alpha as it comes, no 16-bit precision or dither. The fog stays the vertex's F
  (decision on fog constants, 2b), only its blend is float.

Checked:

- Pictures against 3b: brighter by a level or two where the GS's steps each rounded down (area 70: 1.5 levels on
  average, never more than 9; the walk 0.8, at most 7); a few pixels on a cut-out's edge where an alpha just above
  the reference now passes (area 91: 3 pixels, 26 levels). Within 8 levels everywhere else.
- Tests: `scn_core`'s model batch (its texture from the file read by the GPU's filter; its tests, blend and texture
  function the game's where the registers say others; the GS's when it has no pixels of the game's; the texture
  dropped).
- The walk headless (8,000 vblanks): 10.7 s, as before 3a. Vulkan's validation over the walk at 16x: no errors.

### 3d's result (2026-12-13): D16 kept

The game's Z buffer is 16-bit (ZBUF 0x3A000118: PSMZ16S), drawn today into D16. Two tries against 3c's pictures
(the walk and areas 12, 61, 70, 91):

- **D32F, the models' depth in float** (no `floor` in `scn_model.vert`): single pixels scattered over floors and
  walls (the walk: 1,144 pixels in a picture, 115 of them by more than 8 levels; 62 of its 70 pictures, 40 of area
  91's 42). `invariant gl_Position` changed nothing: not a batch's two passes.
- **D32F, the depth still the GS's whole Z**: the same pixels. So it is the format, not the fractions: the vertex
  gives the GPU Z times w and the GPU divides by w again, a last bit off; D16's rounding takes that away, D32F
  keeps it, and two triangles at the same whole depth (the game's surfaces lying on each other, the later one meant
  to win by GEQUAL) then win by that last bit, pixel by pixel.

So the 16-bit Z buffers stay D16, as the plan's fallback said; 24- and 32-bit ones were D32F already. Float depth
would need the depth in the shader (`gl_FragDepth`, losing the early test) or each draw's ties made explicit; not
worth it for nothing seen to fight at 16 bits.

### 3e's results (2026-12-14)

The light-mapped pass (VU1 0x094's second) samples its light map from the game's light texture cache and draws by
the record's pixels, not GS memory and context 2's registers:

- **The light map is a texture 3a already decodes.** `LightTex`'s packet (`LightTex_InitPacket`) is the same kind of
  chain as a file texture's level: a RET tag, VIF DIRECTHL, an A+D packet (TRXPOS 0, TRXREG 16 x 16) and an IMAGE
  of the 256 texels, already PSMCT32. So the batch's record carries it as a `PortDrawTexture`
  (`PortDrawBatch.light_map`: the `LightTex` as the table, its DMA tag as level 0; `light_tex_bound` when the
  record is made, now declared in `effect.h`), and `port_light_map_texture` decodes and keeps it as
  `port_model_texture` does, by its bytes. No new decode.
- **Kept 30 frames, not 600** (`PORT_LIGHT_MAPS_KEPT_FRAMES`): `LightTex_Build` lights the map in the view's space,
  so the game makes it anew whenever the camera turns, and those are not met again. (Few in practice: the walk
  made 4, each area's start 1.) The cache is a global, never moved by the pools, and double-buffered by
  `gs_dbuff_index`, so the texels are still the frame's when it is sent.
- **Its pixels** (`PortDrawBatch.light_map_pixels`, `Mdl_RecordLightMap` in `model.patch`): context 2 as
  `Gfx_ResetBlendState` leaves it, ALPHA_2 0x48 (the light map added by its alpha), TEST_2 0x50000 (depth greater or
  equal, no alpha test); TEX0_2's function (modulate, its alpha); PABE as the first pass's. The depth is written: the
  plan had "not written" from `Gfx_ResetBlendState`'s ZBUF_2, but the frame's set-up rewrites ZBUF_2 without the
  mask (`screen_fx_draw.c`), so the GS writes the first pass's depth again. The material check found it.
- `STA_SCENE_MATERIAL_CHECK` now compares the depth write as drawn: ZBUF's ZMSK masks both the game's choice and
  TEST's.

Checked:

- `STA_SCENE_MATERIAL_CHECK=1` and `STA_SCENE_TEXTURE_CHECK=1` over the walk and areas 12, 61, 70, 71, 90, 91 and 92:
  2,666,242 model passes alike the registers (136,290 of them light-mapped), none unlike; every light map alike GS
  memory's, none unlike.
- Pictures against 3d (the walk every 37th vblank from 5000; the seven areas every 13th of their first 550): the
  areas byte for byte (their light maps are dim: at most 9 to 54 of 255); the walk's 12 pictures with a light map in
  view within 6 levels, the 3c difference (float, not the GS's steps).
- Tests: `model_textures` (a light map's packet as `LightTex_InitPacket` lays it out decoded; dropped after 30
  frames unused while a file's texture is kept; made anew with other bytes, another decode), `draw_native` (the
  light map handed over once and named by the light-mapped pass with the record's pixels; without one, the GS's).
- ASan + UBSan: the tests, and area 91 (111,384 light-mapped passes): nothing from these changes (the script
  interpreter's misaligned reads, reported before, are the only reports).

### 3f's results (2026-12-14)

A model batch that binds an animated texture samples the renderer's own drawing of it, not the GS's VRAM:

- **The game side** (`patches/game/gfx.patch`, `texture_anim.c`): with records on, `TexAnim_DrawFrame` notes each
  layer (its file texture by 3a's `Mdl_RecordTexture`, its colour, ALPHA, PABE and texture function) and each sprite
  just after `Draw_Sprite` draws it, in the texture's terms (corners less TexAnim_Draw's XYOFFSET, texture
  coordinates in texels). So the game keeps every bit of the maths (scroll, wave, scripts' `TexAnim_SetScroll`) and
  the record is what was drawn. `TexAnim_Draw` hands the animation over (`port_draw_animation`, `draw_record.h`) and
  sends its MARK after its packets. The MARK is a kind of chain state (`DRAW_STATE_ANIMATION`): like a camera, the
  models after it in the chain see it. `Mdl_BindMaterial` finds the slot of a bound `TEX_KIND_RESIDENT` texture in
  `tex_anim_state` (now declared in `texture.h`) and the batch's texture names it (`PortDrawTexture.animation`).
- **The renderer** (`Builder::model_animation`, the `animation` step in `scn_vulkan.cpp`): a texture of its own for
  each of the four slots (`PORT_GS_ANIMATION_TEXTURE(slot)` among the model textures' serials), made again only when
  the size changes. Where the chain has the MARK it draws each layer's sprites into it (two triangles a sprite) with
  the draw shader in float (3c's `main_float`), the layer's texture by the GPU's filter, wrapped; layer 0 replacing,
  the others by their ALPHA as Vulkan blend factors. Then its levels (`scn_levels.comp`). Not in a picture between:
  the texture keeps the game frame's drawing, as planned.
- **Not as planned**: the game still sends the sprite packets too. Effects can bind an animated texture
  (`sfx_create.c`'s `Tex_Find`, which hands back `TexAnim_GetFrame`'s) and still sample VRAM until slice 4 moves
  them; and the check compares against them. Slice 7 drops them. Cost: the walk headless (8,000 vblanks) 10.7 s to
  11.0 s; areas 12 and 91 the same within the noise.
- PABE in a layer is not done (blended everywhere), as the GS path never did it either; no layer met has it.

Checked:

- `STA_SCENE_TEXANIM_CHECK=1` (new): each animated texture drawn and the GS path's drawing of it (the surface at its
  TBP) read back together and compared texel by texel when the GPU is done. Over the walk and the seven areas: 4,424
  alike (every texel within 8 levels), none unlike; the most any texel was off: 6 (the float blend against the GS's
  truncation).
- The census's question for slice 3, whether the world pass's models read GS memory: the textured batches "drawn with
  the GS's" are now 0 in the walk and every area tried (3a left 876 to 9,271 an area). What reads GS memory in the
  world pass now is the effects, which slice 4 moves.
- Pictures against 3e (the same cases): byte for byte but area 91 (within 5 levels: 0.02 on average). The batches
  that sample an animated texture are off the picture in the other areas' starts: drawn black, only area 91's
  pictures change (1.7% of them).
- Tests: `scn_core` (the texture made once for the slot and again at another size, the layers' draws, a layer whose
  texture is not held left out, the step, a model batch sampling it), `draw_native` (the animation handed over where
  its MARK is, its layers' textures decoded; a batch naming it).
- Vulkan validation (area 91, at 60 with anisotropic 16 and at 30 without): no errors. ASan + UBSan (area 12 at 60
  with the check): nothing from these changes (UBSan's float-to-integer reports in `light.c` and `sfx_draw.c`, the
  game's own, are the only ones).

### 4a's results (2026-12-14)

The billboards are records beside their packets, checked against VU1 (nothing drawn from them yet):

- **The interface** (`draw_record.h`): `port_draw_billboards` (the draw: its texture as a record names it, a file's or
  an animation's, `Mdl_RecordBoundTexture` in `model.patch`; its pixels from `FxDraw`; the raise) returns a MARK, a
  kind of chain state (`DRAW_STATE_BILLBOARDS`), which `effect.patch` sends before the particles' packets; then
  `port_draw_particle` for each, by reference (`FxPrim`'s first three qwords), read when the frame is sent.
  `PortDrawPixels.depth_test` gains `PORT_DEPTH_TEST_GREATER`: the billboards test ZTST greater, not greater or equal.
  Their depth is never written (TEST's alpha test never passes and keeps the colour).
- **The maths** (`billboard_maths.h`, in `sta_model_maths`): the place through the camera's first matrix, the clip
  test through its second (outside, the particle is not drawn: the game's look, kept), the size through the fourth's
  first two columns, both over w; the corners turned by the cosine and the root of 1 - cos^2. Two VU things kept
  because they show: the colour goes through a float add, so a denormal colour (alpha 0, blue under 0x80) comes out
  0; and PRIM is 4 | the game's 11 bits (all the game's are strips: types other than 4 were never met).
- **Not as planned**: none.

Checked:

- `tests/billboard_maths_test.c` (new): the maths against the game's own 0x4EE microcode run by the C VU on 50,000
  made-up particles (21,464 drawn): every corner within two sixteenths, colour and PRIM exact, drawn or not alike.
  One in a thousand corners is a sixteenth and a bit off at one: the VU rounds toward zero in its own order.
- `STA_SCENE_RECORD_CHECK=1` over the walk and the 28 areas' starts: 668,000 particle runs, their input alike the
  record bit for bit, every packet alike the maths; 0 runs without a record, 0 particles not run. Area 42's 7 (in
  a run of 17,393) VU1 read as the game wrote them after the frame was sent, the port's DMA timing (as the point
  lights'): counted apart, as the point lights are.
- `tests/draw_record_test.c`: a particle made and run as the game does; a corner off, drawn and not drawn, the raise
  and the particle unlike, the game's write after the send, runs past the draw and particles not run.
- ASan + UBSan: the tests, and areas 12 and 42 with the check: nothing from these changes. Area 42 stops in the
  game's own `Pool_Compact` (`memcpy` with overlapping ranges, from `Sfx_CompactPool`), so it was run again with
  that check off; the rest are the game's own reports (light.c's NaN fog, sfx_draw.c's alpha, script.c's
  misaligned reads).

**Found after (2026-12-14): the PC drew no effect sprite.** That check compared particles VU1 never drew: every one
had size 0 and no "shown" bit. `FxPrim` held a model particle's instance as a pointer, 8 bytes on the PC, which
moved every field after it, so VU1 read the sizes, colour and flags from the wrong place (the layout check listed
it as runtime state only, but VU1 reads its first three qwords). Fixed: the instance is an EE address
(`FX_PRIM_INST`), the record is the PS2's 48 bytes again, and `FxPrim` is off `layout_allow.txt`. The torches'
glows, sparks and the rest now show (area 62's torches before and after). Over the walk and the 28 areas: 656,000
particles shown, 308,000 drawn (the rest outside the view), all textured by texels (TME, FST), none fogged; every
packet alike the maths but for two things, now in `billboard_maths.h` and the check:

- the middle two corners' depth: VU1's program never sets those registers' z, so it adds the place's depth to what
  was left there: after a billboard its own corner made a whole number (FTOI4), which the VU reads as 0; after another
  program, what that left (3% of the particles drawn; a slip in the game's program). The maths gives them the place's
  depth and the check does not compare them;
- near the eye (w under 1,000) VU1's w loses its last bits (a sum of thousands down to tens): 61 corners in 668,000,
  at most a third of a pixel, so the check's allowance grows as 1/w there.

Model particles (an effect spawning a model) still draw: 264 in nine runs, their instances found from the EE
address. ASan + UBSan, areas 12 and 22 with the check: only the game's own reports.

### 4b's results (2026-12-14)

With `--draw native` the effects' billboards are drawn by the renderer from their records; VU1 is sent no particle:

- **The interface**: `PortGsRenderer::billboards` (`gs_backend.h`'s `PortGsBillboards`: a run of a draw's particles
  with one PRIM, its texture's serial, the draw's pixels and raise, the chain's camera and view; `port_gs_billboards`
  sets `view_fixed`). `--draw native` now needs the renderer to take billboards as well as batches. The builder:
  `Builder::billboards`; the scene: `BillboardParticle` (std430, 96 bytes: the particle, its draw's size columns,
  camera and raise) in `Scene::billboard_particles`, `PipelineKey::billboard`. `PortDrawNativeTally` counts runs,
  particles, fogged ones and runs textured with the GS's.
- **The game** (`effect.patch`): `Sfx_DrawBillboard` still hands each particle over (`port_draw_particle`) and sends
  the draw's MARK and GS registers, but none of the particle's VU1 packets.
- **The port** (`draw_native.c`): at the draw's MARK its particles as the frame sent them, the ones not shown left out
  (VU1 draws nothing for them), in runs of one PRIM (all the game's are one: TME, ABE, FST); the texture decoded from
  its file as a batch's when the PRIM has TME.
- **The renderer**: `scn_billboard.vert`, six vertices a particle, billboard_maths.c line for line (the clip test
  culls a particle by putting its six at one point off the picture); drawn by the game's pixels in float, the depth
  test greater (`PORT_DEPTH_TEST_GREATER` to ZTST 3), never written. The draw's camera is kept as four record
  matrices with a record place of no instance and one bone (identity), so `records_between` moves it with the camera
  (records of identity 0 pair n-th with n-th, and their bones are alike) and `turn_ahead` turns it.
- **Not as planned**: none. The texture is the file's in every run seen (0 runs with the GS's).

Checked:

- Pictures, `--draw native` against `--draw ps2` (VU1's billboards), areas 62, 11 and 22 at vblanks 5000, 5200, 5400:
  at most 290 pixels more than 8 apart, the torches' glows alike (a pixel's difference along their edges: the float
  place against VU1's sixteenths); the walk every 25 vblanks from 1500: at most 62 pixels more than 32 apart, all on
  models' edges.
- Turning past area 62's torches at 60 a second: native, each glow stays round its torch, as both are at 30 a second.
  With `--draw ps2` a glow is drawn beside its torch while the view turns: VU1's squares are screen points that
  turning ahead moves as the world's triangles, and they go wrong (that path's flaw, gone with native drawing).
- `tools/between_check.py` (walk, areas 62, 11, 22), native against ps2: the same rates (medians 1.69/1.67,
  1.59/1.59, 1.42/1.57, 1.61/1.61; the same worst pictures).
- The counts: the particles handed over equal the 4a check's shown ones run for run (walk 14,803, area 62 51,402,
  area 22 65,840); 0 fogged, 0 textured with the GS's.
- Vulkan validation over areas 62, 11, 22: no errors; one warning, the one `--draw ps2` gives too (a fill's colour
  output with no attachment).
- Tests: `draw_native` (runs split by PRIM, the unshown left out, a particle as the frame sent it, the camera and
  view, the texture decoded once and only with TME, the tally), `scn_core` (one draw of six vertices a particle,
  depth greater and not written, float, the file's texture, the camera as a record moved half way by
  `records_between`). All 64 tests pass.
- ASan + UBSan over the walk and areas 62 and 22 with `--draw native`: only the game's own reports (script.c's
  misaligned reads).

### 4c's results (2026-12-14)

Each kagg record's shadow volumes are a record, and C maths places them as VU1 0x678 does:

- **The interface** (`draw_record.h`): `port_draw_shadow(const PortDrawShadow *)` returns a MARK of a new kind of
  chain state (`DRAW_STATE_SHADOW`); `PortDrawShadow` holds the file's corners by reference (`corners_sent`: the
  V4-16 numbers after the packet's VIF code, as the DMA controller reads them), the triangle count, the light (its
  direction times its reach, and the reach), the centre and scale `ScreenFx_DrawSprite` sends. The triangles are
  copied (to `PortDrawShadowTriangle`, 32-bit) when the frame is sent. The bones are the record met before it (the
  mesh's `Mdl_UploadMeshBones` record), the camera the chain's. `shadow_maths.h`: `port_shadow_place(setting,
  triangle)` gives `PortShadowPlaced` (drawn, the ten strip points B C A a B b C c a b in sixteenths, which of the
  eight triangles subtract, and `facing`: the normal's dot with the light over the edges' and the light's lengths).
  The check's tap: `port_draw_check_shadow(data, PortDrawShadowKick)`; the tally's `shadows*` counts.
- **The game** (`gfx.patch`): `ScreenFx_DrawSprite` makes the record and puts its MARK in the packet's free VIF slot
  (a NOP before).
- **Found**: VU1's sign flags read the sign bit, so a cross product of exactly -0 (two corners on one spot, or
  three in a line) counts as negative; the maths take `signbit`, not `< 0`. A volume's far end clipped onto the
  screen's edge lands a sixteenth inside it in VU1's float (31743 against 31744), so a sliver's sign can differ; it
  draws nothing either way. Triangles within 4e-5 of edge-on to the light (corners thousands from the origin, the
  light hundreds long) VU1's float decides its own way.

Checked:

- The record check over the walk and the 28 areas' starts: 201,664 shadow runs, 0 unlike their record, 0 runs
  without one, 0 records not run; 2,054,745 triangles compared, 870,052 drawn, **0 unlike VU1's packets** (points to
  a sixteenth, every sign exact); 5 edge-on triangles drawn by one only, counted apart (below 1e-4); 0 slivers. The
  earlier checks unchanged: 2,159,992 records and 6,952,737 batches alike, 0 particles unlike.
- `shadow_maths_test`: 0x678 run on 20,000 made-up models (8 triangles each, four bones, skinned triangles, lights
  from 20 to 3000 long, models behind the eye and past the edges): 29,345 triangles drawn and compared, 0 unlike;
  467 slivers signed otherwise. Its camera has a near and far depth: with the billboard test's (every point a hair
  from the far plane) clipping divides tiny differences of thousands and two moved points came out 4 sixteenths
  off; the game's camera never does.
- `draw_record_test`: the corners copied with their sign at the send (the game's write after it not taken); an alike
  run, a point 3 sixteenths off and a side's sign found (1 sixteenth not), a triangle not kicked, the bones unlike,
  a run with no record and a record never run. All 65 tests pass; under ASan and UBSan too, and areas 12 and 62 with
  the check on report only the game's own (script.c, light.c, sfx_draw.c, as before).

### 4d's results (2026-12-14)

With `--draw native` the shadows are drawn from their records; the game sends no depth copy, no volumes and no
stretch, and VU1 runs no 0x678:

- **The interface**: `port_draw_shadow_stretch(const PortDrawShadowStretch *)` (`draw_record.h`: the stretch's
  colour; its MARK, chain state `DRAW_STATE_SHADOW_STRETCH`, where the stretch's sprite was). `PortGsRenderer::shadows`
  (`gs_backend.h`'s `PortGsShadows`: the stretch's PRIM and colour, the volumes' vertices in the GS's coordinates with
  their sign), `port_gs_shadows`; `--draw native` now needs the renderer to take shadows too. The builder:
  `Builder::shadows`, and `shadow_tone` (`scn_shadow.h`) shared with the watcher's stretch. `PortDrawNativeTally`
  counts stretches, kagg triangles placed and volumes, and what was lost.
- **The game** (`gfx.patch`): the shadow passes' primitives (the depth copy's sprite, the count's sprites, the
  stretch) go to a scratch packet never sent; their register writes are sent as before, so the GS's state after them
  is the PS2 path's (TEXA, which the depth copy's writes set, is what the stretch's darkening reads).
  `ScreenFx_DrawModelOverlay` sends each kagg record's MARK alone, no triangles, constants or MSCAL.
- **The port** (`draw_native.c`): at a kagg record's MARK its triangles placed by 4c's maths with scale 1 (the
  frame's own size, not the 256x256 count's), by the chain's camera and the bones of the record met before it; at the
  stretch's MARK the volumes since the last handed over.
- **The renderer**: the frame, its depth, scissor and offset from context 1's registers (the stretch's PRIM written
  first), the darkening from the colour and TEXA; then the same `ShadowPass` as the game's own (`draw_shadow`), so the
  pictures between and instant mouse look move and turn the volumes as before.
- **Found**: the volumes' packets are XYZF2, whose Z is the word's bits 4 to 27: the GS's Z is VU1's whole part
  (651), not its sixteenths (10421). Handed over as the sixteenths, every volume counted far nearer than the frame and
  parts of the shadows were lost (area 11's creature).

Checked:

- Pictures, 4d against 4c (`--draw native` with the game's own shadow passes and the watcher), areas 81, 42, 12 and
  11 at vblanks 5000, 5200, 5400 and 5700: identical but for at most 11 pixels more than 8 apart (area 11: a few
  edge pixels, the old path judged facing at the count's quarter size). The shadows counted alike: 699, 343, 702 and
  692 drawn each way; their volumes the same size (area 11's first: 4440 vertices each).
- Area 12's vblank 5400 is black with `--draw native` and lit with `--draw ps2`: a lightning flash a vblank apart,
  the same at 4c (and the native pictures 7% brighter there than ps2's: also at 4c, not this step's).
- `tools/between_check.py` (areas 11, 81, 12, 42), 4d against 4c: the same rates (area 11 median 1.42, worst 1.79).
- The record check (`--draw ps2`, the stretch's MARK now in the chain) over the walk and the 28 areas: unchanged,
  every record, batch, particle and shadow alike.
- Vulkan validation over areas 11 and 81: no errors; the one known warning.
- Tests: `draw_native` (a kagg record's volume placed at scale 1 with the record before's bones and handed over at
  the stretch with its colour and PRIM, the depth as XYZF2 takes it, the next stretch only the volumes since, a kagg
  record with no record before it lost), `scn_core` (a shadow from records drawn as a shadow step, its volumes off the
  frame's XYOFFSET, darken 0.625, one with TA0 set left out). All 65 pass; under ASan and UBSan too, and areas 11 and
  81 natively report only the game's own (script.c, light.c, sfx_draw.c).

### 5a's results (2026-12-14)

The 2D packets are records beside their packets, checked against what VU1 kicks (nothing drawn from them yet):

- **The interface** (`draw_record.h`): `port_draw_flat(const PortDrawFlat *)` (copied) returns a MARK of a new kind
  of chain state (`DRAW_STATE_FLAT`). `PortDrawFlat`: PRIM, the texture `Tex_Bind` bound last as a record names it
  (`Mdl_RecordBoundTexture`), up to 64 `PortDrawFlatVertex` (the GS's coordinates in pixels with XYOFFSET not taken
  off, as the GS takes them: each place's 16 bits, each UV's 14; Z, colour, UV in texels, whether it draws). The
  check's tally: `flats`, `flat_mismatches`, `flats_unrecorded`, `flats_unrun`.
- **The game**: `Draw_Prim` (`gfx.patch`), `Ui_FlushSprites` and `Font_DrawDebugText` (`ui.patch`) make the record and
  put its MARK in the packet's first tag's free VIF slot; `Tex_Bind` keeps `tex_bound` (`include.patch`).
- **The check**: at each 0x786 run the packet at TOP is read (PACKED tags to EOP: PRIM, RGBAQ by A+D or packed, UV,
  ST, XYZ2, XYZF2) into a record's terms and compared field by field.
- **Not as planned**: none.

Checked:

- `STA_SCENE_RECORD_CHECK=1` over the walk and the 28 areas' starts: 2,851,202 2D runs (653,616 triangles from
  `Draw_Prim`, 2,197,586 quads' strips from `Ui_FlushSprites`; the debug font is off in these runs), **0 unlike their
  record**, 0 runs without one, 0 records not run. The earlier checks unchanged: 2,159,992 records and 6,952,737
  batches alike.
- Of them 2,466,929 textured, every one naming a file's texture: including the screen effects' sprites, whose TEX0 the
  caller writes itself (a picture the GS drew), so the record's name is the last `Tex_Bind`'s and not what they draw
  with. 5b draws a record's texture only where the GS's TEX0 is its own.
- `tests/draw_record_test.c`: a quad as `Ui_FlushSprites` builds it and a triangle as `Draw_Prim` does, alike; a
  corner a sixteenth off, a depth, a colour, a texel, a corner drawing, the PRIM and the count each found; an
  untextured packet's texels not compared; a packet not PACKED; a run with no record, a record not run, vertices past
  64 not kept. All pass, under ASan and UBSan too.

### 5b's results (2026-12-14)

With `--draw native` the game sends VU1 no 2D packet; the renderer draws each 2D record at its MARK:

- **The interface** (`gs_backend.h`): `PortGsRenderer::flat(const PortGsFlat *)`, the record's vertices copied:

  ```c
  typedef struct PortGsFlat {
      uint64_t prim;    /* PortDrawFlat.prim */
      uint64_t texture; /* (TME) the decode's serial, an animation's, or 0: the GS's */
      uint64_t tex0;    /* its TEX0 as bound: the texture is drawn only where the GS's is this */
      const PortDrawFlatVertex *vertices; /* the caller's, until the call returns */
      uint32_t vertex_count;
  } PortGsFlat;
  ```

  `port_gs_flat(PortGsFlat *)` (`platform.h`, `gs.c`) squeezes the vertices for the widescreen first, through the
  squeeze's rules on points (`gs_squeeze_points`, `gs_squeeze.h`: the packets' rules, moved onto points, which the
  packets now use too). `--draw native` needs the renderer's `flat`. The tally (`PortDrawNativeTally`): `flats`,
  `flat_vertices`, `flats_textured`, `flats_textured_by_gs`, `flats_lost`.
- **The game** (`gfx.patch`, `ui.patch`): `Draw_Prim` and `Ui_FlushSprites` send, in place of their packet, one tag
  carrying the MARK (the texture flush and the callers' register writes as before); `Font_DrawDebugText` builds its
  packet in a buffer of its own, never sent, and sends the MARK alone.
- **The renderer** (`scn_vulkan.cpp`, `scn_build.cpp`): the record's vertices written to the GS front end as its
  packet's register writes would be (PRIM, then RGBAQ, UV or ST, XYZ2 or XYZ3), so the GS's queue forms the
  primitives and leaves the registers as the packet did; between `Builder::begin_flat` and `end_flat` a primitive
  samples the record's texture where the GS's TEX0 is the bound one (place, width, format, size, palette), by the
  GPU's filter, else the GS's; its colour's maths in float (`DRAW_FLOAT`) into a 32- or 24-bit buffer.
- **Not as planned**: into a 16-bit buffer the 2D keeps the GS's integer steps (its rounding there, its dither); the
  float path had only the game's one alpha test (greater, pass only), which the 2D's callers do not keep to: it now
  does every method and the "fails" pass (the damage flash was drawn twice as bright without).
- **Found on the way, fixed apart** (1ba6ef0): every VU1 run put the game's float rounding back to the host's (to
  nearest), not the EE's (toward zero): `fegetround` reads x87's mode and `fesetround` sets MXCSR's too. With
  `--draw native` VU1 no longer runs the 2D, so the game rounded as the EE does while `--draw ps2` did not: their game
  memory came apart (a save state compared word by word: `cosine_table`, `noise_grad3`, the player's place one bit
  apart) and the runs with it (area 42's damage). Now both modes' game memory is the same to the bit (apart from the
  packets and the records) through area 42's start and area 22's.

Checked:

- Pictures, `--draw native` against `--draw ps2`, the same build: the walk (title, menus, new game, the HUD) at 4:3
  and 16:9: at most 11 pixels more than 32 levels apart (text edges: the GPU's filter, the float maths); the 28
  areas' starts at 4:3: 23 within 300 pixels more than 8 apart, at most 48 more than 32 (area 62: its world, below);
  16:9's HUD at the corners in both.
- The texture check (`STA_SCENE_TEXTURE_CHECK`) over the walk and four areas: every texture decoded alike GS
  memory's. Of a walk's 2D primitives 733,491 drawn with their file's texture, 18,652 with the GS's (the screen
  effects' pictures).
- **Not 5b's**: area 22's world, 62's, the walk's forest are brighter natively (area 22's start: by 6 levels, 4% of
  its pixels more than 8 apart). The same with the 2D through VU1 (5a with the rounding fix), and with no 2D drawn
  at all; before the fix the two modes agreed there (both rounding to nearest). The records' maths match VU1's (the
  record check over area 22: 0 unlike), so it is in the models' drawing on the GPU, slice 3's: to look into.
- 5c, measured: over the walk's play and areas 11 and 81 (1,500 vblanks each, walking and turning), 2D records
  compared with the last frame's (by PRIM, colour and texels): 52,179 in the same place, 28 moved (area 11, 7
  frames); the rest changed what they show (fades, bars), not where. So the pictures between keep the frame's 2D.
- Vulkan validation over the walk at 16:9: no errors; 10 warnings, one kind (a shader output not consumed).
- Tests: `draw_native` (three records handed over at their MARKs: a textured quad with its file's texture decoded
  once and its TEX0, an untextured triangle, an animation's), `scn_core` (the builder's 2D: the record's texture
  where TEX0 is the bound one, else the GS's; float into a 32-bit frame and the GS's steps into a 16-bit one; the
  alpha test's two passes in float; after `end_flat` the GS's), `gs_squeeze` (the points squeezed alike the packets,
  for the 2D and the HUD's marks; nothing at 4:3, at another draw offset, or for a picture the GS drew),
  `vu1_programs` (a run leaves the EE's float mode). All 65 pass; under ASan and UBSan too, and the walk natively at
  4:3 and 16:9 reports only the game's own (`script.c`, `script_command.c`).
- Not exercised: the debug font (off in every run).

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
