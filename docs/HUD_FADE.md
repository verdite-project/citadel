# HUD fade

`--hud-fade dim|hide` (settings.json `"hud_fade"`, the player menu's Interface > HUD Fade) fades the game's HUD
after 4 seconds in which nothing it shows happened: down to a quarter (dim) or to nothing (hide) over 0.8 s, and back
in about an eighth of a second when something does. Off by default (the PS2's HUD, always shown). Ported from
Holyland's HUD fade (its issue 302, port/include/port/hud_fade.h and game/hud_fade.c).

What fades: everything Hud_DrawMain draws after the messages: the attack and magic lamps, the HP and MP bars and
numbers, the body figure with its equipment. What does not: the game's messages (drawn first, at full alpha), the
menus, the pause, the overlays.

What wakes it (work/src/game/ui/hud_fade.c, read each frame the HUD is drawn):

- the attack or magic lamps changing: a swing, a shot, a spell, and the lamps filling again (for a gun the lamps
  are the magazine, which may stay part empty: a change wakes the HUD, not lamps short of full);
- the weapon not at rest: a gun raised, a swing or a reload under way (the HUD stays while a gun is up);
- HP or MP moving by more than a point in a frame: a hit, healing, an item, a spell's cost;
- the equipment changing (the game's own hand-change highlight);
- the HUD drawn again after half a second without it: a load, a menu.

Walking and looking about leave it faded.

## How

The fade's timing is the host's (`port/platform/hud_fade.c`, from the vblank count, so it moves smoothly at any
picture rate); the game side sets STA's own UI alpha (`Ui_SetAlphaClamped`, which the save and load menus use for
their fades) around the HUD's sprites and text in `Hud_DrawMain`, and back to full after. With the setting off nothing
is set and the HUD is drawn as the PS2's: the walk's dumps are byte-identical.

## Where it differs from Holyland's

- STA's HUD: lamps, bars, numbers and the body figure (King's Field's: orbs, bars, the breath bar). No breath bar,
  minimap, hand-key cross or ailment timers in Citadel, so none of their wakes.
- STA attacks with the right stick and guns with R3: the lamps and the arm's state wake it, not button presses.
- The setting is `port_options.hud_fade` and a top-level settings.json key (Holyland: `mods.hud_fade`).

## Checked (2026-12-09)

Headless walk with `--hud-fade dim`: the HUD at a quarter at vblank 6500 (idle since about 4670). With `hide`: gone
at 6290; R3 at 6300 raised the gun and the HUD was back by 6320; a shot at 6360 took a lamp; it stayed while the gun
was up. Default: the walk's 8 dumps byte-identical to the base. Unit test: `hud_fade` (timing, names).
