# Overnight run, 2026-12-07 (02:15 to 10:15 EST)

> **Disk space (07:05):** the temporary folder's volume (/tmp, a 6.36 GB quota) filled up with this session's scratch
> files. Nothing outside citadel was deleted: the two largest (a Wine prefix used to run the Windows build, 1.7 GB, and
> the llvm-mingw toolchain, 686 MB) were moved into `out/moved-from-tmp/` (git-ignored), and later runs write their
> frame dumps under `out/`. The owner may delete `out/moved-from-tmp/` and the session's scratch folder.
>
> **Repository:** work is pushed to `verdite-project/citadel-new` (SHA-1); the owner will delete the old
> SHA-256 `verdite-project/citadel` and rename this one to it. `origin` points at citadel-new.

A loop worked on the port every 20 minutes until 10:27, when it was cancelled; the morning report is below.

## Morning report (10:27, the loop's last run)

**How far it got.** The port is playable from the disc on Linux, and on Windows as far as Wine shows: boot, the
opening movie, the title, a new game with its prologue, the first area, walking (d-pad, keys, left stick), the menus,
the gun, saving to and loading from the memory card (a save made after walking comes back at the same spot), with
sound (streamed music, movies, sound effects, and the area music, which normal play now starts). It draws with its
own Vulkan 1.1 renderer by default; paraLLEl-GS is `--renderer gs` and the reference. 65 commits on
`port/overnight`, all pushed to the draft PR (never merged); CI (Linux and Windows) is green on the last code change.
The loop was cancelled at 10:27 (its run at 10:07 was the last before 10:15 and did nothing new).

