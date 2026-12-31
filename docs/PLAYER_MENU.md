# The player menu

F1, or a controller's L3 + R3 together, opens the player's settings over the game: the sections down a sidebar,
the section's rows, the focused row's help, and the keys along the bottom. Ported from Holyland's player UI (its
docs/port/PLAYER_UI.md): the same rows-as-data, the same moving about, the same layout and palette; drawn in RmlUi
with Citadel's overlays (the profiler's and the notices' context, `port/ui/overlay.cpp`).

While it is open the game sees no input and stands still (the sound too), unless Gameplay's Pause While Open is off
(settings.json's `"pause_when_open"`, Holyland's name): then the game goes on under it, the menu still taking the
keys and the controller. A button or key still held as it closes is
the game's again only once let go, so the Enter or Circle that closed it does not reach the game.

## Keys

| Keyboard | Controller | Does |
| --- | --- | --- |
| F1 | L3 + R3, Start | open / close |
| Up / Down, W / S | d-pad, left stick | the row before / after (held: repeats) |
| Left / Right, A / D | d-pad, left stick | the value before / after |
| Enter, Space | Cross (A) | open a choice's list, turn a toggle over, do an action |
| Esc, Backspace | Circle (B) | close the list, then the menu |
| Delete | Square (X) | a key binding's slot emptied |
| Q / E, Tab / Shift+Tab, Page Up / Down | L1 / R1 | the section before / after |

The mouse: a row under it takes the focus, a click is Enter, the arrows either side of a value step it, a click on a
section shows it, the right button is Back, the wheel scrolls; a click on a key binding's slot waits for its key.

**Key Bindings**, as Holyland's: first **Control Preset**, the game's six Control Types as the play actions' bindings
(docs/CONTROLS.md; Custom once a slot differs from every preset), then a row for each action with its four slots (two
keys, mouse buttons or turns of the wheel, then two controller buttons, a trigger, a stick pushed one way or an extra
button SDL gives), under Movement, Combat and Actions (the play actions; the ones that work in the game's menus too say
so: Interact / Confirm, Status menu / Back, the walking keys), Menus (Item guide, Item data) and The Port's Own. Left / Right choose the slot; Enter (or a click) waits for the next key or button pressed
into it (a stick: pushed most of the way), F1 or five seconds stop the waiting, Delete (Square) empties it, and the
keys along the bottom say so. Reset to Defaults puts the play actions back as their preset gives them, and the rest
as at the first start. A change works at once and settings.json keeps it.

