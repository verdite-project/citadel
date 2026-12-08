# The scene renderer

`--renderer scene` (port/gs/scene/). Holyland's direction for Citadel: draw the game's frames the way a PC game
draws, on the GPU's own rasteriser, depth test and blending, instead of emulating the GS pixel by pixel. Slice 1
(2026-12-07) is here: the GS's stream drawn as a scene of passes and draws, matching paraLLEl-GS, at 1x, 2x or 3x.
The native renderer stays the default until the scene renderer has been played more widely.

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
  from another surface (`spill`), then `fill`ed into it. A texture that is a surface's buffer is sampled from the
  surface's image; one drawn into in another format is decoded on the GPU from its copy (`texture_decode`).
- **A draw that reads the surface it draws into** (the frame's own strips) reads a copy made before it
  (`feedback_copy`), made again only when an earlier draw wrote where it reads.
- **The alpha test's fail modes** are two draws over the same vertices: where it passes, and where it fails with
  AFAIL's writes.

Not done (counted in `BuildStats`, said when met): DATE, PABE, region clamp/repeat wrap modes, FBMSK masks other than
whole bytes, C = Ad blends, lines and points by the GS's rules (drawn as thin quads), mipmapping, COLCLAMP off. The
first area uses none of them.

## Measured (2026-12-07, RX 9070 XT, the scripted walk into the first area, vblanks 5500 to 10000)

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

At 3x the drawing is cheap; the cost is reading the picture back to the CPU for the SDL window (10 MB a picture). A
copy through device-local memory was tried and was slower. The fix is presenting from the GPU (next steps).

## Using it

```
out/linux-clang/citadel --disc ... --renderer scene                 # 1x
STA_SCENE_SCALE=3 out/linux-clang/citadel --disc ... --renderer scene # 3x (1920x1344)
out/linux-clang/citadel --disc ... --renderer scene --compare-renderers --dump-frames DIR --dump-every 251
```

Developers' tools:

- `--record-gs FILE [--record-from V]`: what the GS is given (GIF packets and vblanks), port/include/port/gs_stream.h.
  About 1 MB a vblank in the area.
- `gs_replay FILE native|scene|gs [--compare NAME] [--dump DIR] [--every N] [--from V]`: a recording played into
  renderers without the game: to compare, dump or time them.
- `gs_census FILE [FIRST LAST]`: what the recorded frames hold (targets, textures read from targets, blends, depth,
  uploads, CLUT loads).
- `STA_SCENE_TRACE=V`: vblank V's scene on stderr (surfaces, steps, draws, the builder's counts).
  `STA_SCENE_STEPS=N`: each scene's first N steps only.

`ctest -R scn_core`: the CPU side without a GPU (transfers in every format against gs_swizzle, CLUT and texture
decoding, block lists, the books, every blend against the GS's formula, the builder on a small stream).

## Next

1. **Present from the GPU** (a Vulkan swapchain in the window instead of the CPU picture): makes 2x/3x free.
2. **Native draws**, as Holyland's game/native_draw: the mesh programs (port/platform/vu1_mesh.c, MSCAL 0x096 and
   0x372) hand their meshes to the scene instead of GIF packets; the vertex transform on the GPU.
3. **Pictures between game frames** from the scene (the game draws at 30): needs 2.
4. The builder's CPU time: decode new textures on the GPU when they are big, and fewer fills and spills for the
   scratch buffers (a draw that covers a whole page needs no fill).
