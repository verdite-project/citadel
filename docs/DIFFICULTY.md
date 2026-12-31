# Difficulty

Gameplay > Difficulty in the player menu (F1), `--difficulty original|citadel`, settings.json's `"difficulty"`.
Original is the default.

**Citadel** gives three quarters of each kill's points to the four body stats (Stamina, Vitality, Strength, Dexterity)
and all of them to the four magic stats. Nothing else changes: creatures, equipment, drops and Soul Pots are the PS2's.
It is meant to be harder than the PS2's game, which most players find easy, and fair with a mouse or a modern
controller setup.

It can be changed at any time, in any save. Each kill's points are recorded at both difficulties, and the stats move at
once to where the chosen one puts them: to Original with every point, to Citadel with three quarters. The record is in
the save. Kills made before there was a record (saves of older builds, and of the PS2) stay as they were counted.

## Why

The game has no levels. Each kill adds its creature's points to the eight stats, and creatures never grow, so the player
survives more hits as the game goes on. On the PS2 that made room for slow controls: a full stick turns 84 degrees a
second, so facing something behind takes about 2.1 seconds, and half that speed while attacking. Mouse look has neither
limit. The room is left over, and the game gets easier as it goes.

## The numbers

Read from the disc on 2026-12-30: the creatures of all 42 maps, each killed as often as it comes back (840 kills, 4141
points), without the ferryman and Rurufon, whom most players leave alone. The maps are in the order they are played,
from the elevator keys' places and a fan walkthrough (`decomp/docs/GAME.md`, Sources); where 120-123 fall is a guess.

The number is how many of its strongest blows the typical creature needs to kill the player, in armour of middling worth
among what has been found by then (in brackets: with none).

| Maps, as played | Original | **Citadel** | 75% to all | 50% to all |
| --- | ---: | ---: | ---: | ---: |
| 10-13 | 11 (7) | **11 (6)** | 11 (6) | 11 (6) |
| 40-43, 70-71 | 9 (6) | **8 (6)** | 8 (6) | 8 (5) |
| 60-64 | 7 (6) | **6 (5)** | 6 (5) | 5 (4) |
| 80-92 | 8 (7) | **6 (5)** | 6 (5) | 5 (4) |
| 110-112 | 7 (6) | **6 (5)** | 6 (5) | 4 (3) |
| 50-53 | 5 (4) | **4 (3)** | 4 (3) | 3 (2) |
| 100-101 | 9 (7) | **7 (5)** | 6 (5) | 4 (3) |
| 130-132 | 7 (5) | **5 (4)** | 5 (4) | 3 (2) |
| 120-123 | 4 (3) | **3 (3)** | 3 (2) | 2 (2) |

- **Why not half to all**, Citadel's first version: its numbers stopped at map 92 and left out maps 50, 51 and 53. In
  the last third it was a hard mode: 2 or 3 blows.
- **Why magic is spared**: magic stats raise both MP and spell damage, so a cut counts twice. At half to all a caster
  late in the game killed a third as many creatures with a full MP bar; at 75% to all, 60%. A mouse helps homing
  spells least. Now it is 80% to all of Original's: a spell still carries 30% of the weapons' damage, which the body
  stats raise. Magic stats also resist magic, which the last areas' creatures use.
- **Kills** of the typical creature take two blows more at most with one-handed weapons and pistols, and one at most
  with rifles and two-handed weapons. The boss of map 53 takes four more with a one-handed weapon (45, not 41) and six
  more with a pistol (56, not 50).
- **The weight limit** ends about 5 lower (68.1, Original 73.3).

The model says 5878 HP at Original's end; the status screen in GAME.md shows 5796.

Not in these numbers: dodging, healing, creatures' projectiles and status effects, spells that hit more than once.
They take every creature as killed; a player who passes some by has less. One attack in the records of creature 69
(map 130), never seen in 98 blows in the game, is left out.

## How

`Enemy_Kill` hands the kill's points to `Difficulty_AddReward` (`work/src/game/player/difficulty.c`), and
`port_difficulty_change` (`port/platform/difficulty.c`) says what they change in the stats. Its table `share_quarters`
holds each difficulty's share for each stat, in quarters: a new balance is a new row. `Difficulty_Frame` asks the same
once a frame in play, without a kill, which is how a changed setting reaches the stats.

The record is two numbers for each stat: the points earned from kills, and how many of them the stat is without. A
stat's share is always worked out from all the points earned, to the nearest, so no quarter point is lost, over saves
and restarts too. At a stat's limit (999) the record keeps what could not be added or taken, so changing back ends where
it began.

**In the save** the record takes 32 bytes the game never uses, `pc_kill_points` in the first four `MapState`s (offset
0x58, 8 bytes each). They are 0 in a new game and in the PS2's saves. The save's size and form are unchanged, so older
builds load it, ignoring the record; kills made there are not recorded. The free bytes at 0x48 are not used: they follow
`bits`, which the game writes without checking its bounds.

## Checked

- Unit tests: `difficulty` (each share after any run of kills; changing after any kill gives the stats of a game played
  at that difficulty throughout; saves without a record; the stats' limits), `settings` (the key).
- In the game, map 42: a kill and nine more rewards at Citadel, changed to Original and back twice (854 and 926 HP
  each time), quick-saved, then loaded in another run at each difficulty: every stat as expected. A quick save of an
  older build kept its stats. A creature killed by another creature gives nothing, as on the PS2.
- In the game: map 130 with the stats of Citadel at that point and no armour: 3712 HP and blows of 1975 and 1054, the
  model's to the point. Original's (4746 HP; 1789, 960) too.
- ASan and UBSan with that save loaded and saved again: nothing in the new code.
- Not checked: a playthrough by hand; a memory card save (it writes the same image as a quick save); blows in maps
  50-53, 100-101 and 120-123 (runs there met no creature).
