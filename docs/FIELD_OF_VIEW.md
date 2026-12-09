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
  same one as at 21:9 (docs/WIDESCREEN.md). Looked into (2026-12-09): it is not the port's drawing nor the game's culling. In the walk's corridor (vblank 6500)
  the cut sits at about the same angle in the world, 42 to 46 degrees left of the view's direction, at fields of 90,
  100, 110 and 120 from the same place, so it is an edge of the level's own pieces, not of the picture. The picture
  stays byte-for-byte the same with every piece drawn whatever its place (`Gfx_SphereInFrustum` answering "clip it"),
  with the guard band's pieces clipped too, and with triangles that reach behind the camera sent through the game's
  clipper. What shows there is most likely the level as it was built: the trunk's model ends where the game's own
  75-degree view never looked, and the wall behind it is what is seen. A fix would be new art, not code.
