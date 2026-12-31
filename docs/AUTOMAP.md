# Automap

`--automap` (settings.json `"automap": {"enabled": true}`, the player menu's Interface > Automap) draws a map of where
the player has been, from the world's own floors and walls, that fills in with what the player sees. Off by default.
Begun as Holyland's automap; the drawing, the sight and the full map have been Citadel's own since 2026-12-22. It only
reads the game's state: on or off, the game plays the same.

- **The minimap**: the part of the map about the player, in a corner, while in play (hidden in menus and loads). It
  moves and turns with every picture, those between the game's frames too. Its corner, size (a share of the picture's
  height), reach (game units from the player to its edge), opacity and the place's name along its foot are settings
  (`"minimap"`, `"corner"` 0 to 3, `"size"` 10 to 45, `"zoom"` 20 to 120 hundreds, `"opacity"` 20 to 100, `"name"`).
- **The full map** (M, the `automap` binding), the game held under it: one named place at a time, whole (see "One map a
  place"), the player's own first.

  | | Mouse and keyboard | Controller |
  | --- | --- | --- |
  | Move | drag, arrows, WASD | either stick, D-pad |
  | Zoom | wheel (about the pointer), + and - | RT, LT |
  | The level above, below | Page Up, Page Down, Shift+wheel | RB, LB |
  | All of it | right click | click a stick |
  | Through a way into another place | click it | A, the one lit (nearest the middle) |
  | The place before | Backspace, or its button | B |
  | The player's own place and level | Home, or its button | Y |
  | The other places in turn | Tab, Shift+Tab | X |
  | Close | M, Esc, Backspace on the own place | B on the own place |

  F1 closes it and opens the player menu. There is no controller button for opening it by default (`bindings`).
- The floors at the player's height are bright, with a lighter rim along the walls and ice blue lines where a wall
  stands; from 300 to 700 units above or below they dim to the greys of another level. A floor that ends without a
  wall (a drop) has a fainter line. The arrow is the player. -z is up and -x is right, as the
  game's world is handed (with +x on the right the map would be its mirror image: `map_right`).
- **What is seen**: the floor out to 3000 units, to the first wall or closed door, up and down slopes and steps, and
  a floor up to 600 below a ledge. Never one overhead. The edge of what was seen is soft.
- **Walls that break** are drawn as any other wall while they stand, and nothing past them is seen: that they break is
  for the player to find, with every cheat on too. Broken, they are gone from the map. What an older map had seen
  through one is forgotten once, as its area is next visited.
- **Names**: on the full map, point at a sign with the mouse: an item's name, what a container holds, remains searched or
  not, a mechanism used or not, a door open or locked, where a way leads, and whether it is above or below the level
  looked at. Items and contents only show at all with the items cheat. In Japanese an item is "Item" (the font has no
  such letters).
- **Places used**: where the player has saved, traded, healed or repaired. Those not used yet only with a cheat,
  fainter and with the same names: with `"cheat_reveal"` all of them, with `"cheat_mechanisms"` those the player has
  seen the floor of.
- **People**: those who live at peace, where they are now, on any map without a cheat, but only over a floor the player
  has seen: a speech bubble for someone who has something to say now ("Someone to talk to"), a figure for someone who
  has not ("Someone"). No name. One who has been attacked and fights back is an enemy from then on, and so is gone from
  the map without that cheat.
- **Messages**: what is there to be read (writing or a drawing on a wall, a tablet), on any map without a cheat, once the
  floor before it has been seen: a small page, named "Message". What it says is not told. It looks the same once read. Not what only
  says a line as it is used: a door that is locked, a lever, a body.
- **Ways into other places**: a hollow sea-blue diamond on the full map where the floor goes on into another place, with
  that place's name; it lights under the mouse and a click goes there. One to a place not explored yet is fainter, says
  "???" and cannot be clicked, and shows once the floor at the crossing was seen. (With `"cheat_reveal"` all are known.)
- **What would give the game away is a cheat, each off by default**, in the player menu: `"cheat_items"` (items lying
  there, remains to search, things that hold an item), `"cheat_mechanisms"` (doors, which have a sign of their own,
  levers and whatever else the player works by hand or with an item to move something; not what is for show, such as
  grass that rustles), `"cheat_enemies"` (below) and `"cheat_reveal"` (every area of the game, been there or not,
  drawn whole, a map a place; what was really seen is kept apart, and nothing else shows once it is off
  again). The first three show where the map does: with that one everywhere, without it only where the player has been.
  For test pictures: `--automap-cheats items,mechanisms,enemies,reveal`.
- **Enemies** (`"cheat_enemies"`): the living ones as they move, red triangles, named as the game's own book of creatures
  names them, those hidden or waiting in ambush too; gone as they die. And the places they come from: each lets out a
  set number in a whole game, and while none of them is about and some are left there is a red ring, with the name of
  what comes there (always the same creature) and "not here now (up to 2 more)". No ring: that place is cleared. Rings show in areas not loaded now too.
- **Names**: in English (`port_book_text`), the parts of the world are named as the
  game's own book of places names them, by the area's number over ten. In Japanese the overlays' font cannot draw them,
  and the map says "Area 22".
- **Kept with the saves**: what was explored of every area is in the data folder's `automap/live.bin` (written 5
  seconds after it changes, and at the end), and beside each save of a save slot (`<save>.automap`,
  docs/QUICK_SAVES.md; with `--card`, with each memory card save: `automap/card<port>_<slot>.bin`). Loading one of those brings its map
  back; a save made with the automap off has none, and the map stays as it is. A new game starts with nothing
  explored. A run's first use of the files decides: a new game or a load first, and live.bin is not read (it was the
  last run's).
