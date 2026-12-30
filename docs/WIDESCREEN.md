# Widescreen

`--widescreen` (16:9) or `--widescreen=SHAPE` (`off`, `16:9`, `16:10`, `21:9`, `32:9`, `fill`: the window's own
shape, between 4:3 and 32:9), or `"widescreen": "16:9"` in settings.json. Holyland's shapes
(`port/include/port/widescreen.h`, unchanged but for its menu labels' translation and the menus' part, STA's).

The game still draws into the PS2's 640 x 448 frame, but sees the world wider: its projections (Camera_UpdateView,
patched) are squeezed across by the shape, three quarters at 16:9, with their clip regions as wide on the screen as
before, and its model culling (`Mdl_Draw`'s frustum) widened to match; the culling of spheres follows the projection
by itself. The window shows the frame at the shape. With widescreen off the numbers are exactly the PS2's (a squeeze
of 1).

The game's own Screen Ratio option (4:3, 16:9 for a TV that stretches, 16:9 letterboxed) is held at 4:3 while the
port's widescreen is on, so the two never widen the picture twice.

## The 2D

The HUD, the menus, the text and the title pictures are laid out for 4:3; as Holyland does, they are squeezed back
across as their vertices go to the renderers (`port/platform/gs_squeeze.c`), about the frame's middle, so they keep
their shape: in the middle of the wide picture, with the world filling the sides (the HUD and the menus spread over
it, below). Which drawing is 2D:

- STA draws its HUD, menus and text through one VU1 program (at 0x786, `vu1_prim.c`) that kicks the game's packet as
  it is; while it runs, PATH1 counts as 2D (`port_gs_kicks_from`, `PORT_GS_KICKS_2D`). PATH2 and PATH3 are always 2D. The world's other
  VU1 programs are not.
- Only what is drawn at the frame's own draw offset (0x6C00), into a buffer as wide as the frame (640): the game's
  draws into textures are left alone, and so is anything textured with a picture the GS drew, of the frame or of
  a smaller buffer, until the game sends an image there (the dimmed world behind the menus, the screen effects).
  The width rule and the smaller buffers are STA's, not Holyland's: STA builds its shadow mask at the frame's own
  draw offset in 256-wide buffers and lays it over the whole frame, and lays its glow (drawn 256 and 128 wide) over
  it too. Squeezed as 2D, the mask landed in the wrong place in strips: dark vertical bands over the field and
  half-shaded enemies at any wide shape (fixed 2026-12-09, from an F8 recording).
- Untextured vertices at or past the frame's edges stay there: fades and fills still cover the whole wide picture.

Two rules are STA's, not Holyland's. STA parks some menu pieces just off the screen (a scroll bar out of view): a
run of vertices wholly off the frame is left off it. And STA's menu art crosses the frame's edge, where the PS2's
scissor cut it: a textured strip's or sprite's vertex past the edge is moved onto it first, its texture coordinate
and its height cut in proportion, so the art is cut where the PS2 cut it rather than reaching into the sides.

## The HUD

As Holyland's, the HUD lays out against the edges of a HUD area: the picture's edges by default, or
`--widescreen-hud-centred` (the 4:3 middle), or `"widescreen_hud"` in settings.json: `corner`,
`centred`, `16:9`, `21:9` (an area at most so wide, centred). The health and magic gauges go to its top left, the
stance figure to its bottom right.

The game says where the HUD is drawn, as Holyland's does: Hud_DrawMain (patched) writes a mark into its packet
chain before and after the HUD (an A+D write to `PORT_GS_REG_WIDESCREEN`, 0x7E, a register the GS does not have),
only while widescreen is on. STA draws its gauges and its stance figure in one batch, so where Holyland marks each
side, STA's mark (`PORT_WIDESCREEN_HUD_SIDES`) sends each piece to the edge on its own side of the middle. The
message box and its text are drawn before the mark, and stay in the middle.

## The menus

The menus are split into parts that spread over the wide picture ("Menus in Widescreen" in the player menu, on by
default). `--widescreen-menus-centred`, or `"widescreen_menus": "centred"` in settings.json (`spread` else), keeps them
in the 4:3 middle, as before. The parts:

- left: the stats, the weight, HP and MP; an item's picture and count; the soul pot's page; an option page's rows; the
  save slots.
- right: every list with its scroll bar, the weapon view, the item's description, the databook's pictures, the help.
- the middle: the equipment figure and what lies on it, message and confirmation boxes, the card's choice, the pause
  text, the map sheet, game over. The title and what opens from it stay whole in the middle, on their 4:3 picture.

The game says which part it draws, as with the HUD: each drawing function calls `Ui_SetSection` (ui_draw.c, patched),
which draws what was held back and writes a `PORT_WIDESCREEN_MENU_*` mark; `port_menu_place` says where that is, for
both ways of drawing. A part's art is not cut at the 4:3 frame's edge, as the picture goes on past it. The parts spread
over at most 21:9, centred: on a wider picture they would be too far apart to read together. The vines that run off the
sides stay at the picture's own edges (`_LEFT_EDGE`, `_RIGHT_EDGE`).

On the PS2 a list's rows above the chosen one step to the right, under the scroll bar and off the picture's edge. With
the menus spread they stand straight above it, so all of a row shows (UiAnim_Draw).

## Drawn finer across

The scene renderer (the default) draws the wide picture with more pixels across than down, as Holyland's PC renderer
does: the shape's width over 4:3's times `--scale`, rounded up (`port_shape_scale_x`; 16:9: 2 across at `--scale 1`,
3 at `--scale 2`), so a GS pixel is never wider on the screen than a drawn pixel is tall. Nothing in the game or the
GS's coordinates changes. Two differences from Holyland: Citadel's scene renderer keeps each picture in an image
2048 pixels on a side, so it draws at most 3 across (16:9 at `--scale 3` and the widest shapes are a little softer
across); and the scale across is chosen when the renderer starts, so a shape changed while playing (or Fill's window
resized) draws finer only from the next start. `--dump-frames` pictures are the drawn size (16:9 at `--scale 1`:
1280 x 448). paraLLEl-GS and the native renderer draw at the GS's own size, as before.

## Not done yet

- At 21:9 and wider, in a corridor with a wall close on the left, a darker band with a straight edge shows at the
  far left (about the picture's left eighth). paraLLEl-GS draws it too, so it is the game's; it is not 2D (the
  squeeze leaves it as it was). It follows the field, not the shape: docs/FIELD_OF_VIEW.md says what was found (the
  level's own pieces end there; not a fault to fix in code).
