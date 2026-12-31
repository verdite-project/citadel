# Saves: the save slots and the quick saves

As Zeptar's (the Shadow Tower port's docs/SAVE_STATES.md, "Save slots"), in Citadel. A **save slot** is a playthrough: it
holds its quick saves and its save points' saves together, and everything saved goes to the current one.

- **F2** saves the game's progress anywhere in play, **F4** loads the slot's newest quick save from wherever the game is
  (movies and the game over screen too). A slot keeps the newest **three**: F2 writes the empty place or the oldest.
- **A save point** makes a new save each time, as many as wanted, or writes over one.
- Both are the game's own save image, the one the PS2 game writes to the memory card, so unlike a save state
  (docs/SAVE_STATES.md, F5/F7) they load in every build of Citadel. A quick save also has its exact state for the build that
  made it.

The current slot is kept in settings.json (`"save_slot"`). A slot becomes the current one when a save of it is loaded,
when a game is saved into it, and when a new game begins in it.

## The screens

They are the game's own load and save menus' (`MENU_LOAD_CARD`, `MENU_SAVE_CARD`), drawn with those menus' art and font,
so they open wherever the game opens those: the title, the game over screen, the status menu, a save point, the ending.

- **Load Game**: the slots, then the chosen one's saves in one list: the quick saves, newest first, then the save
  points', newest first, with the cursor on the newest of all. Beside the list: the save's picture, the place, HP, MP, the
  play time, cunes, the date, "New Game+" or "Exact moment" (a quick save whose state this build loads). In play it asks first,
  as the game's.
- **Save Game** at a save point: NEW SAVE, then the current slot's save points' saves. Writing over one asks. Left and right
  (or a click on the arrows) go to the other slots and to a new one. The quick saves are not in this list: only F2 writes
  them.
- **New Game**: with saves in any slot it asks which slot: a new one, or one of those, which then asks before its saves are
  deleted (they are, as the new game begins). With no saves anywhere it starts in slot 1, as before. New Game+ is the
  game's own and needs no choice: it is in the save made after the ending, and loading that goes on with it.