- **Shapes**: `automap/shapes/area_NN.bin` keeps each visited area's floors and walls, so that the full map can draw
  areas explored in an earlier run. They are read from the player's own disc as the player comes there and can be
  deleted: an area then shows again once visited. (So areas explored before 2026-12-22 show on the full map once
  visited again; what was seen of them is kept.)

## One map a place

The areas of the game lie over and through one another, and the tables that join them do not agree with each other all
the way round. The names do cut it up well: each of the 42 areas belongs to one of the 15 places of the game's own book
(its number over ten), and within every place the tables join all its areas and agree. So a map is a place
(`port/ui/automap_places.cpp`), with and without cheats: the full map shows all of one and nothing of any other, and its
signs are that place's only.

- The places are in the book's order, "3 of 15" beside the name; without `"cheat_reveal"` only those explored are there,
  and counted.
- The tables' links are taken both ways round (some lead one way only), and an area known but not explored still joins
  the two beside it. If nothing known joins two parts of a place, each has a map of its own under the same name.
- It opens with all of the place in the box, at the player's level; another place at the level most of it lies at.
- **Going from place to place** is as in Holyland's and Zeptar's map browsers. A way clicked opens its place where one
  comes in, at that level, the way back lit for two seconds; no arrow, as the player is not there. The places left are a
  history (32 of them): Back shows the one before as it was left, also after Tab; Home the player's own at once. A way
  back into the player's own place is home. Closing the map, or the player coming into another place under it, goes home too.
- A click takes the way within 18 dp of it, whatever other sign is nearer (many a way has a door in it), one of the level
  looked at before one of another. A press that moves 5 dp or more is a drag, also when it begins on a way.
- **Where a way is** (`automap_crossings`): an edge of an area's floor where the other area's, put where the table says, goes on at the
  same height. Each of the 16 links between places has one such crossing, all of them floor to walk on: no drop, lift or
  warp among them (what those do inside a place needs no way). With every area known that is 32 signs, and each has its
  way back on the other side. One of the 16 the game itself leads only one way (its table has no way back, and coming
  farther in unloads the place it was come from): the sign on its far side says "From ..., one way". Another area's table
  is empty as well, but there the area come from stays loaded, and one walks back. No two crossings of a place are nearer than
  1378 units. One more link in the tables, to an area 0 that is not there, is left out.
- Without cheats, what lies past a floor's edge is known only from the area beyond, so those that an explored area leads
  to are read off the disc too: their shapes only, in memory, never drawn or named.
- **The minimap** shows the player's place, and of another only the stretch past a crossing, 1800 units and fading, at
  0.6 of its strength, without signs, if that place is on the map. As the player crosses over the two change
  places in 0.4 seconds.

## How

