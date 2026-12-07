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
- [x] Game code compiles for 64-bit: all 217 files (clang, -Werror=shorten-64-to-32 and the other 64-bit rules)
- [x] 64-bit layout check (tools/layout_check.py, ctest layout_check): 320 header structs compared PS2 vs PC;
      the two laid over disc data that differed are fixed (CreditsEntry.keys as 32-bit offsets, UiSprite.tex as
      an EEWord); the 79 runtime-only ones that differ are listed with reasons in tools/layout_allow.txt
- [ ] PS2 platform layer brought over from Holyland (kernel/threads, memory, DMA, VIF1/VU1, GS, disc, pad, sound)
- [ ] Links
- [ ] Boots from the disc image
- [ ] Title screen, in game, rendering, input, audio, saves

## Next step

1. Link: bring the rest of Holyland's PS2 layer (kernel and threads, DMA, VIF1/VU1, GS, disc and ISO 9660,
   pad, SIF/IOP stand-ins) and stub what is left, until the program links.

## Findings

- How the game code was made 64-bit (patches/): `EE_PHYS` is `EE_WORD` (a pointer's 32-bit EE address,
  port/include/port/host.h), so every DMA tag and packet word the game writes holds an address the port can
  turn back into a pointer; pointer differences kept in 32-bit fields get explicit casts; local variables and
  runtime-only struct fields that held pointers in an s32 are sptr/uptr; UI draw procs take an sptr argument
  as Ui_DrawList's type already said; the VU1 entry symbols are constants (config/linker_syms.txt); the
  scratchpad DMA copies are memmove/memset; the VU0 inline asm is C (port/include/port/vu0_macro.h, with
  ee_vu0 standing in for VU0's registers so values loaded in one call are there in the next).
- Movies (core/movie.c) drive the IPU and SIF by register; they compile, but playing them on the PC needs
  an IPU stand-in (Holyland has port/platform/ipu.c to start from).

- A trial 64-bit compile (clang, the decomp's own headers) of the 217 game files: 175 compile as they are. The
  other 42 fail almost only on -Wshorten-64-to-32: pointers written into 32-bit DMA tag words (`tag.w[1] =
  (uptr)...`, `EE_PHYS(...)`) and pointer differences kept in 32-bit fields. Holyland's answer, which Citadel takes:
  32-bit EE addresses (EEWord, EE_PTR/EE_WORD, port/platform/ee_address.c) for anything the PS2 hardware reads.
- src/game/ee/vu0.c is EE inline asm (unknown registers): it needs C versions (VU0 macro mode), as Holyland did.

## Checks

- Unit tests: ee_address_test, vu0_macro_test (ctest, linux-clang): pass.
- layout_check (ctest): passes. It covers struct typedefs in the decomp's headers only; structs defined
  inside .c files and data read through casts are not covered.
- Not yet run: sanitizer build, gcc build, Windows build.