- **Delete** (the Item guide's key) removes a save or, in the slots' list, a whole slot, after a question.
- The mouse points, clicks, turns the wheel through the list, and its right button goes back (docs/CONTROLS.md).

A slot is called "Slot N". Another name can be written in its `slot.ini` (`name = `, up to 24 plain characters).

F1's menu has the slots too, as Zeptar's, under Gameplay's Saves heading:

- **Save Slot** chooses one of the slots, or a new one. Choosing alone changes nothing.
- **Quick Save** writes into the current slot, or into one without saves, which becomes the current one. It is dimmed for
  another playthrough's: its ring would lose a save.
- **Quick Load** loads the chosen slot's newest quick save, and makes that slot the current one.
- **Open Saves Folder**. A single save is chosen on the Load screen, not here.

`--card` gives the game's own memory card menus back (developers).

## The files

    <data folder>/saves/slot01/slot.ini                  its name, when it was made and last played
                              /quick/q0.staquick         the ring: q0 to q2
                              /quick/q0.stastate         its exact state
                              /saves/s0001.stasave       the save points' saves, numbered on
                              /.../<save>.automap        what was explored (docs/AUTOMAP.md)
                              /.../<number>.stathumb     its picture (256 by 144 at most)
    <data folder>/saves/mc0/                             the memory card of before, left as it is

`.staquick` and `.stasave` are one format (`port/platform/save_file.c`): a 40-byte header ("STAQUICK", versions, sizes, an
FNV-1a hash), an 84-byte PC block (when, the area, place, heading, HP, MP, cunes, play time, New Game+, a save point's
options; older files' is 56 bytes) and the 31,776-byte save image. Every file is written whole beside itself (`.part`) and then renamed. A
file whose hash is wrong is listed as "Damaged": it can be written over or deleted, not loaded.

**A save point's save is the memory card's**, byte for byte: the screen calls what the game's save menu calls
(`Save_WriteOptions`, `Save_StoreGame`) and writes that image. The card kept the options in a file of its own
(SYSTEMDATA); here each save point's save has them, and a load of one, from any screen, brings the options of the slot's
newest one back, as the card's load did. A quick load leaves the options alone.

## The saves of before

At the first start without slots, those of before are **copied** into slot 1 (`port/platform/save_import.c`): the memory card's
GAMEDATA files as save points' saves, dated by their files, with SYSTEMDATA's options; and the newest three of the quick slots
0 to 9 as the ring, with their exact states and maps. Nothing of before is changed or deleted, so an older build still
has it. An exact state still loads only in the build that made it: after an update the save image is used.

- Older quick saves than those three, and `quicksaves/history/`, are left where they are. `--quick-load FILE` loads one.
- The slot is made in `saves/importing` and renamed once whole. A start that finds that folder throws it away and
  begins again. `saves/imported` says it is done: deleting slot 1 later does not bring it back.
- A damaged file, or a card save that was cut off, is skipped (the log says so).

## What the player is told

Each request ends in a notice near the foot of the picture for 2.5 seconds (`port_overlay_notice`; logged too, so a
headless run's log has them), the keys' and the menu's rows alike:

- **Quick saved to Slot N** (or the slot's name), once the quick save's file is written (its exact state follows in the background).
- **Quick loaded Slot N** (**Save loaded**, a save point's): once its exact state is loaded; from the save
  image, once the player is back in play, with why not exactly: **(from the save: this build can't use its exact
  state)** after an update, **(from the save: it has no exact state)** when there is none beside it.
- Refused: **Can't quick save now: a menu, a message or an event is under way** (or **the player is dead**, or
  **not in play**: the title screen, a loading screen; or **a quick load is under way**), **Nothing to quick load:
  Slot N has no quick save**, and a failure's reason (**Quick save failed: the file could
  not be written**, **Can't quick load Slot N: the file is damaged (its hash does not match)**...).

- Waiting, and then done by itself (with `--card`): **The quick load waits until the memory card save is done** ("Where a load is
  taken", below).

The command line's requests that wait for the game (`--quick-save-at`, `--quick-load`) say nothing while they wait.

## Where a load is taken

Anywhere, at once: the startup screens, the movies, the title screen and its menus, the loading screens, play, menus,
messages, shops, events, the load and save screens, dying, the game over screen, the ending. A save (F2) is still taken only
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
- **The file is checked first** (its hash, size and chunks). An empty slot or a damaged file is refused at once and whatever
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

Each quick save also takes an exact save state beside it (`q<N>.stastate`, at the end of the same vblank). A
load in the build that made it uses that instead: everything comes back as it was, the enemies where they stood. In
another build (after an update) the state no longer loads, and the save image is loaded as above. A save removes
the old state first, so a state is never older than its image; a state older than its quick save is not used. A state
that turns out unreadable gives way to the image.

## How

- The screens are the patched game's `src/game/ui/save_screen.c` (in `patches/game/ui.patch`). They keep only slots' and rows'
  numbers and ask the port (`port/include/port/saves.h`) at each picture, so a save state taken with one open loads whatever
  the files are by then. The slots' files are `port/platform/save_slots.c`; the texts, English and Japanese,
  `port/platform/saves_text.c`.
- The quick saves' game side is the patched game's `src/game/core/quicksave.c` (in `patches/game/core.patch`), called once a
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

## Options and checks

- `--quick-save-at V[:SLOT],...` saves as soon as the game is in play from vblank V; `--quick-load [V:]SLOT|FILE,...`
  loads at vblank V, wherever the game is. SLOT is a save slot, 0 the current one; FILE a save's. `--save-slot N` makes
  N the current one.
- `tests/save_slots_test.c`: the file's format and its damages, the ring, the order, the slots, the import (cut off in the
  middle, done twice, its slot deleted), the pictures.
- `tools/quick_test.py --disc ISO` runs the walk plain, with a quick save (written; the pictures after it the same as
  the plain run's), with a load in play (exact: the state), loads from the title screen (exact), takes five quick
  saves in a row (the slot keeps the newest three, each with its state and picture) and loads one by its file (exact),
  and loads one with its state removed (the save image: the player back where saved).

## Where it differs from Zeptar's

- The screens are the game's own menus with its own art, on its side of the port, where Zeptar draws them over the picture.
- After a save the list stays open, as this game's own save menu does.
- The saves of before are brought in (Zeptar has none to bring).
- Renaming a slot is done in its `slot.ini`, not on the screen.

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