- `work/src/game/ui/automap.c` (PC-only, in ui.patch): `Automap_Poll`, from `Hud_DrawMain` each game frame while the
  automap is on. As the player comes into an area not built yet (`player_map_area`), or a script has taken away or put
  back a part of it (`MapPartState.collidable`), it walks the area's own collision mesh as `Coll_QueryMapCells` does
  and hands over the floor triangles (`CollMeshVertex.kind` 2) and walls (1) in the area's own frame (the world less
  `MapObjArea.offset`), and the area's link table: `MapSys.links`, each area it leads to and where that one's frame
  lies in this one's, as `Map_LoadArea` places it. Each game frame, the player's place and yaw; every 10, the markers
  and the walls of the solid objects near the player as they stand (a closed door's leaves).
  - A mechanism (`Automap_IsMechanism`) is a solid `MAP_OBJ_TRIGGER`, an object an item is used on, or one whose script
    for the use button moves an object, a part or the player. The script is read, not run: the labels of
    `MapObjEntry.id` (`id % 100 + 400`) and those they call. `MAP_OBJ_SWING_TRIGGER` is grass and branches.
    A wall that breaks is never one, not even with a script of its own.
  - A door (`Automap_IsDoorScript`, `Automap_MeasureDoor`) is a mechanism whose script for the use button plays motions
    of its own object and moves no other but by that one's own event (a lever moves what it works too), and that
    closed fills a passage (`port_automap_fills_passage`): flat, at least 320 wide and 260 high. The least of the game's
    doors is 350 by 280; that is less than a wall that breaks, whose limits these once were (`BREAKABLE_WIDE`). The
    leaves of a wide gate play one another's motions: they are a door each when they fill the passage together, each
    is worked by hand itself, and a lever's other is not. It is measured as it stands closed, on a copy of its model at
    the beginning of the motion that opens it, so one that stands open as its area is come into, or a gate opened for
    good, is a door all the same. In all 42 areas that is 228 of the 298 mechanisms; the other 70 are levers,
    pedestals, basins, lamps, what calls a lift, and the like: a picture of each kind was looked at,
    but for two that have no model to see. Two with a door's script stay
    mechanisms: they are as deep as they are wide and look like the wall about them. Some of the doors
    look like the wall about them until they open, and nothing in the data tells those from the rest: so doors stay
    behind the cheat.
    It is open when nothing of it is met through its middle at half its height (checked every 10 frames; it shuts
    itself again behind the player), and locked when an item opens it and none of the saved flags its script asks after
    is set: of a byte that keeps several doors' locks only its own bits, which are what the item's script sets, and of a
    gate's leaf only its own lock (`Automap_DoorIsLocked`). Which item is not said. A door that is shut for another
    reason is only "Door".
  - Something to read (`Automap_IsMessage`) is a `MAP_OBJ_STATIC` with a script for the use button and for nothing else,
    which shows a line of its area's own (`MapCmd_ShowMapMessage`, 1000 and up) or a picture over the screen
    (`MapCmd_RunAction` 9, `MapSheet_Open`) and has no command but those that takes (closing the box, waiting, the busy
    count; `port_automap_to_read`): one command more and it is not. It shows while it is visible and can be
    used. 24 show a line and 13 a picture; every one that a run can be begun near was looked at, and is writing or a
    drawing to be seen. No other command of the maps' scripts shows something to read, and the other two scripts that
    show a picture belong to no object. Left out: one that
    says a line heard all over the game (a body), four that move as they are used and then say one of their own
    (mechanisms), and everything that is locked, wants something or gives something. The floor it is read
    from is the nearest one at its height within three cells (`automap_seen_before`): it may be set in the wall.
  - Actors (`Automap_Actors`), each game frame: those of the areas loaded that are spawned, not removed and not dead
    (`ActorBody.dead`, `EnemyState.dying`). Nothing in an actor's data says that it is a person, so `automap_people`
    lists them, by creature and for some by place, from reading every creature's script: a new one would be an enemy,
    which shows less, not more. Whether a person has something to say is read as `Event_CheckTrigger` reads it
    (`talkable` and `alt_events`, which their scripts turn on and off). One has turned on the player when it was hit
    (`hits_taken`, remembered while it lives) or its script has let go of the peace it keeps (`immovable`); the ones
    with no attack never do. A person hidden, faded out or not drawn (`busy`) is not handed over at all.
  - The places enemies come from: `Automap_Spawns` hands over an area's as it is built, less the people's.
    `Automap_SpawnsNow`, with the markers, reads for every area known how many are left (the most it lets out less
    `MapState_GetCounter`, which the save keeps and which counts the killed only, not one that vanished for being far
    away) and, of the loaded ones, whether one is out (`MapObjArea.spawn_states`; one lying dead still is). Of 587
    places, 417 let out one, 99 two, 56 three, 13 four, one five. The last one says 16, which the counter of four bits
    never reaches: it can never be cleared, and has no ring (`SPAWN_COUNT_MOST`). A place some script holds back has
    its ring although nothing comes until then.
  - A wall that breaks (`Automap_FindBreakables`) is a solid `MAP_OBJ_BREAKABLE` at least 390 wide and 340 high, flat,
    with no floor on top; it is given to the plan as `port_automap_build_breakable` while it stands.
- **The areas not loaded** (`work/src/game/ui/automap_disc.c`, PC-only, in ui.patch). With "Whole Map" on every area of
  the game is read off the player's disc, those the player's area leads to first; with only the items or mechanisms
  cheat, the areas seen; with none, those too, for the messages in them (their shapes are left as they are), and those of other
  places they lead to, for where the ways are. All 42 map
  files are there about half a second after play begins, or after the cheat is turned on, also while the full map holds the game (`port_automap_held_poll`).
  - `port/platform/automap_disc.c` reads the files on a thread of its own, through its own handle on the image and its own
    reader of the archive (`port/platform/arc_file.c`): the game's drive, its loader and their timing know nothing of it.
  - The game's own functions then make the area of the file, in the host's memory: its model, its objects, its script. They
    set it up from what the save keeps, as they would on coming there: items taken, things searched, places cleared, doors
    left open. The labels its script starts with are run with only the commands that place and hide things in that area
    let through (`Disc_Command`); whatever of the game's they use is put back after each step. The same code as for a
    loaded area then reads the shape, markers, places and spawns from it (`automap_area.h`), so both agree. It
    is let go of again at once: only what the map draws is kept.
  - At most 1.5 ms of it is begun a game frame; the longest single step (the largest area's shape) takes 3 to 4 ms.
  - An area is read again when what its signs were read from changes (`Disc_State`: its saved flags and counts, the
    flags its doors ask after), no more often than every 3 seconds, and after a load of another save.
  - An area not visited is never in the fog's files, nor does it get a shape file.
- **Places not used yet** (`Automap_FindPlaces`): the objects whose script, by any of their events, asks for one of the
  menus of `MapCmd_RequestEvent`. Read, not run, as for the mechanisms. All of the game's requests are in such scripts.
- `port/platform/automap.c`:
  - the plan, 100 units a cell with up to four floors one over another: the fog only (a bit a floor a cell);
  - sight (`plan_see`), as the player moves 20 units or a door moves: 256 rays along the floor in steps of 50, each
    against the walls of the cells it crosses, at 160 units over the floor. 0.06 to 0.23 ms;
  - the player as a picture shows it (`port_automap_player_shown`): its places at the last game frames, mixed for the
    picture's time 4 vblanks back, where the 3D is; with instant mouse look turned to the hand as the view is. The actors
    are kept with each place and move the same way (`port_automap_actors_shown`).
- `port/ui/automap_chart.cpp`: the drawing, no RmlUi and no game. `AreaChart::build`, once an area, on a thread of its
  own (1 to 19 ms): the edges of the floor triangles with no floor beyond (a wall's line or a drop's), the walls
  standing on a floor that runs on behind them, and the rim (small pieces of floor, each corner as light as it is near
  a wall). `chart_mesh`: the triangles of the areas about a place, the farthest in height first.
- `port/ui/automap_view.cpp`: the elements. A map's triangles are made again when the fog, the height (in steps of
  25), the scale or the settings change, or the player nears the edge of what they cover; every other picture only
  moves them, the arrow and the creatures' signs (`AutomapView::follow`, from `port_overlay_draw_again` too).
  - With every area shown the full map has half a million triangles, too many to send with each picture. It is made on a
    thread, drawn into a texture a part with each picture (`MapPicture::Still`, `ui::TextureDrawing`), and each picture
    draws that; while it zooms the last one is stretched. The minimap leaves out what is more than 1650 above or below the
    player in other areas, so that the areas over and under do not cover it with lines.
- Places used: `MapCmd_RequestEvent` (script.patch) tells `port_automap_place_used` which menu a map's script asks for.
- Ways: when the player's area changes and the one left is still loaded and still, `port_automap_crossed` gets the
  player's place in each area's frame. Taken only when that is a step from where the player was last seen there (a
  load or a warp is not a way).
- `port/platform/automap_files.c`: the files. The fog's bytes are version 3 (2 had no places, 1 no ways; both are
  still read); an area whose floors changed since moves its fog to the new cells. The shapes are version 2, with the
  places enemies come from (1 is still read: no rings there until the area is visited again).
