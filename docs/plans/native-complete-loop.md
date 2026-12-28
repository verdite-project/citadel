# The native renderer finished: the loop (2026-12-28)

**Stops at 10:00 on 2026-12-28 (today, local time).** No new item after 09:15; the last round writes the summary here,
stops the loop and reports. Branch `feat/native-complete` off `main` (7d075e1). One loop, one session, no subagents.

The owner's goal: finish the all-native renderer (no emulation of the PS2's VU1 and GS in the default path), tests that
check it works without a person, faster, and Citadel brought up to Holyland.

## Rules (each round)

1. Read this file and check `date`, `free -h`, `df -h .`. Take the first open item. Write its result in the log.
2. Match Holyland's design and names (`../holyland`, read only); write deviations down.
3. Do not crash the PC: `nice -n 10`, builds `-j 8` at most, at most 6 headless games at once (measured: 250 MB of
   memory, 100 MB of the GPU's and 1.2 cores each; timing runs alone) under
   `systemd-run --user --scope -p MemoryMax=6G -p MemorySwapMax=1G`, a `timeout` on every run, no GPU stress runs.
   Output under `out/loop`, 3 GB at most, removed when the item is done.
4. Never the owner's saves or settings: `STA_DATA_DIR` a scratch folder on every run.
5. Checks: no warnings, ctest, ASan + UBSan, Vulkan validation for renderer changes, clang-tidy on changed lines.
   Write which ran and which did not.
6. Commit each finished item on this branch (no AI credit, no session address). Do not push, merge or touch other branches.
7. A picture that changes is compared with the reference renderer before the change is kept.
8. The PS2 path is removed only when native passes; `--renderer gs` stays as the reference.

## Backlog (in order)

1. Baseline on this PC (RX 9070 XT, RADV): the native census over the 31 cases, strict.
2. One command that checks the native renderer by itself and exits with pass or fail.
3. Whatever 1 and 2 find.
4. Native the default (`--draw native`), if 1-3 pass.
5. Slice 7: stop the work the native path no longer needs, measured before and after.
6. Holyland's features and fixes that Citadel lacks: list them, then port in the order they matter to a player.

## Log

### Round 1 (02:12-02:35): baseline and the self-check (backlog 1 and 2, done)

- Census on the RX 9070 XT: 31 of 31 cases with no VU1 run, no GS packet, no GS memory read, no fallback.
- `tools/native_check.py`: nine stages, one verdict, run in parts. New in it: `same_game` (the player's places with
  `--draw native` and `ps2`), `textures` over all areas, `repeat`, `vulkan`.
- Found by its geometry stage: `--draw native` and `ps2` played slightly different games (5.7% of pixels apart at the
  ferryman). VU1's run left the game's floats rounding to nearest. Fixed by the owner's own unmerged 1ba6ef0, brought
  over: 0.4% there, 0.14% in area 11 (was 2.4%).
- All nine stages pass. Not run yet: Windows.

