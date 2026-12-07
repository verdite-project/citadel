# Overnight run, 2026-12-07 (02:15 to 10:15 EST)

> **Repository:** work is pushed to `verdite-project/citadel-new` (SHA-1); the owner will delete the old
> SHA-256 `verdite-project/citadel` and rename this one to it. `origin` points at citadel-new.

A loop works on the port every 20 minutes. Each run reads this file, does the next step, and updates it.

## Where it is (03:25)

**In game.** From the Japanese disc, a headless run with scripted presses goes: memory card warning → From
Software logo → title screen → NEW GAME → the play-environment options → the first area, drawn in 3D by
paraLLEl-GS with its HUD. To see it:

```
out/linux-clang/citadel --disc ../sta-decomp/baserom/sta_jp.iso --fast --frames 7000 \
    --dump-frames /tmp/frames --dump-every 150 \
    --press 600:circle --press 1500:start --press 1800:circle --press 2400:circle \
    --press 3000:circle --press 3300:cross --press 3600:cross
```

No window, sound, movies or saves yet (see Next steps).

## Decisions

- **The repository is SHA-1.** It started as SHA-256, which git cannot link to sta-decomp (SHA-1) as a
  submodule; on the owner's word it was started again as SHA-1 so decomp/ is a real submodule, as in Holyland.
- decomp/ is a submodule pinned at sta-decomp `cf794f61` (100% matched, `PORTING:` notes in place).
- **The DMA controller is synchronous** (port/platform/dmac.c): a channel runs whole when the game starts it or
  next waits on it (kernel calls, `PORT_SPIN()` in the game's busy-waits, FlushCache), on the game's thread.
  Holyland runs it on a host thread; Shadow Tower Abyss has no timing that needs that, and one thread means no
  data races between the game and the GS.
- **libdma and libgraph are the decomp's own C** (src/sce/), compiled with patches (patches/sce/) where they
  touch hardware, instead of Holyland's hand-written stand-ins. The other SDK libraries are stand-ins in port/sdk.
- **The IOP sound driver is a silent stand-in** (port/audio/sound_driver.c): it answers each RPC as a driver that
  did the work at once would (allocations succeed, DMA done, the stream ready, each sound ends at once).
- **Renderers:** paraLLEl-GS is in (`--renderer gs`, currently the default because the native renderer does not
  exist yet). The native Vulkan 1.1 renderer without Granite, to become the default, is still to be written.
- **Movies are skipped** on the PC (core/movie.c) until there is an MPEG decoder: their display code builds packets
  at raw PS2 addresses and needs porting along with it.

## Progress

- [x] Repository, patch workflow (tools/patches.py), CMake build, presets (linux-clang, linux-gcc, windows-clang, linux-clang-asan)
- [x] Game code compiles for 64-bit (all 217 files)
- [x] 64-bit layout check (tools/layout_check.py, ctest layout_check)
- [x] PS2 layer: game RAM and EE addresses, heap, fibers (EE threads), kernel, synchronous DMA controller,
      disc (ISO and CHD) and ISO 9660, SIF/RPC and IOP heap, libcdvd, libpad, VIF1, VU1 interpreter, GS → paraLLEl-GS
- [x] Links; boots headless from the disc image
- [x] Draws (paraLLEl-GS), `--dump-frames` PNGs
- [x] Scripted input (`--press`)
- [x] Title screen
- [x] In game (first area)
- [ ] Window (SDL3) with keyboard and gamepad
- [ ] Native renderer (Vulkan 1.1, no Granite), checked against paraLLEl-GS frame by frame
- [ ] Audio (the IOP sound driver's SE banks, BGM, ADX stream)
- [ ] Saves (memory card as files)
- [ ] Movies (MPEG-2/IPU)
- [ ] Windows build

## Next steps

1. SDL3 window: show the scanned-out picture, keyboard and gamepad into port_input_host_state().
2. Look around in game for crashes and wrong drawing (scripted walks, sanitizer build).
3. Memory card as files (saves).
4. Native renderer.

## Fixed along the way (64-bit and undefined behaviour in the game code, all in patches/)

- `SndDrv_CallArgs` read 8 variadic words whatever the caller passed (leftover registers on the PS2): on the PC
  it takes an array padded with zeros.
- `Se_TransferBank` cut its source pointer to 32 bits (`(s32)se_sif_dma.src + size`).
- The packet layer chain (`GsPkt_CloseChain`, `GsPkt_Flush`) kept addresses as `(u32)(uptr)` pointers: now EE
  addresses (EE_WORD / EE_PTR).
- `Se_SendVoiceParams` pointed 160 voices before its array: on the PC it starts at the array.
- Three handlers called through pointers of another type (Timer_IntrHandler, Map_StreamUpdate,
  MenuDialog_DrawSprite) get wrappers of the right type.

## Known problems

- About 17 more calls through function pointers of the wrong type (UBSan `-fsanitize=function`): Res_RegisterPoller
  callbacks (EnemyMgr_Update, ImageLoader_Update, ItemMdl_Update, MapSe_LoadTask), UiDrawProc casts in ui/,
  the movie's interrupt handlers. Harmless on x86-64 and AArch64 calling conventions, but undefined; each needs a
  wrapper like the three above.
- The host's libm is used, not PS2-exact float functions (Holyland has libm_ps2 to bring over if results differ).
- paraLLEl-GS prints Granite's [INFO] lines on start-up.

## Checks

- Unit tests (ctest, linux-clang): ee_address, ee_heap, vu0_macro, png, input, layout_check: all pass.
- ASan + UBSan build (linux-clang-asan): boots 600 vblanks to the title clean except the function-type
  reports listed above; the boot to the title with a press ran under it before the movie skip.
  Not yet re-run on the in-game path.
- Not yet run: gcc build, Windows build, clang-tidy on the port's new files.
