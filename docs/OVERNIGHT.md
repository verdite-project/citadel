# Overnight run, 2026-12-07 (02:15 to 10:15 EST)

> **Repository:** work is pushed to `verdite-project/citadel-new` (SHA-1); the owner will delete the old
> SHA-256 `verdite-project/citadel` and rename this one to it. `origin` points at citadel-new.

A loop works on the port every 20 minutes. Each run reads this file, does the next step, and updates it.

## Decisions so far

- **The repository is SHA-1.** It started as SHA-256, which git cannot link to sta-decomp (SHA-1) as a
  submodule; on the owner's word it was started again as SHA-1 so decomp/ is a real submodule, as in Holyland.
- decomp/ is a submodule pinned at sta-decomp `cf794f61` (100% matched, `PORTING:` notes in place).

## Progress

- [x] Repository started (SHA-1); `main` has the initial commit; work on `port/overnight` (draft PR).
- [x] tools/patches.py (Holyland's patch workflow; patches/game/<folder>.patch, _top.patch, include.patch)
- [x] CMake build that copies the decomp, applies patches/, compiles the game C for 64-bit hosts (presets: linux-clang, linux-gcc, windows-clang, linux-clang-asan)
- [ ] Game code compiles: 164 of 217 files build; 53 fail (64-bit narrowing, VU0 inline asm, function pointer types)
- [ ] PS2 platform layer brought over from Holyland (kernel/threads, memory, DMA, VIF1/VU1, GS, disc, pad, sound)
- [ ] Links
- [ ] Boots from the disc image
- [ ] Title screen, in game, rendering, input, audio, saves

## Next step

Bring Holyland's EE address layer (port/include/port/host.h, port/platform/ee_address.c, memory.c) and patch
the game so EE_PHYS gives a 32-bit EE address; then fix the narrowing sites file by file.

## Findings

- A trial 64-bit compile (clang, the decomp's own headers) of the 217 game files: 175 compile as they are. The
  other 42 fail almost only on -Wshorten-64-to-32: pointers written into 32-bit DMA tag words (`tag.w[1] =
  (uptr)...`, `EE_PHYS(...)`) and pointer differences kept in 32-bit fields. Holyland's answer, which Citadel takes:
  32-bit EE addresses (EEWord, EE_PTR/EE_WORD, port/platform/ee_address.c) for anything the PS2 hardware reads.
- src/game/ee/vu0.c is EE inline asm (unknown registers): it needs C versions (VU0 macro mode), as Holyland did.

## Checks

None run yet.
