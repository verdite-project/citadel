# Quick saves

Holyland's quick saves (its port/platform/quicksave.c and game/quicksave.c), in Citadel: **F2** saves the game's
progress anywhere in play, **F4** loads it from wherever the game is (movies and the game over screen too). A quick save is the game's own save
image, the one a save point writes to the memory card, so unlike a save state (docs/SAVE_STATES.md, F5/F7) it loads
in every build of Citadel.

F1's menu has them too, as Holyland's, under Gameplay's Quick Save heading: Quick Save Slot (the slot the keys and
the rows use, 0 to 9, kept in settings.json as `"quick_slot"`; each says the HP and play time it holds), Quick
Save, Quick Load (dimmed with the slot empty), Earlier Save (the history's saves, newest first, by how long ago; its
HP, MP and play time under the help) and Load Earlier Save. The rows ask, as the keys do; the game takes the
request once the menu closes.

## What the player is told

Each request ends in a notice near the foot of the picture for 2.5 seconds (`port_overlay_notice`; logged too, so a
headless run's log has them), the keys' and the menu's rows alike:

- **Quick saved to slot N**, once the quick save's file is written (its exact state follows in the background).
- **Quick loaded slot N** (or "the earlier save", a history file's): once its exact state is loaded; from the save
  image, once the player is back in play, with why not exactly: **(from the save: this build can't use its exact
  state)** after an update, **(from the save: it has no exact state)** when there is none beside it.
- Refused: **Can't quick save now: a menu, a message or an event is under way** (or **the player is dead**, or
  **not in play**: the title screen, a loading screen; or **a quick load is under way**), **Nothing to quick load:
  slot N is empty**, and a failure's reason (**Quick save failed: the file could
  not be written**, **Can't quick load slot N: the file is damaged (its hash does not match)**...).

- Waiting, and then done by itself: **The quick load waits until the memory card save is done** ("Where a load is
  taken", below).

The command line's requests that wait for the game (`--quick-save-at`, `--quick-load`) say nothing while they wait.

## Where a load is taken

Anywhere, at once: the startup screens, the movies, the title screen and its menus, the loading screens, play, menus,
messages, shops, events, the card screens, dying, the game over screen, the ending. A save (F2) is still taken only
in play.

- **An exact state** (the build that made the save) replaces the whole game at the next vblank, so where the game was
  does not matter. A movie playing then is let go of first (`port_movie_let_go`: its decoder, sound and picture), and
  so are the card files open for reading (`port_mc_let_go`).
- **The save image** is loaded by the game itself, as at the title. Most places are a loop of the game's own (a movie, a
  loading screen, a menu, a death) with no clean way out for a load, and in play a session restarted under its
  playing sounds, or while an area's sound bank still loads, can crash. So the port always puts the game back to
  its **start point** first: a state
  kept in memory from the run's first menu frame (77 MB, some 20 to 50 ms once at startup, 10 ms to go back to). Nothing of what was left (a fade, music, a dead player, a movie)
  can come along, since it was not there yet. The game's options and random numbers are carried over
  (`port_state_start_carries`).
- **The file is checked first** (its hash, size and chunks). An empty or damaged slot is refused at once and whatever
  was on goes on.

Two things wait, never refused or forgotten:

- **A memory card write.** From the save menu's first write (or format) until its last file is closed a load waits,
  with a notice, and is done 8 vblanks after: under a second in all (`port/include/port/memory_card.h`). F7 waits the same.
- **The program's start**, up to the game's first menu frame.

With `--renderer native`, which has no states, there is no start point: a playing movie is ended for the load, and
elsewhere it waits until the game is in play or on the title screen, with a notice saying so.

The rules are `port/platform/quick_load_rules.c`, tested without the disc (`tests/quick_load_rules_test.c`; the card's in
`tests/memory_card_test.c`). `tools/load_anywhere_test.py --disc ISO` asks for loads in each place by each route.

## What it keeps

Exactly what a save point's save keeps: the area, the player's place and heading, HP and MP, stats, items and
equipment, the play time; each map's flags, kills and the items lying in it; the bestiary; the merchant's stock.
Loading restarts the session from it as a card load does: the area is set up afresh, so its enemies are back where
the game puts them, as after loading a card save. The options and the memory card's saves are not touched.

Each quick save also takes an exact save state beside it (`quick<N>.stastate`, at the end of the same vblank). A
load in the build that made it uses that instead: everything comes back as it was, the enemies where they stood. In
another build (after an update) the state no longer loads, and the save image is loaded as above. A save removes
the old state first, so a state is never older than its image; a state older than its quick save is not used.

## The history

Each quick save to a slot is also kept as a file of its own in `<data folder>/quicksaves/history/`
(`history-<n>.staquick`, with a copy of its exact state beside it), so a quick save taken at a bad moment never
leaves the player with no way back. As Holyland's (`port/include/port/quick_history.h`): it keeps the newest three,
the newest of each of the last six ten-minute spans of play, and the last save in an area before a save in another
for the last four of those; at most 13 files, fewer in practice. Pressing F2 again and again replaces only the
newest few. A history file loads from the menu's Earlier Save rows, or with `--quick-load FILE`.

## How

- The game's side is the patched game's `src/game/core/quicksave.c` (in `patches/game/core.patch`), called once a
  frame by the main loop (in play) and the menu loop (the title screen), from `Quick_Frame`.
- Saving, in play only (the player there and alive, the HUD up, no menu or event): `Save_StoreGame` builds the image
  into the card's buffer; it is written out, and the buffer and the player data are put back as they were, so the
  game goes on exactly as without the save (the pictures after it are the same byte for byte).
- Loading ("Where a load is taken", above): the file's hash and the image's chunk headers (each the same as the game's own) are checked first; then,
  as the title menu's card load ends (`Menu_UpdateExitFade`), `Save_ParseGameImage` and `Game_RequestLoadedGame`.
  The first frame of play that knows the player's area again (the game sets it to 0 until it finds the floor under
  him) checks where the player is against the file ("as saved", "a step from where it
  was saved": the game puts the player back to the unit, and may drop him onto the ground).
- A key's save the game cannot take within a second is dropped with a notice (and in the log: `[port] quick:`). A load
  never is.

## The file

`<data folder>/quicksaves/quick<N>.staquick`: a 40-byte header ("STAQUICK", versions, sizes, an FNV-1a hash), a
56-byte PC block (when, the area, place, heading, HP, MP, cunes, play time) and the 31,776-byte save image. The
layout is in `port/platform/quicksave.c`; the PC block is packed by `port/platform/quick_info.c`.

## Options and checks

- `--quick-save-at V[:SLOT],...` saves as soon as the game is in play from vblank V; `--quick-load [V:]SLOT,...`
  loads at vblank V, wherever the game is. Slots 0 to 9; the keys use the menu's Quick Save Slot (0 unless changed).
- `tools/quick_test.py --disc ISO` runs the walk plain, with a quick save (written; the pictures after it the same as
  the plain run's), with a load in play (exact: the state), loads from the title screen (exact), takes five quick
  saves in a row (the history keeps the newest three, each with its state) and loads the history's newest (exact),
  and loads the slot with its state removed (the save image: the player back where saved).

## Not yet (Holyland has them)

The live world of the two map slots (KF4's; STA's areas may need their own), teleports, and choosing the slot or
a history save in a menu (with the player menu, backlog 13).

## Loading in a dead end

Nine areas (13, 42, 51, 82, 101, 122, 131, 132, 150) load no other: none of their floors names one. The game counts on
the area the player came from still being in its other slot. A save image only names the area he is in, so a load from
it (another build's save, or no exact state) left him with holes where the ways out are. After a load or a teleport into
one, `Quick_LoadWayBack` loads the area that leads there with the game's own `Map_LoadArea`, placed by that area's link
table. An exact state holds both areas and needs none of this, unless it was itself taken after such a load.

## Teleport (developers)

As Holyland's (its port/include/port/teleport.h): the player put at any map's start, keeping the game's progress.
It is a quick load of the game as it is now with the map changed: the session restarts on that map as a load does,
and the game puts the player at the map's own start (`Player_LoadStartPos`, where `--start-area`'s new game begins).
`--teleport [V:]MAP` asks for it at vblank V (0 by default), taken once the player is in control; the Shift+F1
developer menu's Game tab has a Teleport row (a map, then Go). The log says when it is taken and where the player
arrived ("teleport: in map 22 at its start (-2624, -946, -16999)"). The maps are the 28 map files on the disc a
session can start in (10 to 92; `port_teleport_map`).

Where it differs from Holyland's: only a map's start (Holyland also offers the map's items and its largest floors,
read from the map files; STA's map files are not read by the port yet), and the maps are a list found by trying
them (Holyland reads the disc's). Each of the 28 starts a session on its own (`--start-area`); a dead end also gets the
area before it (above).
