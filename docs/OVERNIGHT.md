# Overnight run, 2026-12-07 (02:15 to 10:15 EST)

> **Not pushed yet:** the GitHub repo still holds the old SHA-256 history (and draft PR #1). Once the owner
> deletes and recreates it empty, push `main` and `port/overnight` and open a new draft PR.

A loop works on the port every 20 minutes. Each run reads this file, does the next step, and updates it.

## Decisions so far

- **The repository is SHA-1.** It started as SHA-256, which git cannot link to sta-decomp (SHA-1) as a
  submodule; on the owner's word it was started again as SHA-1 so decomp/ is a real submodule, as in Holyland.
- decomp/ is a submodule pinned at sta-decomp `cf794f61` (100% matched, `PORTING:` notes in place).

## Progress

- [x] Repository started (SHA-1); `main` has the initial commit; work on `port/overnight` (draft PR).
- [x] tools/patches.py (Holyland's patch workflow; patches/game/<folder>.patch, _top.patch, include.patch)
- [ ] CMake build that copies the decomp, applies patches/, compiles the game C for 64-bit hosts
- [ ] Game code compiles (count of failing files tracked below)
- [ ] PS2 platform layer brought over from Holyland (kernel/threads, memory, DMA, VIF1/VU1, GS, disc, pad, sound)
- [ ] Links
- [ ] Boots from the disc image
- [ ] Title screen, in game, rendering, input, audio, saves

## Next step

Write the CMake build for the game code and see what fails to compile.

## Findings

- A trial 64-bit compile (clang, the decomp's own headers) of the 217 game files: 175 compile as they are. The
  other 42 fail almost only on -Wshorten-64-to-32: pointers written into 32-bit DMA tag words (`tag.w[1] =
  (uptr)...`, `EE_PHYS(...)`) and pointer differences kept in 32-bit fields. Holyland's answer, which Citadel takes:
  32-bit EE addresses (EEWord, EE_PTR/EE_WORD, port/platform/ee_address.c) for anything the PS2 hardware reads.
- src/game/ee/vu0.c is EE inline asm (unknown registers): it needs C versions (VU0 macro mode), as Holyland did.

## Checks

None run yet.
