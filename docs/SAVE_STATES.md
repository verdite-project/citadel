# Save states

Holyland's save states (its port/platform/savestate.c), in Citadel: the whole running game written to a file and
read back. **F5** saves to the quick slot, **F7** loads it. The game waits only while the state is copied in memory
(about 60 ms); a thread of its own (`state writer`) packs it (LZ4 blocks) and writes it to
`<data folder>/states/slot<N>.stastate` (about 9 MB in the first area).

A state loads only in the build that saved it (a hash of the program's code), with the same disc and the same
renderer. It is saved at a vblank, with every EE thread parked in a kernel call; while a movie plays or a memory
card file is open the save waits for the next vblank. It loads anywhere, a movie included: the movie is let go of, and
only a memory card save being written holds the load back, until it is done
(docs/QUICK_SAVES.md, "Where a load is taken").

Each ends in a notice near the foot of the picture for 2.5 seconds (`port_overlay_notice`, logged too): **State
saved to slot 0** once the writer has written the file (not when F5 is pressed), **State loaded from slot 0**, or
why not: **No state in slot 0 to load**, **Can't load the state from slot 0: it was made by another build of
Citadel** (or with another renderer, another disc; the file is damaged), **Can't save the state to slot 0: the
native renderer has no save states yet**, **The state will be saved once the movie ends**, **The load waits until
the memory card save is done**. A quick save's exact
state (docs/QUICK_SAVES.md) says nothing of its own; its load says **Quick loaded slot N**.

## What a state holds

`port/platform/savestate.c` lists the parts in their order (`parts[]`; a new part is a new row and `STATE_VERSION`
one more): game RAM, the scratchpad, VU0 and the register pages (`port_memory_state`); the program's image of the
game's and the decomp SDK's globals, which the build links between `port/platform/state_begin.c` and
`state_end.c`; the EE threads' fibers and the live part of their stacks; the kernel; the game's heap; the DMA
controller, VIF1 and VU1; the GS as the renderer holds it (`PortGsRenderer::state`); the pad, CD-ROM, SIF (the IOP's
memory) and C library; the memory card's calls; the sound driver, effects, area music and streamed music.

Pointers stay good across runs because game RAM (memory.c) and the EE threads' stacks (fiber.c) are at fixed
addresses and the program is linked without ASLR (`-no-pie`, `--disable-dynamicbase`).

## Renderers

- `--renderer gs` (paraLLEl-GS): VRAM, the registers and the scanout's last four fields, as Holyland's.
- `--renderer scene` (the default): the GS's memory, the CLUT, a transfer under way and the front end's registers,
  as Holyland's own renderer (its `pcr_state`). Saving, the renderer's thread first draws the vblank's work so far
  and spills every block only a surface holds into the GPU's copy of the memory, reads that back and writes the
  state from it (the CPU's copy where that is newest). Loading, it lets go of every surface, texture and kept frame
  and starts a fresh builder. With native draws the builder also restores pending records and motion
  as described below. The game goes on exactly as it did, but the pictures may not:
  depth is kept on the GPU as floats and the state holds the GS's whole numbers, so where two depths tie a pixel
  can come out the other way, and an effect that blends the frame before carries that on (a few levels in a few
  thousand pixels; within 3 in the test below). The first two pictures after a load have no dump: the renderer
  gives a picture two vblanks after its own.
- `native`: not yet; F5 and F7 say so (the request is dropped, not kept waiting; a quick save there has no exact
  state, and loads from its save image).

## Native scene draws

The version 2 scene section tracks the last submitted layer chain and the next chain under construction.
Their references to fixed game memory remain valid. Model vertex buffers and file images are rebuilt by
content from restored game data. One transient copy per distinct generated or retired image covers
resources released by the game before submission. The UI, camera, point lights, shadow boundaries,
screen layers and the state of the transfer queue follow the same frame.

At 60 Hz or above, a save may fall between two interpolated pictures. The renderer keeps the last
pose, plus the earlier pose and draw order when another intermediate field is due. It checks the mesh
and texture keys when rebinding this frame. A state contains no Vulkan handles. The GS image still
covers the compatibility path and the first scanout. Keep exact states with the executable that made
them. Portable quick saves are separate.

## Options and checks

- `--state-save-at V[:SLOT],...` saves at vblank V; `--state-load [V:]SLOT` loads before the game starts (or at V).
- `--debug-at state-save@V,state-load@V` (and `quick-save`, `quick-load`) asks as F5 and F7 (F2, F4) do, notices and
  all.
- `tools/state_test.py --disc ISO --renderer gs` runs the scripted walk saving at vblank 5000, then again loading
  that state, and compares the pictures after it byte for byte (20 of 20 the same with paraLLEl-GS, also under ASan
  and UBSan, 2026-12-09). With `--renderer scene --near 3` it passes pictures within 3 levels and prints how far
  each differing one is (12 of 20 the same, the rest within 3; ASan and UBSan, and Vulkan's synchronization
  validation, clean, 2026-12-09).
- `tools/state_test.py --disc ISO --draw native --check-pending --area 91 --frame-rate 60 --until 5100 --near 3`
  checks both image differences and fallback while loading. It includes the first picture delivered at
  vblank 5,003. Run it again with `--save-at 5001` to check a save on the other field.
