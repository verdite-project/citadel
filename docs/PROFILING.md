# Profiling: where the time goes

Shift+P shows the profiler over the whole window, drawn in RmlUi (as Holyland's is; the Shift+F1 developer menu stays Dear
ImGui). Nothing to scroll or click: the game keeps its keyboard and controller, so you play under it. It is
Holyland's profiler, ported (2026-12-07); what differs is listed at the end.

| | what it says | where |
|---|---|---|
| **Frames** (Shift+P) | picture by picture: the game thread's and the GPU's timed zones on one clock, nested; spikes; self and inclusive times | in game, `STA_PROFILE`, `STA_PROFILE_OUT`, `tools/sampler/frames_report.py` |
| **Profile run** (Shift+H while it shows) | each thread's **functions** by share of its CPU time (Linux); the **GPU's** time a picture by kind of work | in game, `--profile-at`, `tools/sampler/stacks.py` |

## Keys

The profiler's keys are Shift and a letter, listed along its bottom:

| key | does |
|---|---|
| Shift+P | show / hide (recording runs while it shows) |
| Shift+O | hold what is shown still to read it (the record goes on) |
| Shift+U | the timeline's picture: the newest, or the slowest of the last 3 s |
| Shift+Y | the native renderer's GPU lane: by kind of work, or each dispatch (a timestamp at each: costs GPU time) |
| Shift+H | a profile run: start / stop |
| Shift+B | save the run to the captures folder (`captures/profile_<vblank>_<time>.txt`, `--captures DIR`) |
| Shift+N | copy everything shown, in full, as text |

**Shift is also the pad's L3 (left Shift) and R3 (right Shift)**, so the game sees L3 or R3 held while you press
these. Shadow Tower Abyss gives them little to do; if that gets in the way, press them while the game is paused (Shift+F1, Pause).

## What it shows

- **The head**: pictures shown a second against 60, the CPU's speed, the game's memory, the clock's cost; the last
  3 s's average, p99 and longest picture; the pictures a second over the last 30 s.
- **A bar a picture**: its length, the GPU's busy time in it (gold), a picture at 60 a second (green line).
- **Timeline**: one picture with a quarter of its length either side, each lane's zones nested under the one they ran
  in. A picture is the span between two vblanks that showed one.
- **Lanes**: each lane's ms a picture, working and waiting, and the spikes (twice the median and 2 ms).
- **Zones**: each zone's average a picture by self time (its own), incl. (with the zones inside it), calls, most.
- **Functions** and **GPU**: the profile run's.

## Without playing

```sh
STA_PROFILE=1 STA_PROFILE_OUT=frames.csv STA_PROFILE_SPIKE=20 out/linux-clang/citadel --disc ... [--headless]
python3 tools/sampler/frames_report.py frames.csv --skip 2000 [--compare other.csv]
```

`STA_PROFILE=1` logs every 5 s the pictures a second and the largest zones; `STA_PROFILE_SPIKE=MS` a line for each
picture longer than MS; `STA_PROFILE_OUT` a CSV row for every zone of every picture. `STA_GPU_DETAIL=1` times each
dispatch from the start.

`--profile-at VBLANK:SECONDS:FILE` records a run from a vblank and saves it SECONDS of vblanks later. `--debug-at
WHAT@V[,...]` presses the profiler's keys at a vblank: `profiler` (Shift+P), `run` (Shift+H), `slowest` (Shift+U),
`save` (Shift+B), and `shot` writes the window to a PNG in the captures folder. For example, a picture of the
profiler three seconds after it opened: `--debug-at profiler@5500,shot@5680`.

A saved run, read with `tools/sampler/stacks.py` (it names our frames with `llvm-symbolizer`):

```sh
python3 tools/sampler/stacks.py captures/profile_....txt out/linux-clang/citadel --threads
python3 tools/sampler/stacks.py captures/profile_....txt out/linux-clang/citadel --thread citadel --top 60
```

## What it times

A zone is a name registered once (`port_zone_id` or `port_zone_named`, `port/include/port/zones.h`) and timed with
`port_zone_begin`/`port_zone_end` (C) or `ZoneScope` (C++). Citadel runs the game on one thread (with fibers for the
PS2's threads), so nearly everything is on the `citadel` lane:

| zone | where |
|---|---|
| game: its work between vblanks | `kernel.c`: from one vblank's end to the next's start |
| vblank: the host's work | `kernel.c`: the vblank itself, holding the zones below |
| vblank: pacing to 59.94 a second | `kernel.c`: the sleep that holds the game to the PS2's rate (a wait) |
| vblank: sound | `kernel.c`: music, effects and BGM |
| gs: GIF packets, gs: the renderer's vsync | `gs.c` |
| window: the picture shown | `gs.c`: upload, overlays, the Shift+F1 menu, present |
| dma: transfers; vu1: program 0xNNN (one a start address; every one runs in C, vu1_programs.c lists them) | `dmac.c`, `vu1.c`, `vu1_programs.c` |
| native: wait for the GPU, native: picture copied out | `gs_vulkan.c` |

The **GPU native** lane is the native renderer's command buffers, timed with Vulkan timestamps put on the CPU's clock
(`VK_KHR_calibrated_timestamps`, `port/gs/native/gs_gpu_time.c`): draws, uploads, copies, CLUT loads, scanout, clears.
Without calibrated timestamps (or with `--renderer gs`) there is no GPU lane. `sta-profiler` reads the rings 20 times
a second; `sta-flash` is the flash recorder's writer (docs/FLASH_RECORDER.md).

To see inside a function, give it a zone: a `static ZoneId` and `port_zone_named` at its top.

## The function sampler (Linux)

`port/platform/sampler.c`: a thread wakes every millisecond and sends `SIGPROF` to each running thread, whose
handler walks the frame-pointer chain. It works on the game's fiber stacks (it bounds the walk by the stack's
mapping). `-DSTA_FRAME_POINTERS=ON`, the default on Linux, keeps frame pointers in all our code. Functions are named
from each module's ELF symbols, and with liblzma from Fedora's MiniDebugInfo too. Elsewhere a run has the GPU table
only.

## Differences from Holyland's

- One game lane instead of Holyland's several threads (Citadel has no DMA or renderer threads).
- The GPU lane has two detail levels (kind, each dispatch), not shader states; no pipeline-compile counter (Citadel
  makes its pipelines at the start).
- Built with SDL_Renderer, so it shows with either renderer; only the native one has a GPU lane.
- The font is Barlow Semi Condensed (OFL, `third_party/barlow`), Latin only.

## Checking it still works

`ctest -R 'zones|sampler|profile|ui_frame_snapshot'`: the rings read while written, the frames' times, the sampler's
counts and ELF reader, a live sample of a busy thread, the GPU table, and the overlay's copy of the record.
