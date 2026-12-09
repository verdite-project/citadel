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
- `--debug-at automap@V` opens or closes the full map without holding the game, for scripted pictures.

## Where it differs from Holyland's

- So far the map itself: no markers yet (doors, items, enemies, ways out), no cheats, no browsing other maps, and the
  fog of war is kept only while the game runs, not with the saves. Later rounds of docs/plans/holyland-features-loop.md.
- Drawn in RmlUi (Citadel's overlays), not Dear ImGui; north up, no rotating minimap.
- STA's areas have no names the overlay's font can draw (the disc is Japanese): the full map is titled "Area N".
- No hazard floors (water, poison, lava) yet: STA's floor types (`CollMeshVertex.type`) are not named yet.

## Checked (2026-12-09)

In a window in area 12 (a cave): the minimap in the top right with the explored cave about the player and its edges,
the full map on `--debug-at automap`. A dump of the first area's and area 12's plans (a temporary picture) matched
their caves, with the player where it stood. Unit tests: `automap` (the plan, the fog, the full map's state),
`ui_automap` (the shapes, the views, the arrow), `settings` (the "automap" object).
