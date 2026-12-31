# Difficulty

Gameplay > Difficulty in the player menu (F1), `--difficulty original|citadel`, settings.json's `"difficulty"`.
Original is the default.

**Citadel** gives three quarters of each kill's points to the four body stats (Stamina, Vitality, Strength, Dexterity)
and all of them to the four magic stats. Nothing else changes: creatures, equipment, drops and Soul Pots are the PS2's.
It is meant to be fair with a mouse or a modern controller setup, not to be a hard mode.

It counts for the kills made while it is on, in any save, and saves are the same in both. Creatures come back a limited
number of times, so going back to Original does not return the points already missed. The menu says so.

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

`Enemy_Kill` (`work/src/game/enemy/enemy_state.c`) asks `port_difficulty_reward` (`port/platform/difficulty.c`) what
the kill gives. Its table `reward_quarters` holds each difficulty's share for each stat, in quarters: a new balance is
a new row. Most rewards are 1 point to a stat, so the quarter points left over are kept for the next kill. They are
not saved; each start of the program begins with every stat half a point up, so points round to the nearest and short
sessions favour no stat.

## Checked (2026-12-30)

- Unit tests: `difficulty` (each stat's share of any run of kills, no point lost; short sessions), `settings` (the key).
- In the game: a kill in map 12 in both modes, and another after a quick save and a restart, gave the expected stats.
- In the game: map 130 with the stats of Citadel at that point and no armour: 3712 HP and blows of 1975 and 1054, the
  model's to the point. Original's (4746 HP; 1789, 960) too.
- ASan and UBSan with a kill: nothing in the new code (the reports are in the game's own `script.c` and `light.c`).
- Not checked: a playthrough by hand; blows in maps 50-53, 100-101 and 120-123 (runs there met no creature).
