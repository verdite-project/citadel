# Field of view

`--fov N` (30 to 120), or `"fov": N` in settings.json: the 3D view's field across at 4:3, in degrees. 75 is the
game's own and the default: then the game's matrices are exactly the PS2's. Wider sees more at the sides, narrower
zooms in. Holyland's `--fov` (game/fov.c), with STA's field in place of King's Field IV's 64.

STA's projection (Camera_UpdateView, patched) has a focal length of 320 / tan(fov / 2), the game's fov being 75
degrees (the bow's scope narrows it while it zooms). The chosen field becomes a scale of both focal lengths (the
world's and VU1's): tan(37.5) / tan(N / 2), so x and y change together, and the scope's zoom is kept relative to
it. The model culling (Mdl_Draw's frustum) is widened by the same scale. With `--widescreen` the two combine: the
field is the 4:3 middle's, and the picture adds its sides (`port/include/port/fov.h`).

## Known

- With a field wider than 75, a darker band with a straight edge shows at the far left in some corridors: the
  same one as at 21:9 (docs/WIDESCREEN.md). Something drawn for the 3D view is not yet widened with it.
