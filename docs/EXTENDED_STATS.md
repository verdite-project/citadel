# Extended stats

`--extended-stats` (settings.json `"extended_stats"`, the player menu's Interface > Extended Stats) shows what Shadow
Tower Abyss keeps and never shows. Off by default. Ported from Holyland's extended stats mod (its
port/include/port/stats.h, docs/port/EXTENDED_STATS.md), adapted to STA's own numbers. It only reads the game's state:
on or off, the game plays the same.

- **The panel** (F6, the `stats_panel` binding): the eight stats, base and with the equipment (and the difference);
  the hands' six attack values (Slash, Break, Pierce, Element, Solvent, Spirit); HP, MP, weight against the limit;
  the attack and magic lamps; each ailment's level and time left, the immunity left after it, and the armour's
  resistance; each equipment slot's item and its wear (durability of the most), warned under a fifth.
- **The hit log** (low on the left): the hits of the last 5 seconds, up to six: "Hit N" for HP a creature lost,
  "Took N" for HP the player lost, with the HP left of the most, "killed" when it died.
- **The creature's bar** (top middle): the HP of the creature last hit, for 10 seconds after its last hit.

## How

- `work/src/game/ui/stats.c` (PC-only, in ui.patch): `port_stats_sample` reads `PlayerData` (base stats, ailments'
  `level << 24 | frames`, immunity) and the player's `ActorCtl` (stats with the equipment, attack, resist, weight, the
  lamps) and each slot's `InventoryEntry` and `ItemDefinition` (durability). `port_stats_track`, called from
  `Hud_DrawMain` each game frame while the HUD is drawn, compares the creatures' HP (`actor_list`, each slot's
  `body->hp`) and the player's with the last frame's: each loss is a hit. After half a second without a frame (a
  load, a menu) the HP are read afresh, so a load is no hit.
- `port/platform/stats.c`: the hits' ring (64) and the switch; `port/ui/stats_text.cpp` the parts as RML;
  `port/ui/stats_overlay.cpp` the document (`port/ui/res/stats.rml`, `stats.rcss`) in the overlays' context, read
  ten times a second.
- `--debug-at stats@V` presses F6.

## The pick-up card

The player menu's Interface > Pick-Up Card (settings.json `"pickup_card"`, on by default; a switch of its own, not
Extended Stats'): while the player holds an item up to take or put back, its name, the game's own description of it and
its figures stand at the left, on the stat tooltips' plate and in the game's font. Only what the game's menus show of
the item once it is carried, in either language:

- a weapon: its attack values; armour, a shield, a ring: what it adds to the attributes, and its own six values. Those
  of 0 are left out. Then the durability (whole: `Inventory_Give` makes it so) and the weight;
- anything else: the weight, and how many are carried already (ammunition with its loose rounds, as in the item menu).

The figures are `Equip_CalcStatBars`', which the equipment screen's DATA page shows, and the weight is printed by the
menus' own expression. That prints a tenth too little for some (the game's code runs rounding toward zero, and so does
its `sprintf`: 1.3 is "1.2", 0.1 is "0.0"); the card does as the menus do, and leaves out a weight of "0.0".

- `work/src/game/ui/pickup_card.c` (PC-only, in ui.patch), from the end of `Hud_DrawMain`: the item is
  `ActorCtl.pickup_target`, one of the floor's or a body's. `tip_panel.c` draws the plate.
- `port/platform/pickup_card.c`: the rows, and the fade: in as the hand comes up (`pickup_reach` 6 to 13), out in 5
  game frames from the answer (`pickup_return`), at once when nothing is held (a quick load, a death).
- Under a pad script (`--press`) it is off unless `--pickup-card on` asks for it. `--hold-item V:ITEM` (developers)
  puts an item in the player's hand at vblank V. Unit test: `pickup_card`.

## Where it differs from Holyland's

- STA's numbers, not King's Field's: no level, experience, spells or regeneration periods in STA; its stats grow
  from the creatures it kills, its attack has six kinds, its ailments have levels.
- Item names: the Japanese disc writes them in Shift-JIS, which the overlay's one face (Barlow) cannot draw: shown
  as "Item N". The game's own menus show the names.
- Drawn in RmlUi (Citadel's overlays), not Dear ImGui; the bar is the overlay's, not the game's HUD pictures.
- No lines added inside the game's own menus, no ailment timers by a minimap (Citadel has none): the panel holds
  the ailments' times.
- A hit taken is any HP the player lost (Holyland tells hits from poison and falls apart).
- One switch; Holyland has one for each part.

## Checked (2026-12-09)

The panel in a window in the first area (stats, attack, weight 1.1 / 52.5, the lamps after a shot, the pistol's
wear 21 / 21). In area 12 a creature hit the player twice: the log showed "Took 124" twice, 628 to 504 to 380, as
the game's HP. Hits dealt were not seen in a run (the creatures stayed out of the pistol's reach); they go through
the same comparison. Default: the walk's 8 dumps byte-identical to the base. Unit tests: `stats` (the ring, the
target, the switch), `ui_stats` (the text).
