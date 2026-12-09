# Widescreen

`--widescreen` (16:9) or `--widescreen=SHAPE` (`off`, `16:9`, `16:10`, `21:9`, `32:9`, `fill`: the window's own
shape, between 4:3 and 32:9), or `"widescreen": "16:9"` in settings.json. Holyland's shapes
(`port/include/port/widescreen.h`, unchanged but for its menu labels' translation).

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
their shape: in the middle of the wide picture, with the world filling the sides. Which drawing is 2D:

- STA draws its HUD, menus and text through one VU1 program (at 0x786, `vu1_prim.c`) that kicks the game's packet as
  it is; while it runs, PATH1 counts as 2D (`port_gs_kicks_2d`). PATH2 and PATH3 are always 2D. The world's other
  VU1 programs are not.
- Only what is drawn at the frame's own draw offset (0x6C00): the game's draws into textures are left alone, and so
  is anything textured with a picture of the frame (the dimmed world behind the menus, the screen effects).
- Untextured vertices at or past the frame's edges stay there: fades and fills still cover the whole wide picture.

Two rules are STA's, not Holyland's. STA parks some menu pieces just off the screen (a scroll bar out of view): a
run of vertices wholly off the frame is left off it. And STA's menu art crosses the frame's edge, where the PS2's
scissor cut it: a textured strip's or sprite's vertex past the edge is moved onto it first, its texture coordinate
and its height cut in proportion, so the art is cut where the PS2 cut it rather than reaching into the sides.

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

- Holyland also places its HUD against the wide picture's edges (its HUD areas); STA's HUD stays in the middle 4:3
  for now, its health at the 4:3 picture's left.
- At 21:9 and wider, in a corridor with a wall close on the left, a darker band with a straight edge shows at the
  far left. paraLLEl-GS draws it too, so it is the game's; to find with the 2D.
