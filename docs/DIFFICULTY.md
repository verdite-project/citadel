# Difficulty

Gameplay > Difficulty in the player menu (F1), `--difficulty original|citadel`, settings.json's `"difficulty"`.
Original is the default.

**Citadel** halves the stat points each kill gives. Nothing else changes: creatures, equipment, drops and Soul Pots are
the PS2's. It is meant to be fair with a mouse or a modern controller setup, not to be a hard mode.

It counts for the kills made while it is on, in any save. Stats already earned stay, and saves are the same in both.

## Why

The game has no levels. Each kill adds its creature's points to the eight stats, and creatures never grow, so the player
survives more hits as the game goes on. On the PS2 that made room for slow controls: a full stick turns 84 degrees a
second, so facing something behind takes about 2.1 seconds, and half that speed while attacking. Mouse look has neither
limit. The room is left over, and the game gets easier as it goes.

## The numbers

Read from the disc on 2026-12-30: 409 creature spawns in the 28 maps a new game can start in, each killed as often as it
comes back (537 kills, 2540 points). The number is how many of its strongest blows the typical creature needs to kill the
player, averaged over the maps, taken in map number order, with armour of middling worth for how far the player is.

| Growth | early (maps 10-13) | middle (40-64) | late (70-92) |
| --- | ---: | ---: | ---: |
| Original | 9.7 | 12.0 | 15.9 |
| 75% | 9.4 | 10.1 | 12.8 |
| **50% (Citadel)** | **9.2** | **8.5** | **10.2** |
| 33% | 9.0 | 7.5 | 8.6 |
| none | 8.7 | 5.5 | 5.8 |

- Half keeps the start's room for mistakes all game. With no armour, poor or good armour it is also about level.
- No growth is not fair: late creatures kill an unarmoured player in 1 or 2 blows (76 of the 537 in one).
- Kills take about as long: usually no more than one extra blow in the middle and late game. The toughest
  creatures take about a quarter more with one-handed weapons and a third more with fast guns.
- The stat bonus is added to every bullet, so pistols and submachine guns, which a mouse helps most, lose the most.
  Two-handed weapons and heavy guns barely change.

Not in these numbers: creatures' spells, status effects, healing, and Soul Pots found. The map order is the maps'
numbers, not a route played.

## How

`Enemy_Kill` (`work/src/game/enemy/enemy_state.c`) asks `port_difficulty_reward` (`port/platform/difficulty.c`) what the
kill gives. Most rewards are 1 point to a stat, so the half points are kept for the next kill. They are not saved; each
start of the program begins with half of the stats a half point up, so short sessions cost nothing on average.

## Checked (2026-12-30)

- Unit tests: `difficulty` (half of any run of kills, no point lost), `settings` (the key).
- In the game: creatures killed in maps 12, 22, 43 and 92 in both modes gave exactly the expected stats and HP.
- In the game: standing still with the stats of each growth, no armour. Map 41's creature kills on blow 9 (Original),
  6 (Citadel), 4 (none); map 42's on 9, 6, 3. The blows' damage is the model's to the point, except a few large hits that
  are not in the creatures' attack records.
- ASan and UBSan with a kill in each mode: nothing in the new code (the misaligned reads in `script.c` and
  `script_command.c` are the game's own).
- Not checked: a playthrough by hand.
