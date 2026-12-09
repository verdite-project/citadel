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

## Not done yet

- The 2D (the HUD, the menus, the message boxes) is laid out for 4:3 and is stretched with the picture. Holyland
  squeezes it back as the GS's vertices go by, against the HUD's area: the next part.
- At 21:9 and wider, in a corridor with a wall close on the left, a darker band with a straight edge shows at the
  far left. paraLLEl-GS draws it too, so it is the game's; to find with the 2D.
- The renderers draw the 640 x 448 frame as before, so the wider picture is softer across (Holyland's renderer
  scale across, `port_shape_scale_x`).