- `--debug-at automap@V` opens or closes the full map without holding the game; `map-in`, `map-out`, `map-up`,
  `map-down`, `map-fit`, `map-next`, `map-go`, `map-back` and `map-home` press its inputs; `map-point` moves the mouse
  to the sign nearest the middle, `map-way` to the nearest way, `map-reveal`
  turns "Whole Map" on or off, and `map-dump` logs all that is known of each area (to compare one read off the disc with
  the same loaded). `STA_OVERLAY_LOG=FILE` writes a line for each picture: its
  time, whether the overlays were laid out or drawn again, their microseconds, and a number that changes with them.

## Why it was slow

Until 2026-12-22 the overlays were laid out only with a vblank's own picture (`port_window_present`). Above 30 pictures
a second every picture is timed on one clock (docs/PACING.md), and by the time a vblank's own is due it has mostly been
taken as a picture between, which drew the overlays as last laid out. So the map, and the stats' panel and notices with
it, changed a few times a second whatever the picture rate. `port_window_present_later` now lays them out once a
vblank, and the pictures between move the map.

The quick save in area 22, walking and turning, hidden window, `STA_OVERLAY_LOG`:

| | Pictures a second | The map changed | Longest between changes | Its share of the game's thread |
| --- | --- | --- | --- | --- |
| `--frame-rate 240`, before | 240 | 2 a second | 1467 ms | 0.2% |
| after | 240 | 240 a second | 6 ms | 0.9% |
| `--frame-rate screen --vsync`, before | 240 | 8 a second | 450 ms | 0.2% |
| after | 240 | 240 a second | 8.5 ms | 0.9% |
| `--frame-rate 60`, before | not drawn at all in this run | | | |
| after | 60 | 60 a second | 18 ms | 0.5% |

