# Quick saves

Holyland's quick saves (its port/platform/quicksave.c and game/quicksave.c), in Citadel: **F2** saves the game's
progress anywhere in play, **F4** loads it, in play or on the title screen. A quick save is the game's own save
image, the one a save point writes to the memory card, so unlike a save state (docs/SAVE_STATES.md, F5/F7) it loads
in every build of Citadel.

## What it keeps

Exactly what a save point's save keeps: the area, the player's place and heading, HP and MP, stats, items and
equipment, the play time; each map's flags, kills and the items lying in it; the bestiary; the merchant's stock.
Loading restarts the session from it as a card load does: the area is set up afresh, so its enemies are back where
the game puts them, as after loading a card save. The options and the memory card's saves are not touched.

Each quick save also takes an exact save state beside it (`quick<N>.stastate`, at the end of the same vblank). A
load in the build that made it uses that instead: everything comes back as it was, the enemies where they stood. In
another build (after an update) the state no longer loads, and the save image is loaded as above. A save removes
the old state first, so a state is never older than its image; a state older than its quick save is not used.

## How

- The game's side is the patched game's `src/game/core/quicksave.c` (in `patches/game/core.patch`), called once a
  frame by the main loop (in play) and the menu loop (the title screen), from `Quick_Frame`.
- Saving, in play only (the player there and alive, the HUD up, no menu or event): `Save_StoreGame` builds the image
  into the card's buffer; it is written out, and the buffer and the player data are put back as they were, so the
  game goes on exactly as without the save (the pictures after it are the same byte for byte).
- Loading: the file's hash and the image's chunk headers (each the same as the game's own) are checked first; then,
  as the title menu's card load ends (`Menu_UpdateExitFade`), `Save_ParseGameImage` and `Game_RequestLoadedGame`.
  The first frame of play after it checks where the player is against the file ("as saved", "a step from where it
  was saved": the game puts the player back to the unit, and may drop him onto the ground).
- A key's request the game cannot take within a second is dropped with a message (in the log: `[port] quick:`).

## The file

`<data folder>/quicksaves/quick<N>.staquick`: a 40-byte header ("STAQUICK", versions, sizes, an FNV-1a hash), a
56-byte PC block (when, the area, place, heading, HP, MP, cunes, play time) and the 31,776-byte save image. The
layout is in `port/platform/quicksave.c`; the PC block is packed by `port/platform/quick_info.c`.

## Options and checks

- `--quick-save-at V[:SLOT],...` saves as soon as the game is in play from vblank V; `--quick-load [V:]SLOT,...`
  loads as soon as the game can from vblank V. Slots 0 to 9; the keys use slot 0.
- `tools/quick_test.py --disc ISO` runs the walk plain, with a quick save (written; the pictures after it the same as
  the plain run's), with a load in play (exact: the state), loads from the title screen (exact), and again with the
  state removed (the save image: the player back where saved).

## Not yet (Holyland has them)

The quick save history, the live world of the two map slots, teleports, and choosing the slot in
a menu.