**This morning's run (07:10 to 10:15)** mostly found bugs by reaching new code: the pad's pressure report was all
zeros, so the player could not walk with the d-pad or keys, and no scripted run had ever moved; once it could walk,
the ASan + UBSan walk found a crash (a 3-row buffer given a 4-row matrix), reads past three arrays, and a misaligned
pointer; firing the gun crashed (the attack code read a particle's fields at PS2 byte offsets), and a search for the
same kind of bug fixed three more. The native renderer gained SCANMSK, and the large renderer differences on moving
scenes turned out to be paraLLEl-GS's own field mixing (on field 1 the two agree within 3.7%). A route out of the
first area's start was found with the new `--trace-player`.

**What is left.**
- No scripted run has met an enemy or reached a second area: the melee hit, the camera-shake fix, enemy attacks,
  bosses and the ending are untested at run time.
- Not run on real Windows (only Wine); pointers kept in 32-bit fields may remain that only Windows shows.
- Sound not checked by ear; the effects have no envelopes or reverb.
- The ADSR envelopes, the right stick in other control types, and the script interpreter's harmless UBSan
  reports are open (Known problems).

**Checks run** (details under Checks): unit tests, 13 of 13 (clang, gcc, ASan + UBSan); the long walk, the gun, the
pause menu's screens, save and load, and the new route under ASan + UBSan; `--compare-renderers` over the long walk
and the route; Khronos validation into the first area; clang-tidy (bugprone-*, clang-analyzer-*) on the changed
lines; the changed files built with the Windows compiler; CI on Linux and Windows.
**Not run:** the program on real Windows; listening by ear; a gamepad on real hardware; anything past the first
area; a fresh sanitizer pass over the paraLLEl-GS renderer (third party).

## Where it is (08:50)

**Playable from the disc on Linux, and on Windows as far as Wine shows.** From the Japanese disc the port boots
through the memory card check, the logo, the opening movie and the title into a new game (play-environment options,
prologue movie) and the first area; you can walk, open the menus, save to the memory card (a folder,
`saves/mc0`, or `--saves DIR`) and load back from the title. It draws with its own Vulkan 1.1 renderer (the default;
paraLLEl-GS is `--renderer gs`), in an SDL3 window with keyboard and gamepad, and it has sound: the streamed music
(title, game over, staff roll), the movies' sound, the sound effects and the areas' music.

```
out/linux-clang/citadel --disc ../sta-decomp/baserom/sta_jp.iso            # a window; Esc = START
out/linux-clang/citadel --disc ../sta-decomp/baserom/sta_jp.iso --headless --fast --frames 7000 \
    --dump-frames out/frames --dump-every 150 \
    --press 600:circle --press 1500:start --press 1800:circle --press 2400:circle \
    --press 3000:circle --press 3300:cross --press 3600:cross --press 4300:start   # scripted into the first area
```

What the night added, in order: the window, input and saves (to 04:15); the streamed music (04:15) and the movies
(04:40); the native renderer as the default (04:50), checked against paraLLEl-GS on the title, menus, prologue, first
area, status menu, save and load screens (at most 0.64% of pixels off by more than 8, all on edges and text), then
made faster than paraLLEl-GS (05:55) and given dithering (06:00); every call through a mistyped function pointer
fixed (05:15, so the ASan + UBSan build runs clean); CI on Linux and Windows (06:10); the sound effects (06:30); the
Windows build, cross-built and run under Wine into the first area (06:35); the areas' music (06:55). After 07:10:
walking with the d-pad and keys (07:55: the pad's pressure report, which the game walks by, was all zeros, so every
scripted walk until then stood still); four bugs that walking uncovered, found by the long ASan + UBSan walk (a
crash from a 3-row matrix buffer, the pause menu's and the enemy draw's reads past their arrays, a misaligned
effects pointer); SCANMSK in the native renderer (08:40); the area music started by normal play (08:45).

Not done: the timbres' envelopes and reverb in the sound effects; running on real Windows; anything past the
first area has not been reached by a scripted run (other areas, bosses, the ending's own scenes).

Keyboard: arrows = d-pad, WASD = left stick, IJKL = right stick, Enter = ○, Backspace = ×, T = △, F = □,
Q/E = L1/R1, Z/C = L2/R2, Esc = START, Tab = SELECT (port/platform/window_sdl.c's tables). In this Japanese
version ○ confirms and × cancels.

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
- **The native renderer** (port/gs/native/, `--renderer native`, the default) is the GS on **Vulkan 1.1 compute
  only**: no graphics pipeline, no swapchain, no extensions or optional features, no Granite. volk loads Vulkan
  (built from the copy in paraLLEl-GS's tree; it is volk, not Granite), and the native renderer keeps its device's
  functions in its own table so paraLLEl-GS's device, in volk's globals, is untouched when both run.
  - The GS's 4 MB is a storage buffer in the GS's own layout. The layout is tables built from bit arrangements
    (gs_swizzle.c), checked against paraLLEl-GS's `swizzle_PS2` for every format in a unit test (the test is the only
    code that includes paraLLEl-GS's header; nothing of it is copied); the shaders read the same tables.
  - gs_front.c reads GIF packets, keeps the registers and the vertex queue and hands primitives, transfers, copies
    and CLUT loads to the back end (unit-tested with a recording back end).
  - gs_vulkan.c records compute dispatches: primitives in batches (each 8x8 tile's 64 invocations first mark which
    of the batch's primitives touch the tile, 64 at a time; then each pixel goes through those in order, so it sees
    the GS's order), transfers, copies and CLUT loads, and the PCRTC's read-out at each vblank. Work is submitted at
    each vblank into one of three slots and waited for two vblanks later, so the GPU draws a frame while the game
    makes the next; the window shows each picture one game frame (two vblanks, 33 ms) late. `--compare-renderers`
    waits at each vblank instead, so the compared pictures are the same vblank's.
  - Dithering (DTHE/DIMX) on 16-bit frame buffers, after blending and before the clamp (06:00).
  - Not done yet: mipmapping (level 0 only; the game never uses more: no primitive from boot to the status menu
    has MXL above 0), CSM2 CLUTs only partly, AA1, fixed-LOD-only filter choice,
    local-to-host transfers.
  - Speed (05:55), boot → New Game → 2500 vblanks in the first area, `--fast --headless`, RX 9070 XT: no renderer
    19.2 s, paraLLEl-GS 26.8 s, native 23.7 s (it was 49.5 s). Per 1000 vblanks in the area: 13.4 s before, of
    which 5.5 s waiting for the GPU, which was mostly every pixel testing every primitive of its batch (now per
    tile) and the wait at each vblank (now two slots behind). The picture buffer is now in host-cached memory: the
    CPU read it from uncached memory, slowly, at every vblank with a window.
- **Sound needs the window**: the output opens with the window, so a headless run is silent. To capture what it
  plays without speakers: `SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=out.raw` (S16LE, stereo, 48 kHz).
- **Movies have their own player on the PC** (port/movie/movie_player.c) in place of the game's IPU player, whose
  decode thread, IPU DMA and vblank handler build packets at PS2 addresses. It splits the PSS file (port/movie/pss.c),
  decodes the video with Holyland's MPEG-2 decoder (port/movie/mpeg2.c, unchanged), converts it with the IPU's
  colour formula, uploads each picture to the frame buffer by a GIF IMAGE transfer and shows it for two vblanks; the
  sound is the same ADS PCM as the music. The game's movie.c sets a frame-mode 640x448 display for it (patch).
  So both renderers show it, and the native renderer will too.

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
- [x] Window (SDL3) with keyboard and gamepad (walking with the d-pad or keys needs the pressure report: 07:55)
- [x] Saves (memory card as a folder of files; save and load checked)
- [x] Native renderer (Vulkan 1.1 compute, no Granite), the default, checked against paraLLEl-GS (--compare-renderers)
- [x] Streamed music (ADS PCM through SDL3; port/audio/music_stream.c)
- [x] Sound effects (port/audio/se_player.c: the banks read directly, SPU ADPCM decoded and mixed; no envelopes or reverb)
- [x] In-game music (the BGM target: port/audio/bgm_player.c). Since the player walks (07:55) normal play starts it:
      the long walk logs the first area's two tracks (167,936 bytes at 24 kHz) set, "playing", then "stopped";
      not yet listened to by ear
- [x] Movies (own player: PSS demuxer, Holyland's MPEG-2 decoder, upload to the frame buffer, sound)
- [x] gcc build (linux-gcc): builds, runs into the first area with the same pictures as the clang build
- [x] Windows build: cross-built here with llvm-mingw and run under Wine into the first area (native renderer);
      not yet run on real Windows

## Next steps

1. **Reach more of the game in scripted runs.** A route out of the first area's start now exists (Checks, 09:45:
   found with `--trace-player` and sweeps of headings). Carrying it on the same way, to an enemy and the next area,
   would put the melee hit, the camera-shake event, enemies' attacks and other areas under ASan + UBSan and
   `--compare-renderers` (field 1). Each crash found tonight came from reaching new code.
2. **More PS2 byte offsets and 3-row matrix buffers.** Tonight's searches (raw `+ 0x` offsets from struct pointers,
   12-float or 48-byte buffers given to matrix functions) found and fixed five; other forms may remain (struct
   pointers stepped by PS2 sizes, unions read at PS2 offsets). The long ASan walk on new ground finds them.
3. Windows: run it on a real Windows machine (window, gamepad, sound, saves); look for more pointers kept in
   32-bit fields (see Known problems).
4. Sound: listen in a window (the effects' left and right and pitch, the area music now started by normal play);
   the timbres' envelopes (ADSR at bytes 0x16 and 0x18 of each 0x32-byte timbre) and reverb (SE_CMD_EFFECT).

## Sound effects: what the driver does (05:10)

Read from the IOP modules the game loads (dumped from a running game into a scratch folder, never committed). The
sound driver is From Software's: a dispatcher (`fsiopsdRegister`) and a synth module that kept its symbols. The
synth module is a thin layer over three Sony modules the game also loads: **libsd 2500, modhsyn 2500 (the CSL
synthesizer) and modsesq 2500 (the CSL sound-effect sequencer)**. Holyland has MIT versions of libsd and modhsyn
(2240), but its modhsyn leaves out the sound-effect message ports (port mode 1) that this game needs, and it has no
modsesq. Both Sony modules here are stripped (no symbols): modhsyn is about 47 KB of code, modsesq about 11 KB.

The SE target's commands (include/game/sound.h names → the synth module's functions → Sony's calls):

| Command | Game name | Synth module | Sony call |
|---|---|---|---|
| 0x100 / 0x200 | SE_CMD_INIT / – | synthInit / synthQuit | sceHSyn_Init, sceSESq_Init, timer |
| 0x400 | SE_CMD_SET_VOLUME | synthSetMasterVolume(u16) | |
| 0x500 / 0x600 | OUTPUT_ON / OFF | synthSystemStart / Stop | |
| 0x800 / 0x900 | DMA_WAIT / TRANSFER | synthVoiceTransStatus / synthVoiceTrans | sceSdVoiceTrans (bank samples into SPU RAM) |
| 0xA00 / 0xB00 | ALLOC_HEAP / DMA_STEP | synthGetIopPacketAddress / synthCopyFromPacket | |
| 0xC00 | SE_CMD_RESET | synthSwitchStereo(u16) | sceHSyn_SetOutputMode |
| 0x1100 | SE_CMD_QUEUE | synthCmdFlush → synthCmdExec | see below |
| 0x10000 | – | hsynHSynVoiceTrans | sceHSyn_VoiceTrans |
| 0x10100 | SET_CHANNEL | hsynHSynLoad(port, …) | sceHSyn_Load (the .hd bank on a port) |
| 0x10300 | STOP_GROUP | hsynHSynAllNoteOff | sceHSyn_AllNoteOff |
| 0x10400 / 0x10500 / 0x10600 | – | hsynHSynSetPriority / SetVoiceNum / SetVolume | |
| 0x10900 | – | hsynHSynGetChStat | sceHSyn_GetChStat |
| 0x10700 / 0x10800 | SEND / – | hsynSetReserveVoice / hsynCancelReserveVoice | sceHSyn_SetReservVoice |
| 0x10A00 | UNLOAD | hsynHSynUnload | sceHSyn_Unload |
| 0x20000 | BIND_BANK | sesqLoad | sceSESq_Load (the .sq sequences) |
| 0x20100 / 0x20200 | – | sesqPlay / sesqStop | sceSESq_SelectSeq, SeqPlaySwitch |
| 0x20500 / 0x20600 | – | sesqIsPlay / sesqSeqIsPlay | sceSESq_SeqIsInPlay |
| 0x20700 / 0x20A00 | UPDATE_STATUS / PORT_VOLUME | sesqGetSeqStat / sesqSetSeqMasterVolume | |
| 0x810200 | READ_STATUS | hsynHSynGetVoiceStat | |
| 0x411C00 | VOICES | hsynSetSurroundVolumePack | |
| 0x400700 / 0x400800 | – / EFFECT | synthSetReberb / synthReserveReberb | sceHSyn_SetEffectAttr |

SE_CMD_QUEUE (synthCmdExec): a count byte, then commands. **1 = play** (5 bytes: id0, id1, a, b, c):
`sesqPlay(c & 0xF, a, b, c >> 4)`, and the reply gets id0, id1 and sesqPlay's result (3 bytes, as
Se_ParseVoiceMap reads). **2 = stop** (2 bytes x, y): `sesqStop(y, x)`. **3 = volume** (2 bytes x, y):
`hsynHSynSetVolume(y, x)`. The banks are Sony HardSynth files: .hd (IECS "Vers"/"Head"/…), .bd (ADPCM samples,
moved into SPU RAM by SE_CMD_TRANSFER) and .sq (modsesq's "Sesq"/"Sesg" chunks).

## Sound effects: how the PC plays them (06:30)

Not by emulating Sony's modules: the stand-in (port/audio/sound_driver.c) does what the driver's commands come to,
and port/audio/se_player.c plays the sounds.

- **Banks.** SE_CMD_DMA_STEP copies each chunk the EE sent to the heap's buffer to where the game asked
  (the .hd and .sq files land in IOP RAM); SE_CMD_TRANSFER copies .bd samples from IOP RAM into a 2 MB SPU memory
  of the player's. SET_CHANNEL and BIND_BANK give each channel (0 = system sounds, 1 = the area's, 3 = another
  area set) its files' addresses.
- **Lookup** (port/audio/se_bank.c, as the game's own Bgm_Play and Bgm_FindTrack read the same Sony formats):
  .sq chunk → set → sequence → its events (delta time, 0x9n note-on: timbre, key, velocity; 1000 ticks a second,
  from the chunk) → .hd "Setb" set n → timbre list → the key's 0x32-byte entry → sample number → "Vagi" sample
  (offset in .bd, rate: 11025 or 22050 Hz here). Volume and pan: Bgm_Play's arithmetic, times velocity.
- **Playing.** SE_CMD_QUEUE's play starts the sequence on a free slot of the channel (32 a channel) and replies its
  number; stop fades it out over 128 samples. Each note is a line that starts at its time, decodes the SPU ADPCM
  as it goes, follows the blocks' loop flags, and is resampled to 48 kHz (linear). A sequence played with the
  repeat bit starts again when all its notes end. SE_CMD_UPDATE_STATUS replies each channel's playing slots, so
  the game sees sounds end. SE_CMD_VOICES sets each slot's left and right volume (Se_CalcVoiceParam: volume × cos
  and × sin of the pan, 45° being the middle) and pitch (0x100 = the sample's rate). Master and channel volumes
  (SE_CMD_SET_VOLUME, SE_CMD_PORT_VOLUME) apply.
- **Output.** The sound output now has two lines (port/include/port/audio_out.h): music (stream and movies) and
  effects, each an SDL audio stream bound to the same device, so stopping the music does not cut the effects.
  The effects are mixed once a vblank on the game's clock, about 0.1 s ahead at most.
- **Not done:** the timbres' envelopes (ADSR1 and ADSR2 at bytes 0x16 and 0x18 of each timbre; in the banks seen,
  185 of 211 timbres start at full volume at once and hold, 8 fade in), their other fields, reverb, the driver's
  reserve-voice and voice-status calls (answered as before). Left and right follow the game's arithmetic
  (SndCh_Update3D: a sound on the camera's right, view-space x, gets the second row, played on the right);
  nothing has been checked by ear.

## In-game music: how the PC plays it (06:55)

port/audio/bgm_player.c plays the BGM target. The game sets each port's track (BGM_CMD_SET_TRACK: port, IOP
buffer, bytes, rate, buffer size, right and left volume), has it loaded (APPLY_VOLUME, then waits for status 3),
then starts them all (RESUME) and waits for status 8 (finished). On the PS2 the IOP pulled the samples from EE
memory through an RPC back to the EE; on the PC the game's Bgm_SetTrackParam (patches/game/sound.patch) also
passes the samples' EE address in the request's last word, and the stand-in copies them at once (the game reuses
its buffer for the next port), bounds-checked with the new ee_bytes_from (port/platform/ee_address.c). The copy is
decoded as an SPU voice plays it (the ADPCM reader now in port/audio/spu_adpcm.c, shared with the sound effects) and
mixed on a third line of the sound output.

The first area has music: asked for (Snd_RequestMapBgmBank, as a map script would), it is a stereo pair of 12 s
tracks at 24 kHz (port 0 right, port 1 left) whose data ends without a loop, so the player reports it finished and
the game stops it, as the PS2's SPU would end it. Not known: which places' scripts ask for it in normal play.

## In-game music: what the BGM target is (06:00)

The game's "BGM" target (3) is not sequenced music: Bgm_Play reads the first note of a sequence in an area's
HardSynth bank (.sq), finds that note's sample (.hd → .bd), and SndBank_TransferStep sets it up on IOP port 0 and
the next one on port 1 (likely a left/right pair, each with its own volume and pan). The IOP driver then pulls the
sample (SPU ADPCM) from EE memory in chunks of up to 0x8000 bytes, by RPC back to the EE (Bgm_RpcCallback,
command 0x2040000: source offset, size, IOP address, port) and SIF DMA; GET_STATUS 3 means ready, 8 finished.
The stand-in answers 0 to BGM_CMD_INIT, so the game turns BGM off. From boot to the first area no track is ever
set up (the first area has none), so playing it needs an area with music to test against. On the PC,
BgmPort.data_addr (s32) would also have to hold a whole pointer.

## Fixed along the way (64-bit and undefined behaviour in the game code, all in patches/)

- `SndDrv_CallArgs` read 8 variadic words whatever the caller passed (leftover registers on the PS2): on the PC
  it takes an array padded with zeros.
- `Se_TransferBank` cut its source pointer to 32 bits (`(s32)se_sif_dma.src + size`).
- The packet layer chain (`GsPkt_CloseChain`, `GsPkt_Flush`) kept addresses as `(u32)(uptr)` pointers: now EE
  addresses (EE_WORD / EE_PTR).
- `Se_SendVoiceParams` pointed 160 voices before its array: on the PC it starts at the array.
- Three handlers called through pointers of another type (Timer_IntrHandler, Map_StreamUpdate,
  MenuDialog_DrawSprite) get wrappers of the right type.
- `Vram_ReleaseBlock`'s caller read the next VRAM block at a 16-byte stride (a VramBlock is 24 bytes on the PC):
  a global overflow and wrong VRAM bookkeeping in game.
- `ui_draw.c` converted negative floats to unsigned (undefined on the PC): now through s32, as the PS2 does.
- `option_list_pos` got 5 writes into 4 entries (a retail overrun into the next variable): 5 entries on the PC.
- Map area work buffers placed pointer-holding arrays at 4-byte boundaries: aligned to 8 on the PC.
- `Player_DrawArms` read `part_defs[0xFF]` before testing for 0xFF: it no longer reads past the array.
- `PauseMenu_HandleInput` copied the list's 7 positions into `pos[6]`, the 7th landing in `cursor` (found by
  the long ASan walk, on picking a pause-menu entry). That float's bits make the cursor negative while a submenu is
  open, which hides the help line, so the PC keeps it, written to `cursor` on purpose instead of past the array.
- **The player could not walk with the d-pad, the keys or `--press`** (only with a stick): the game puts the pad in
  pressure mode and walks and turns by each button's pressure, which the PC's libpad reported as 0. The report is now
  built by port_pad_report (port/platform/input.c, unit-tested): ID 0x79 once the game enters pressure mode, and
  0xFF for each held button in the DualShock 2's order. Earlier scripted walks stood still for this reason.
- **A crash once the player could walk** (in the long walk, near a talkable NPC): `Actor_UpdateAttachedColliders`
  gave `Enemy_GetAttachMatrix` a 3-row buffer (48 bytes) for the 4-row matrix it writes; on the PC the last row
  overwrote the caller's saved registers (SIGSEGV in Actor_UpdateCollision; ASan: stack-buffer-overflow). The PC's
  buffer holds the whole matrix, as the player's own caller of the same function does. Where the PS2's fourth row
  landed is not known (no symbols in the PS2 build to read its stack layout).
- The enemy draw (`enemy_list.c`) read `part_defs[0xFF]` and took `&parts[0xFF]` before testing for 0xFF (no part),
  as Player_DrawArms did: on the PC the test comes first. `Enemy_UpdateSfxTransform` stepped an `ActorBody *` by 8
  bytes to reach `effects[i]` (a pointer off the struct's alignment): `effects[i]` on the PC. Both found by the long
  ASan walk once the player could walk.
- **Native renderer: SCANMSK** (lines a primitive may not draw) was ignored. The game sets it to 3 (no odd line) in
  ScreenFx_DrawShift, which at the start of a frame copies the last frame, shifted by the camera's turn, onto the
  even lines before the 3D is drawn over it (a motion trail). The front end now passes it with each primitive
  (GsPrim.flags from bit 11) and raster.comp skips the masked lines; gs_front_test checks it.
- **Firing the gun crashed** (09:05, the first shot that hit a wall): the attack code (attack_handle.c) found a
  particle's emitter at the PS2's byte offsets (its `inst` at 0x90, `node` at 0x94, the instance's 4-byte
  emitter pointers at 0x210), which on the PC are other fields. It reads them by name on the PC, as
  attack_trace.c already did. In the default controls R3 raises the gun and fires it; the right stick swings a
  melee weapon (the player starts with the M1911).
- A search for other PS2 byte offsets into structs whose PC layout differs found two more: a melee hit's part
  lookup (`(u8 *)target + 0x4B4`, the actor's `part_defs` on the PS2; 0x4E0 on the PC) and the ray test's hit
  groups (`model + 0x40`, MdlRes's `meshes` on the PS2; 0x48 on the PC). Both use the fields on the PC.
- A search for other 3-row buffers given to 4-row matrix functions found one more: an enemy motion's camera-shake
  event composes its matrix into `f32 mtx[12]` (actor.c); 16 floats on the PC. No run has reached it yet (no
  enemy met), so it is checked only by reading and building.

## Known problems

- **`--compare-renderers` on field 0 while the camera moves: up to 15% of pixels off** (since the player walks).
  Not a drawing difference: the game scans out one circuit, interlaced in frame mode (PMODE 0x66, SMODE2 1), its
  registers the same on both vblanks of a game frame (it runs at 30 fps). The native renderer shows the buffer as
  drawn on both; paraLLEl-GS (force_progressive, anti_blur) mixes the previous field into the odd lines on field
  0. On field 1 the long walk compares at most 2.48% (one moving frame; the rest under 0.7%). The compare line now
  names the field; take field 1's numbers (`--dump-every 499` alternates fields; `--dump-from` picks a range).

- UBSan reports "misaligned address for type ScrVal" in the script interpreter (script.c, script_command.c): the
  scripts are packed bytes read through a 4-byte union, but each access reads a member at its own natural alignment
  (bytes at odd addresses, halves at even ones), as the PS2 itself needs. Harmless; left, as aligning the union
  differently would change the layouts that hold it.
- The movie's PS2 set-up (Movie_Init: sceMpeg callbacks, the vblank and DMA interrupt handlers) still casts functions
  to other types; the PC never runs it (its player is port/movie), so it is left as retail wrote it.
- **Windows has been tried only under Wine.** Cross-built with llvm-mingw 20260616 (the release CI uses, unpacked in
  a scratch folder) and SDL3's mingw files: it builds, its 11 unit tests pass under Wine, and it runs from boot into
  the first area with the native renderer (Wine's Vulkan on this machine's GPU). Fixed on the way: libmc's
  `fnmatch` (Windows has none: mc_name_matches in port/sdk/mc_path.c, unit-tested), `long` being 32 bits there
  (sdk/time.h's time_t, the GS registers in sdk/eeregs.h, sceGsSyncV's field), winmm not linked, and a texture
  table keeping a pointer's low 32 bits (Tex_SetTex0): that only worked because the Linux build is not
  position-independent and loads below 4 GB, while Windows loads the program at 0x140000000. Other such
  truncations may remain where the game keeps a pointer in a 32-bit field without EE_WORD; Linux will not show
  them. The Linux and Windows pictures at the same vblank differ a little (0.3% of bytes at the title, 9% in the
  area), most likely the C runtimes' float functions (sinf, cosf...) giving different last bits.
- gcc warns (-Wstringop-overflow) at core/mc.c's save block checksum write; the index cannot pass 0x401 in the
  1096-byte buffer, so it is a false positive and the game code is left alone.
- The host's libm is used, not PS2-exact float functions (Holyland has libm_ps2 to bring over if results differ).
- paraLLEl-GS prints Granite's [INFO] lines on start-up.

## Checks

- Out of the start (09:45): `--trace-player N` (new; logs the player's position) and two sweeps of headings found a
  route out of the first area's start: New Game presses, then `--press 5400:lup:700 --press 6200:lleft:240
  --press 6600:lup:1500 --press 8200:lup:1500` (left stick: walk, turn, walk). It climbs from (-2450, -1681, 7400)
  to (32, -216, -700), past stone walls and a corridor no earlier run reached. Under ASan + UBSan to vblank 10300
  (with three R3 presses, the gun): no report but the script interpreter's. `--compare-renderers` every 251st
  vblank: field 1 at most 3.67% (a moving frame), field 0 up to 13% (paraLLEl-GS's field mixing). Still no enemy.
  A third sweep from (32, -216, -700) (walk to 9200, turn left for 0 to 330 vblanks, walk 1500): a turn of 90
  reaches (500, -216, 700) on the same level; the rest stay or go back down. The scripts are in out/trace (local).
- The long walk again under ASan + UBSan (09:25) after the offset fixes, with a gun press at its end: 22,300
  vblanks, no report but the script interpreter's aligned-member ones.
- The gun (09:05): R3 to raise the M1911 in the first area and four shots: before the fix a SIGSEGV in
  Attack_Ricochet; after it the shots fire (the HUD's rounds go down) and the run under ASan + UBSan has no report.
- Sticks (08:55): `--press` now pushes the sticks too (lup, ldown, lleft, lright, rup, ...; input_test checks
  them, also under ASan + UBSan and gcc). In the first area the left stick turns and walks the player (pictures
  change 4 to 6 levels a 200 vblanks while walking). The right stick held for 100 vblanks changes nothing on screen:
  in control types 0 and 1 it is the attack stick (axes 8 to 11: Player_HandleMeleeInput's swing direction, and
  aiming a gun), not a look, and the walk had no attack ready.
- Save after walking, then load (08:50): turn and walk in the first area, save to slot 1 through the save menu
  (SAVEDATA 1, 0:11, the place), then a fresh run loads it from the title: the area comes back at the same spot and
  facing (mean difference 2.76 from the last picture before saving, against 13.89 from the area's start).
- The long walk with the player walking (08:40), 22,300 vblanks: under ASan + UBSan no ASan report and no UBSan
  report but the script interpreter's aligned-member ones (see Known problems), after the attach-matrix, enemy-draw
  and effects fixes (each found by an earlier pass of the same walk). `--compare-renderers` every 499th vblank: field
  1 at most 2.48%, field 0 up to 15.5% (paraLLEl-GS's field mixing, above). Khronos validation on a walk
  into the first area with the SCANMSK shader: no messages. gs_front_test checks SCANMSK; all 13 tests pass.
- Pad pressure (07:55): input_test checks the analog and pressure reports (clang, gcc, ASan + UBSan). Holding up
  after New Game now walks the player forward (pictures); turning then walking moves too. A walking route under ASan +
  UBSan: clean. The changed files compile for Windows (llvm-mingw, -Wall -Wextra, no warnings); clang-tidy
  (bugprone-*, clang-analyzer-*) on them: nothing on the new code (libpad's fixed Sony signatures and InfoMode's
  switch, older, left).
- Pause menu's other screens under ASan + UBSan (07:50): four routes from the first area (checked first with
  pictures from the normal build): EQUIPMENT (its slots and lists), DATABOOK (MAP, CREATURE, ITEM), the card screen
  (slot list, "no data" on an empty card) and OPTION, then quitting to the title. No report in any of them.
- Long ASan + UBSan walk (07:25): 22,300 vblanks (boot, New Game, the first area, the status menu and its ITEM
  screen several times): no ASan report; one UBSan report, the pause menu's write past `pos` (fixed above). After
  the fix, a short route (menu at 5500, ITEM at 5900) is clean under ASan + UBSan and gives the report again with the
  fix taken out; the 22,300-vblank walk's 88 pictures are byte-identical with and without it. The changed file
  compiles for Windows (llvm-mingw, -Wall, no warnings); clang-tidy-diff (bugprone-*, clang-analyzer-*) on the
  changed lines: no findings.
- Native renderer, long walk (07:15): `--compare-renderers` over the 22,300-vblank scripted walk (boot, New Game,
  the first area, the status menu and the quit prompt opened several times), every 500th vblank compared: in-game
  frames at most 0.26% of pixels off by more than 8, menu frames at most 0.69% (text edges, as before). The walk
  stays near the first area's start, so no new area or combat was compared.
- `PORTING:` notes (07:15): all 11 left in the patched game code were read again; each is handled by the PC
  layer or a patch (host0 archive path, heap in game RAM below 4 GB, SPR DMA, EE timer, display flip, VU1 entry
  offsets, inline asm as no-ops, UiSprite's texture kept as a 4-byte EE address so layout records stay 0x30 bytes).
  The packet allocator's note (nothing bounds a frame's packets) needs no change: a qword is 16 bytes on both, so
  the PC's packets are the PS2's size and the game's own budget holds. The notes stay in the read-only decomp.
- Unit tests (ctest, linux-clang): gs_swizzle (against paraLLEl-GS), gs_front, ads, pss, ee_address, ee_heap, vu0_macro, png, input, mc_path, se_bank, bgm_player, layout_check: all pass.
- Sound effects (06:30): se_bank_test builds small .sq and .hd files and checks the notes found, lookups that run off
  the files' ends or through bad offsets finding nothing, and ADPCM blocks decoded (filters, shift, clamping); it
  passes under ASan + UBSan. A run from boot into the first area (with a temporary probe, since removed): every
  sound the game asked for was found and started (system sounds on the title and menus; on entering the area two
  panned ambient sounds on channel 1 and a looping one on channel 0, which the game later stops); the mixed output
  has sounds of 0.06 to 1.7 s that fade out, at 1.5 to 4 kHz, not noise. clang-tidy (bugprone-*, clang-analyzer-*)
  on the new and changed audio files: one finding left, on the stand-in's older `arg` helper. Not checked by ear.
- Music: the title's 25 s captured through SDL's disk output: STA_TI.ADX starts 8.5 s in, no gap of 10 ms or more.
  The same run under ASan + UBSan is clean.
- Movies: New Game with the frames dumped shows the opening (cancelled by the scripted press) and the whole prologue,
  decoded cleanly, then the first area. Its sound captured in real time through SDL's disk output: no gap of 5 ms or
  more once reading ahead for the sound was added (before it, ~20 ms gaps every second or two). The pss unit test
  caught a pack header cut inside its stuffing bytes stepping past the buffer; fixed. Under ASan + UBSan both movies
  play with no memory errors, only the function-type reports (since fixed).
- Native renderer: `--compare-renderers` from boot through New Game into the first area (numbers above). Under
  ASan + UBSan (both renderers at once) the same run is clean apart from the function-type reports (since fixed). Under the
  Khronos validation layer (normal build, native renderer) the run into the first area gives no validation messages;
  it found the exit handlers closing the renderer after the layer had gone (fixed: registered after the renderers
  open). clang-tidy (bugprone-*, clang-analyzer-*) on the renderer's files: no findings left.
- Native renderer, menus (05:30): `--compare-renderers` through the first area's status menu (HP/MP, stats, the
  ITEM/EQUIPMENT/DATABOOK list): at most 0.64% of pixels off by more than 8, all on text edges; 23 pixels off by more
  than 16 and none by more than 32 (filter rounding, not a missing feature).
- Native renderer speed work (05:55): `--compare-renderers` through the menus gives the same numbers as before; the
  pipelined pictures (`--dump-frames`) are identical to the same-vblank ones on still scenes and differ only by the
  two-vblank delay on moving ones. Khronos validation with synchronization validation
  (`VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT`) into the first area: no messages.
  ASan + UBSan into the first area: no reports. clang-tidy on gs_vulkan.c and gs.c: only three "easily swappable
  parameters" findings on older helpers (dispatch, buffer_blocks, prim_box), left as they are.
- Dithering (06:00): 3,858 of 7.2 million primitives from boot to the status menu have DTHE set, all drawing to
  16-bit buffers. With it, `--compare-renderers` gives the same worst-case numbers; pixels exactly equal to
  paraLLEl-GS's go up in the in-game frames (4500, 4750, 6000) and down by about 2,400 in the status menu's
  blurred backdrop, where the two differ by one level (68.44% of all compared pixels equal before, 68.43% after).
- **The system's Vulkan validation layer crashes under ASan** (inside libSPIRV-Tools, from paraLLEl-GS's shader
  compile thread; not port code). Run the ASan build with `VK_LOADER_LAYERS_DISABLE='*validation*'`.
- clang-tidy (bugprone-*, clang-analyzer-*) on the new audio files: no findings; on the movie files, the widening
  findings fixed, three "easily swappable parameters" left (convert_line's planes, put_ad and put_tag's words). The project has no .clang-format;
  new files follow the existing style (4 spaces, 120 columns).
- ASan + UBSan build (linux-clang-asan): boot, title, New Game and 9200 vblanks of walking in the first area run
  clean apart from paraLLEl-GS's own UBSan reports (third party, left alone). Saves and loads under it (05:40): New
  Game → skip the prologue (START at 4300) → `--event 5000:10` (the save menu) → save to slot 1; then a new run with
  that card: the title starts on LOAD GAME → the slot list → SAVEDATA 1 (its HP, place and time) → "load complete"
  → the first area. No ASan or UBSan report in either run.
- Function-type casts (05:15): clang's `-Wcast-function-type-strict` over the game code listed 64 casts between
  incompatible function types; 54 now go through PC wrappers with the exact type (the pollers, the text lookups,
  the UI draw procedures, the motion-event handlers, two actor procedures, three script commands, the BGM RPC
  callback), and the 10 left are the movie's PS2-only set-up. The ASan + UBSan build then runs boot → New Game →
  the first area → the status menu (6500 vblanks, default renderer) with **no runtime error at all**. clang and gcc
  builds and the unit tests pass.
- gcc build (linux-gcc): builds after one fix (platform.h used <xmmintrin.h>, which under gcc pulls in the
  decomp's own stdlib.h; now the compiler's MXCSR builtins); its 10 tests pass (layout_check is clang-only); the
  New Game run into the first area gives the same comparison numbers as the clang build.
- Windows (06:35): cross-built (llvm-mingw, `-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64`), the 11
  unit tests pass under Wine; `citadel.exe` runs boot → New Game → the first area under Wine with `--renderer none`
  and with the native renderer (frames dumped and looked at). Every C file of the build compiles for the Windows
  target with no error (a syntax-only pass with the same flags).
- In-game music (06:55): bgm_player_test (tracks refused out of range; status idle → ready → playing → finished;
  a looping track playing on, its fade taking a second); se_bank_test also checks the ADPCM reader's loop, end and
  memory-end; ee_address_test checks ee_bytes_from. A run asking for the first area's music (temporary hook)
  plays both tracks to their end (the mixed output dumped and measured: two different channels, fading), the game
  then stopping them. clang-tidy: one finding fixed. The Windows build's three tests touched pass under Wine.
  Under ASan + UBSan the same run (7500 vblanks) found one more function-type call: answering the music driver's
  start-up makes the game start its RPC server thread, whose function had the wrong type for a thread entry; it
  now goes through a PC wrapper (patches/game/sound.patch), and the rerun has no report.
- Native renderer, save and load screens (07:05): `--compare-renderers` every 100 vblanks through the save menu
  (slot list, confirmation, writing) and, with that card, the title's LOAD GAME → slot list → SAVEDATA 1 (HP, MP,
  time, place) → the area: at most 0.28% of pixels off by more than 8, as on the other menus.
- Sound effects through SDL (06:35): a windowed run (SDL's offscreen video and disk audio drivers) to the title
  menu; the effects line's waveform (taken from an effects-only dump of the same presses) is found in the device's
  captured output over the title music (normalised correlation 0.58, against 0.008 elsewhere).
- Sound effects under ASan + UBSan (06:35): boot → New Game → 9320 vblanks with walking in the first area, sound
  effects playing: no report.
- CI (06:40): run 47811762343 on the Windows fixes passes: Linux (gcc, unit tests) and Windows (llvm-mingw on a
  Windows runner, SDL3, unit tests, `citadel.exe --help`).
- Not yet run: the program on real Windows.