**Controller pictures**, as Holyland's: once a controller is used, the keys along the bottom show its buttons as
pictures, in its own family's look: PlayStation's (Cross, Circle, L1), Xbox's (A, B, LB; also any other controller) or
a Switch's (B, A, L, where SDL's south, east and left shoulder sit). The Key Bindings' controller slots always show
pictures, of the controller last used, or the first one open when the menu opens (Xbox's when there is none). The
family comes from SDL's type of the controller; the pictures are Kenney's Input Prompts fonts (CC0,
`third_party/kenney_input_prompts`), and `port/ui/pad_glyphs.hpp` holds each family's table.

**Key pictures**, as Holyland's: the keyboard's keys and the mouse's buttons are drawn as pictures wherever the menu
shows them (the keys along the bottom, the Key Bindings slots, the hint, the setup's Controls preview): a black key
seen a little from above, as wide as on a real keyboard (Return 2.25 keys, Space 3), its label in Barlow (ESC, SHIFT,
arrows for the arrow keys); a mouse button as a mouse with that button lit (a turn of the wheel: the wheel lit, an arrow
for which way). `port/ui/key_pictures.h` draws them (into
an image the size the menu asks for), `key_letters.h` holds Barlow's letters as pictures
(`tools/make_key_letters.py` writes `key_letters_data.h` from `third_party/barlow`), and `key_glyphs.hpp` names each
key's image in the RML (`keycap/<the key's name in hex>.tex`), which the overlays' renderer loads through its
`ImageSource` (`ui_render.hpp`).

**Sounds**, as Holyland's, in Shadow Tower Abyss's own menu sounds and at its sound effects volume: the cursor's
(`SE_MENU_CURSOR`) for a move, a list's highlight, a section or a value that changed; the choice's (`SE_MENU_SELECT`)
for opening the menu or a list, a choice, a toggle, an action, a slot listened for; backing out's (`SE_MENU_SWITCH`)
for closing a list and emptying a slot; the pause menu's close (`SE_MENU_CLOSE`) for closing the menu; the refusal
(`SE_MENU_ERROR`) for Enter on a row with nothing to do and a click on a dimmed row. Nothing when nothing changed.
`work/src/game/ui/menu_sounds.c` finds the sound as the game's `Snd_PlaySe` does and plays it on the effects mixer's
own menu slots (`se_player_start_menu`), mixed into an audio line of its own that plays on while the menu holds the
game (the other lines are taken off the device, keeping what they queued). Nothing plays before the game has loaded
the bank that holds it. The test pictures' presses make no sound; `--debug-at menu-sound` plays one and logs it.

**The hint**, as Holyland's: at each start, until the player opens the menu, a small plate in the top right corner
shows its keys and "Settings", on a soft dark box: F1 for the keyboard, or L3 + R3 as the controller's own pictures.
It follows the input in use while it shows (a key: F1; a controller's button: that controller's). It shows for 8 s
from the start of play (two seconds of the game's clock, 120 vblanks, so during the opening), with the controller's
keys if one is connected, and for 5 s whenever a controller is connected later. Opening the menu hides it for the
rest of the run; the next start shows it again. Not under a pad script (`--press`), so test runs' pictures are as they
were. Its own small page, `port/ui/res/hint.rml`; `port/ui/menu_hint.hpp` decides when and what.

The developer menu moved to Shift+F1 (docs/DEV_MENU.md).

## The sections

| Section | Rows | Sets |
| --- | --- | --- |
| Display | Fullscreen, Widescreen, HUD Placement, Field of View, Sharp Pixels | `docs/WIDESCREEN.md`, `docs/FIELD_OF_VIEW.md` |
| Graphics | Resolution (Automatic, or 1x to 6x; live), Frame Rate, VSync, Adaptive Sync, Anti-Aliasing, Anisotropic Filtering, PS2 Scanout, Screen Shader; with Hyllian CRT its CRT rows, with Retro its Retro and VHS rows | `docs/PACING.md`, `docs/SCENE_RENDERER.md` |
| Interface | HUD Fade, Extended Stats, Pick-Up Card, Automap and the minimap's rows | `docs/HUD_FADE.md`, `docs/EXTENDED_STATS.md`, `docs/AUTOMAP.md` |
| Sound | Master Volume, Mute; Volumes: Music and Movies, Area Music, Sound Effects, Menu Sounds | below, "Sound" |
| Controls | Controller: Confirm Button, Invert Right Stick X / Y, Stick Turn Speed, Trigger Press Point; Mouse: Mouse Look, Mouse Sensitivity, Invert Y Axis, Low-Latency Mouse Look, Mouse in Menus, Stat Tooltips | `docs/CONTROLS.md` |
| Key Bindings | Control Preset, Reset to Defaults; each action's four slots, under Movement, Combat, Actions, Menus, The Port's Own | `docs/CONTROLS.md` |
| Cheats | Invincible, Enemies Ignore You, No Weight Limit, Crosshair; Map: Items, Mechanisms and Enemies on Map, Whole Map; Teleport: Map Number, Go There; Give: All Weapons and Armour, All Items, Max Stats, Everything | `docs/CHEATS.md` |
| Gameplay | Game Language, Difficulty, Even Diagonal Movement, Modern Gun View, Game Speed, Save Slot, Quick Save, Quick Load, Open Saves Folder, Pause While Open | `docs/DIFFICULTY.md`, `docs/PACING.md`, `docs/QUICK_SAVES.md` |
| Report a Problem | Make a Report | `docs/PROBLEM_REPORTS.md` |
| Quit | Quit to Desktop: the same way out as closing the window | |

**Game Language** switches between Japanese and Mord of Swoonlight's English translation.
On the original disc, the next text lookup or movie frame uses the chosen language. An open dialogue
box updates in place, including after a state load. The PC settings interface stays in English.
The choice is saved as `"language"` in `settings.json` with values `"ja"` or `"en"`. A previously patched
0.3 disc has English subtitles baked into its movies, so the row is locked to English on that disc.

The English catalogue lives in `port/platform/english.inc`. It uses the game's IDs for items, creatures,
locations and help. Map messages use the script key of area times 1,000 plus the local ID. The opening
and prologue use display-order cue numbers in `port/movie/subtitles.cpp`. To check the live toggle on
a machine with SDL and Vulkan, run `python tools/language_switch_test.py --disc PATH` with the original disc.

Every row changes the game at once and sets what the command line and the developer menu set (`port_options`, the
window's and the renderer's setters), so `settings.json` keeps it as it keeps theirs. A row that cannot apply is
dimmed, a note in its help saying so: HUD Placement without Widescreen; Frame Rate without the scene renderer's pictures
between (native draws); Resolution and the picture's filters without the scene renderer.

## What the stat tooltips say

The tooltips over the stats in the game's menus (docs/CONTROLS.md, "The mouse in the menus") say what the game's code
does, checked there:

| What they say | Where |
| --- | --- |
| The maximum HP and MP a point gives | `Stats_CalcMaxHp`, `Stats_CalcMaxMp` (`player/stats.c`) |
| Which attributes raise an attack value | `Stats_AddWeighted` (`player/stats.c`) |
| Which attribute lowers a kind of damage taken | the player's hit in `player/player.c`, `Combat_SumDamage` (`entity/combat_damage.c`) |
| 30% of the physical values in spells, of the magic ones in weapon hits | `Combat_CalcDamage` |
| The lights over the HP bar and under the MP bar: attacks and spells in a row, how many, how fast they return | `Player_SetupAttackGauge`, `Player_FillAttackGauge`, `Player_SetupMagicGauge`, `Player_FillMagicGauge` (`player/player.c`) |
| Rings wear less | `Equip_WearRing` (`player/equip_wear.c`) |
| Ailments from hits: how often, how long | `Player_RollStatusEffect` (`player/player.c`) |
| The weight carried and its limit; slower over it, and losing HP | `player/player_stats.c`; `Player_CalcMoveSpeed`, `Player_UpdateStatusDamage` (`player/player.c`) |
| A worn piece is weaker; at 0 it comes off | `Item_ScaleStat` (`item/item_stat_block.c`), `Equip_WearArmor`, `Equip_WearWeaponOnHit` |
| Repairs cost HP, twice as much once it is broken | `Shop_RepairCost` (`item/shop_transaction.c`) |

The databook's creature pages have none: their numbers are the creature's.

## Sound

As Holyland's Audio rows (its General section: Volume, Mute), with a volume for each of the sound output's lines
under the overall one. `port/include/port/volume.h` holds them (`port_volumes`); the developer menu's Audio tab
(Shift+F1) shows and sets the same values, so a change in either is kept.

- **Master Volume** is over everything the output plays: both music lines, the effects, the movies' sound and the
  menu's own sounds. **Mute** silences it all and keeps the volumes. **Music and Movies** is the streamed music
  (`music_stream.c`) and the movies' sound, which share a line; **Area Music** the areas' music (`bgm_player.c`);
  **Sound Effects** the game's effects (`se_player.c`); **Menu Sounds** this menu's own sounds.
- **Footsteps** (the player's own; landings and creatures' steps are not in it) and **Low Health Heartbeat** (at 30% HP
  or less) are parts of Sound Effects. They have no line: the game's code says which voice it started (`port_sound_scale`)
  and the effects mixer scales that sound (`se_player_set_percent`), so a change is heard from the next step or beat.
  Scaling the volume the game asks for would not do: that reaches a sound a frame (33 ms) after it starts, and most of
  a footstep is over by then.
- 0 to 100% in steps of 5, 100% by default: a straight fraction of the sound as the game makes it (50%: half the
  amplitude), as the developer menu's mixer always was and Holyland's volume is.
- The output never changes volume in one jump, so a change makes no click: a line's gain moves a little each device
  period (a 5% step over about 25 ms, 0 to 100% over half a second; SDL's stream gain), and the master is applied
  to the mixed output sample by sample, ramped over 10 ms (SDL's postmix callback, `port/audio/audio_out_sdl.c`).
  Both act on what is playing, not on what is queued, so a change is heard at once.
- While the menu holds the game only its own sounds play (the other lines are taken off the device): Master Volume
  and Menu Sounds are heard as they change, the rest once the menu closes, or at once with Pause While Open off.
- settings.json: `"audio": {"volume": 100, "mute": false, "music": 100, "effects": 100, "area_music": 100,
  "menu_sounds": 100, "footsteps": 100, "heartbeat": 100}` (`"volume"` and `"mute"` are Holyland's names). A file without it, or a key out of range or of
  another kind, gives 100% (not muted) for that key. A run that keeps no settings (a test) plays at 100%.

## The first-start setup

As Holyland's (its docs/port/PLAYER_UI.md, "The first-start setup"): presets as starting points, then a page per
subject the player walks to the end, in the menu's own window (`body.setup`).

- **When**: at the start of play (the hint's moment, in place of the hint) while settings.json's `"setup_version"` is
  below `SETUP_VERSION` (`port/ui/setup_model.hpp`, 1 now). A missing key is 0, so a player with settings from before
  sees it once too. Raise `SETUP_VERSION` to show it to everyone again. `STA_SETUP=1` shows it regardless. Never in a
  run that keeps no settings (the test options: `--press`, `--frames`, `--headless`, ...), so test pictures stay as
  they were. The game is held still while it shows, whatever Pause While Open says, and F1 does not close it.
- **Again**: Display, Run Setup Again. Its Welcome then has Cancel, which puts back every setting the setup can touch
  as it was when it opened (Esc on the Welcome does the same).
- **The pages** (`port/ui/setup_pages.cpp`, a table): Welcome (the cards), Controls (Input Device, which only chooses
  the rows shown: the controller's Invert Right Stick X and Y, the keyboard's Mouse Look, Mouse Sensitivity, Invert Y
  Axis), Display and Language (Frame Rate, Widescreen, HUD Placement, Field of View, Anti-Aliasing, Game Language),
  Finish. Their rows are the menu's own, found by section id and label (`find_setting_row`), so a row behaves and is saved as in the menu and
  each change shows at once behind. The player menu logs `ui: setup: ...` at load for a table naming a row that is
  not there or a value its row cannot hold.
- **The cards** set their preset's values and the settings everyone gets, then go to the next page. Current Settings
  (offered when there was a settings.json) goes on with nothing changed; Skip (first start only) gives only what
  everyone gets. The card the settings match is lit.

| row | Original | Balanced | Modern |
|---|---|---|---|
| frame rate | 30 | the screen's | the screen's |
| widescreen | off | off | Fill Screen |
| anti-aliasing | FXAA | SMAA | SMAA |
| field of view | 75 | 75 | 75 |

- **Given to everyone, never asked**: full screen, VSync on, anisotropic 16x.
- **Previews** (`port/ui/setup_view.cpp`) over the focused row's help: what the keys or the sticks do (Controls), a
  16:9 screen with the picture at its shape and the gauges where the HUD's placement puts them (Display), each
  page's choices (Finish).
- `--debug-at setup@V` opens it on its Welcome, as at a first start (the game goes on under it, as with `menu`).

## Code

- `port/ui/settings_rows.hpp`: a row as data (label, help, kind, choices or range, get / set / act / describe,
  shown / enabled). `settings_rows.cpp` holds Citadel's tabs and rows; `setting_row.cpp` one row's functions
  (Holyland's, less its pictures). The Key Bindings rows are made from the action list (`binding_groups`): a binding
  row names its `action`; `row_slot_text` and `row_slot_listening` give its slots.
- `port/ui/menu_model.hpp`: the moving about (Holyland's, unchanged): the focus, the open list, the cue a step makes.
- `port/ui/rows_rml.hpp`: the rows and the help written as RML.
- `port/ui/player_menu.hpp`: the keys, the controller and the mouse into the model; the page written where it
  changed. `port/ui/res/menu.rml`, `menu.rcss`: the page and its look.
- `port/include/port/overlay.h`: `port_overlay_holds_input`, `port_overlay_holds_game` (the window's input and
  `hold_game`); `port_overlay_menu_show`, `port_overlay_menu_press` (`--debug-at`).
- New live setters for the rows: `port_gs_set_antialias`, `port_gs_set_anisotropy`, `port_gs_set_screen_shader`
  (`port/include/port/platform.h`), `port_window_set_vsync` (`port/include/port/window.h`).
- `port/ui/menu_hint.hpp`: the hint's clock and keys (`MenuHint`); `PlayerMenu::update_hint` each frame, before the
  overlays decide whether to draw.
- `port/ui/pad_glyphs.hpp` (Holyland's): a controller type's family, a binding's button, the button's picture as RML.
- Tests: `ui_menu` (the model, Holyland's), `ui_rows` (one row's functions and the RML, the binding slots),
  `ui_key_glyphs` (Holyland's key tests: widths, labels, the letters; a key's image name and back, others refused,
  premultiplied), `ui_menu_hint` (the hint's start, its 8 s and 5 s, its keys, found, scripted), `ui_pad_glyphs` (Holyland's: the families, each family's face buttons against SDL's own labels, the bindings),
  `settings` (the rebinding: a slot set, a slot waiting, Delete and F1; `"audio"` written and read back, a file
  without it), `volume` (the volumes as gains, what the output is told, the master's ramp over the mix).

A new setting is a new `SettingRow` in its tab's table; a new section a new `SettingTab`.

## Checking it

`--debug-at menu@V` opens the menu at vblank V (and closes it if open); `menu-down`, `menu-right`, `menu-next`,
`menu-confirm` press its keys; `shot@V` takes a picture of the window with it. Opened this way the game goes on
under it, so later `--debug-at` entries still come. For example, in play:

    --debug-at menu@6000,menu-down@6002,menu-confirm@6004,shot@6006

opens the Widescreen row's list and takes its picture. `menu-playstation` shows the prompts as if a PlayStation
controller were used.

## Not yet (later rounds), and where it differs from Holyland's

- No mods page (Citadel has no mods). The hint is a page of its own (Holyland's is the menu's document with
  `body.closed`).
- The setup: no Gameplay, Quick Slots or Emulator Saves pages (King's Field IV's options; Citadel imports no
  emulator saves), no SMAA T2x.
  The sidebar has no section keys to draw as pictures (Holyland's shows L1 / R1 there).
- Key Bindings: every action is shown (Holyland shows those in use), the help stays in its column (Holyland's page
  has no help column and the intro under the title), a button with no picture (the guide, a paddle) says "Pad button 12" and the like, and a
  right click is still Back (Holyland's empties the slot).
- Sounds: STA's own (Holyland's are King's Field IV's se_com programs); played by the port's mixer from the game's
  bank rather than through the game's sound driver (Citadel's driver is the game's, and runs only in game frames).
  A key that fills a binding's slot makes no sound of its own (its event is the controls', not the menu's).
- Opened by `--debug-at menu`, the menu never holds the game, whatever Pause While Open says (test runs go on).
- Citadel's own look in Holyland's layout: no King's Field art or Mincho face (Citadel has one face, Barlow Semi
  Condensed), "CITADEL" in place of the logo.
- Holyland has no developer menu; Citadel keeps its own on Shift+F1.
