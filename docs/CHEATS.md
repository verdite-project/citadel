# Cheats

The player menu's (F1) **Cheats** tab, after Holyland's. Everything is off at each start except the crosshair and the
map's rows, which are settings and are kept.

| Row | What it does | Command line |
| --- | --- | --- |
| Invincible | No HP lost, no status effects. A fall out of the world still kills. | `--invincible` |
| Enemies Ignore You | No creature notices the player. Traps, hazards and falls still hurt. | `--enemies-ignore` |
| No Weight Limit | What is carried never slows or hurts (the game's own switch, `game_settings.no_overweight`). | `--no-weight-limit` |
| Crosshair | Off, Laser With Guns Raised, Always: below. | `--crosshair off\|guns\|always` |
| Map | What the automap shows beyond what the player has seen (docs/AUTOMAP.md): items, mechanisms and enemies where the player has been, and with Whole Map every area of the game, with those everywhere. The places to save, trade, heal and repair show unused with Whole Map or the mechanisms' row. | `--automap-cheats items,mechanisms,enemies,reveal` |
| Teleport | To the start of any map, keeping the game's progress (docs/QUICK_SAVES.md). | `--teleport [VBLANK:]MAP` |
| Give | One of each weapon and piece of armour, guns loaded; every item that is no key, to its limit; every stat 999 with HP and MP full. | `--cheats equipment,items,stats` or `all` |

Things are given once the player is in play and in control. Asked for in a menu or an event, they wait, and the row
says why. Everything carried counts as weight, worn or not, so All Weapons and Armour wants No Weight Limit.

## The laser

"Laser With Guns Raised" (`guns`) draws a red beam from just under the barrel of the gun or crossbow held up to what its
shot would hit, with a spot there (`work/src/game/player/gun_laser.c`).

- It starts where the weapon's firing motion puts its muzzle flash (`ItemObj_GetMuzzle`), 3 units lower. So it moves
  with the hands and the recoil, and needs no table of weapons.
- It ends on the shot's own line, from the eye along the aim, at the nearest of the map (`Map_LineTest`) and the
  creatures' parts (`Proj_FindTarget`). Shots of a revolver at walls and creatures landed at the laser's distance. A
  gun that scatters does so about it.
- A bow keeps the game's crosshair: it has no barrel, and held up it covers the middle of the picture. Arrows and bolts
  land a little under the mark. The sniper rifle has its scope. `--draw ps2` draws no beams and has the crosshair.

## Where it differs from Holyland's

- The tab always shows; Holyland's is hidden until the logo is clicked.
- Max Stats in place of its spells and magic: here spells come with rings, which All Weapons and Armour gives.
- Teleport goes to the maps' starts only.
- No Weight Limit is new. There is no cinematic camera.

## Code

- `port/include/port/cheats.h`, `port/platform/cheats.c` (test: `tests/cheats_test.c`): the switches, and the gifts
  asked for by the menu or the command line and taken by the game.
- `work/src/game/player/cheats.c`: `Cheats_Frame`, each game frame from `Quick_Frame`, gives them. The switches are
  asked where they matter: `Player_AddHp`, `Player_AddStatus`, `Player_RollStatusEffect`, `Enemy_CanSensePlayer`.
