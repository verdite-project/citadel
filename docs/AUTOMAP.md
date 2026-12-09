# Automap

`--automap` (settings.json `"automap": {"enabled": true}`, the player menu's Interface > Automap) draws a map of the
area the player is in, made from the area's own floors, that fills in as the player explores. Off by default.
Ported from Holyland's automap (its port/include/port/automap.h, game/automap.c, port/overlay/automap_view.cpp),
adapted to Shadow Tower Abyss. It only reads the game's state: on or off, the game plays the same.

- **The minimap**: the part of the map about the player, in a corner, while in play (hidden in menus and loads).
  Its corner, size (a share of the picture's height), reach (game units from the player to its edge) and opacity are
  settings (`"minimap"`, `"corner"` 0 to 3, `"size"` 10 to 45, `"zoom"` 20 to 120 hundreds, `"opacity"` 20 to 100).
- **The full map** (M, the `automap` binding): the explored part of the area fitted to the screen, the game held
  under it. M again closes it.
- Floors at about the player's height are bright, with their edges drawn; those more than 600 units above or below
  are dim. The arrow is the player, pointing the way it faces; north (−z) is up.
- What is seen: the floors within 1500 units of the player, and 600 above or below its own.
- **Markers**, where their place was seen: items placed in the area and still lying there (amber), corpses that can
  be searched (bone), and things that break or open with an item in them (ember); searched or broken open, faint; on
  another floor than the player's, faint. The full map's heading has their legend.
- **Kept with the saves**, as Holyland's: what was explored of every area is in the data folder's
  `automap/live.bin` (written 5 seconds after it changes, and at the end), beside each quick save
  (`quicksaves/<name>.staquick.automap`, the history's too) and with each memory card save
  (`automap/card<port>_<slot>.bin`). Loading one of those brings its map back; a save made with the automap off has
  none, and the map stays as it is. A new game starts with nothing explored. A run's first use of the files decides:
  a new game or a load first, and live.bin is not read (it was the last run's).

## How

- `work/src/game/ui/automap.c` (PC-only, in ui.patch): `Automap_Poll`, from `Hud_DrawMain` each game frame while the
  automap is on. As the player comes into an area not built yet (`player_map_area`), it walks the area's own
  collision mesh as `Coll_QueryMapCells` does (each part's hit groups, strips and triangles, through the bone
  matrices) and hands the floor triangles (`CollMeshVertex.kind` 2) and walls (1) to the plan, in the area's own
  frame (the world less `MapObjArea.offset`: STA shifts its world as the player goes between areas). Then the
  player's place and yaw each frame.
- `port/platform/automap.c`: the plan, 100 units a cell, up to four floors one over another in a cell (floors within
  150 units of each other are one); the fog of war (a bit a floor a cell); every area's plan kept while the game runs.
- `port/ui/automap_draw.cpp` (the shapes) and `automap_view.cpp` (an RmlUi element, `<automap-plan>`, in
  `res/automap.rml`) draw it in the overlays.
- Markers: `Automap_Poll` looks every 10 game frames at the area's placed items (`MapObjArea.items`, there while
  `MapState_TestBit` is clear and the item object exists) and placed objects (`MapObjNode.type` corpse, breakable or
  container; done by `MapObjState.searched`, `opened`, `finished` or a status), in the area's frame.
- `port/platform/automap_files.c`: the files. The bytes (`port_automap_serialize`): each area's size and its seen
  and walked bits in runs (an area explored a little is a few hundred bytes); read back whole or not at all.
  Hooks: `Save_StartNewGame` (a new game), the save menu's write of `GAMEDATA<slot>` and the load menu's good read,
  port/platform/quicksave.c's writes and loads, quick_history.c's removals.
- `--debug-at automap@V` opens or closes the full map without holding the game, for scripted pictures.

## Where it differs from Holyland's

- Fewer markers: no doors, switches, save points, people or enemies, no hover labels (Citadel's overlays take no
  mouse), no cheats, no browsing other maps. Breakables are marked only when they hold an item (area 41 has 51, most
  empty scenery), which tells a little of what Holyland keeps for its items cheat.
- No ways between areas: STA streams its areas into one world, and the parts that load the next one
  (`MapPart.area_link`) are wide stretches of floor, not doorways (drawn as strips they covered half of area 12's
  map). Placing a real way out would need the neighbouring area's floor; left for later.
- A new game is known by the game's own `Save_StartNewGame` (Holyland watches for the title screen), so a save
  state taken at the title and loaded later is not a new game.
- Drawn in RmlUi (Citadel's overlays), not Dear ImGui; north up, no rotating minimap.
- STA's areas have no names the overlay's font can draw (the disc is Japanese): the full map is titled "Area N".
- No hazard floors (water, poison, lava) yet: STA's floor types (`CollMeshVertex.type`) are not named yet.

## Checked (2026-12-09)

Markers: in a window, area 12's remains and area 41's two items and remains where the game has them; a picked-up item
leaving its marker was not seen in a run (the item's state is read the same way the game spawns it).

Kept: a walk in the first area with a quick save wrote live.bin and the quick save's and its history copy's
`.automap` (340 bytes each); a second run quick loaded it from the title and its full map showed the explored
corridor at once; a third, a new game with that live.bin in place, started with nothing explored and wrote its own.
Not run: a memory card save and load (the hooks are one line each in the game's menus).

In a window in area 12 (a cave): the minimap in the top right with the explored cave about the player and its edges,
the full map on `--debug-at automap`. A dump of the first area's and area 12's plans (a temporary picture) matched
their caves, with the player where it stood. Unit tests: `automap` (the plan, the fog, the full map's state),
`ui_automap` (the shapes, the views, the arrow), `settings` (the "automap" object).