The heaviest found (area 61 whole, every cheat on, two runs at once): a picture's median 0.09 ms, 99 in 100 under
0.8 ms, of a 240 Hz picture's 4.2.

## Text that jittered

Until 2026-12-23 the overlays' text (the area's name on the minimap, the numbers of the extended stats, notices) now
and then lost its last letters, or all of them, for a picture, off and on: it looked as if it changed size. What RmlUi
gave and what the port recorded was right. SDL's Vulkan renderer writes each picture's vertices into the same buffer,
though the picture before may still wait for the GPU or the screen, so that one was drawn with its successor's. That
shows only when the number of triangles changed between the two (the map made again: the player's height, ground newly
seen, a sign more or less), and only in what is drawn after the map: the text. It needs a picture still waiting when the
next is made, so it came and went with the load and VSync.

The window now begins each picture with a few unseen flushes that bring SDL to a buffer none of its last pictures used
(`port/include/port/vertex_slots.h`, with a model of SDL's buffers in `tests/vertex_slots_test.c`).

`STA_OVERLAY_CHECK=FILE` (developers, with `STA_HIDDEN_WINDOW=1`: the window then shows no overlays) draws each
picture's overlays into a texture, reads the text's places 48 pictures at a time, draws the same recordings again with
the GPU idle, and writes a line for each picture (`port/ui/overlay_check.hpp`): the fifth number is how many pixels of
its letters the GPU got wrong. `STA_OVERLAY_CHECK_PICTURES=FOLDER` keeps both pictures of each wrong text.

The quick save in area 40 at 2560x1440, `--frame-rate screen --vsync` at 240 Hz, every cheat and the extended stats on:

| | Pictures | With letters wrong |
| --- | --- | --- |
| walking and turning, before | 5472 | 30 |
| after | 5232 | 0 |
| walking and attacking, before | 6624 | 31 |
| after | 6576 | 0 |

The unseen flushes take 0.04 ms of a 240 Hz picture's 4.2; the pictures come as evenly as before.

## Limits

- `MapPart.area_link` parts are wide stretches of floor that load the next area, not doorways: nothing in the data says
  where a doorway is. The link table does say where the next area lies, exactly, which is why areas can be joined.
- Doors are signs, not
  drawn as walls.
- Things that move on the map are not: platforms and boats that are objects rather than parts of the area.
- No hazard floors: STA's floor types (`CollMeshVertex.type`) are not named yet.
- No turning minimap, no notes or pins.

- Someone out over water shows only within 300 units of ground that was seen, so not all the way along.
- An enemy that has walked over ground not seen yet has neither its triangle nor a ring at the place it came from.

- With "Whole Map", an area whose script takes parts of it away by where the player stands in it shows them all until the
  player is there. Its people are not shown while it is not loaded.
- On a place with several floors one over another the ones not looked at are dimmed, not hidden.

## Checked (2026-12-30: every area)

- Read off the disc against loaded, a new game begun in each of the 42 areas (`map-dump`): triangles, links, items,
  mechanisms, doors, places and spawns are the same in 35. In areas 70 and 71 the live one has two or three triangles
  fewer: a part its script takes away once the player is there. In areas 42 and 91 one enemy had died in the live run. In 81
  one item is not offered to a player who holds it. Areas 52, 121 and 132 could not be compared: a new game begun there
  never comes into play. A played save, teleported to 17
  areas: the same but for those parts.
- The state after a load: a new game with every area known, then a quick save of a played game loaded: all 42 areas'
  signs as in a run that began with that save.
- The game is the same with it: 2400 vblanks from a quick save with walking, the automap off, and on with every cheat:
  all 1.1 GB sent to the GS (`--record-gs`) byte for byte the same. With no cheat, the fog's and shapes' files are byte for
  byte those of the build before; with cheats the same floor is seen.
- The overlays' time a picture at 60 Hz, 1280x960, every cheat on:

  | | Median | 99 in 100 |
  | --- | --- | --- |
  | minimap, walking | 0.3 ms | 1.7 ms |
  | full map, all of it, zoomed in and out | 0.2 ms | 1.8 ms |
  | minimap, no cheat | 0.1 ms | 1.0 ms |

- Messages: 23 of the 24 stood before in the game (the last is in area 52): each is writing on a wall or a stone. Marked
  the same from the disc and loaded. With no cheat one beside a floor seen shows, its area loaded or not, and one of the
  same area whose floor was not seen does not. 1300 vblanks with the automap off, on, and on with every cheat, a
  message read among them: `--record-gs` byte for byte the same, and with no cheat the fog's and shapes' files as before.

## Checked (2026-12-30: a map a place, doors, pictures to read)

- All 15 places looked at with every cheat on. Of the 16 links between places each has one crossing: 32 signs, each with
  its way back; one can be walked one way only and says so on its far side. None is a drop, a lift or a warp.
- A played save with no cheat and with every cheat: the name under the mouse, a click, back, home, Tab; "???" at a
  crossing seen into a place not explored. The mouse, a drag begun on a sign, the keys and a pad's buttons with events
  made inside a hidden window (a temporary build), not with a real mouse or controller.
- The minimap over a crossing, the player moved over it in short steps (not walked): no jump and no flicker.
- Doors: a door opened in a run says so; a quick save made with it open and loaded again: a door still. Read off the disc
  against loaded again, a new game begun in each area: as before, and the doors and what is locked the same in all 39
  that come into play.
- What shows a picture: 12 of the 13 stood before in the game (the last is in area 52), each a drawing on a wall; all 37
  messages have a floor near enough to be seen from.
- `--record-gs` with the automap off, on, and on with every cheat: the same.

## Checked (2026-12-23: doors, people, enemies)

- Doors: above; one opened in a run (its sign changed, and back as it shut), and the area it was reported in.
- People in seven areas, in pictures; one shot at: gone without the cheat, an enemy with it.
- Enemies shot in two runs (a temporary build that aimed for the player and kept both sides' health where it was
  wanted; the deaths the game's own): each death took one off its place's count, the ring came once the body was gone,
  and none came at the place that lets out only one.

## Checked (2026-12-22)

- The game is the same with it: 3000 vblanks from a quick save with walking and turning, the build before, this one
  with the automap off and on: all 1.13 GB sent to the GS (`--record-gs`) byte for byte the same, and the player's path.
- The charts of 27 areas built from their shape files, and pictures of several looked at.
- The full map's mouse, keys and stick with SDL events made inside a hidden window (a temporary build): not with a real
  mouse or controller.
- A quick save's version 2 map brought back.
- Not run: a memory card save and load; using a save point, merchant, healer or repairer (the hook compiles in and its
  bookkeeping has tests).
- Unit tests: `automap` (the plan, sight, the places between frames, the fog and its versions, the shapes),
  `ui_automap` (the lines, the drawing, the views, the signs), `settings`.
