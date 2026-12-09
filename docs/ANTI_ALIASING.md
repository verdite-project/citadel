# Anti-aliasing

`--antialias MODE` (or `"antialias"` in settings.json) smooths the picture's jagged edges. As Holyland's, it runs
over the finished picture at the renderer's resolution, after the scanout makes it and before anything reads it
(the window, a read-back, `--dump-frames`).

| Mode   | What it does |
|--------|--------------|
| `off`  | The picture as drawn. The default: the PS2's look, pixel for pixel. |
| `fxaa` | FXAA (the "quality" form, as Holyland's `pcr_fxaa.h`): where the brightness changes sharply, it finds the edge's direction and blends across it. Cheap; softens fine texture a little. |
| `smaa` | SMAA 1x (the reference implementation, `third_party/smaa`, at its HIGH preset, as Holyland's): finds edges, works out each edge's shape from lookup textures, and blends along it. Sharper than FXAA: texture is left alone. |

Only the scene renderer (the default) has it. With `--renderer native` or `gs` the option is said in the log and the
picture is drawn as it is.

## How

`port/include/port/antialias.h` is the methods' table, by number and name. The scene renderer
(`port/gs/scene/scn_vulkan.cpp`, `record_shown`) has the scanout draw into a second image per picture slot (made the
first time a method is on) and runs the method from it into the slot's picture: `shaders/scn_fxaa.comp`, or SMAA's
three passes (`shaders/scn_smaa_*.comp`, `scn_smaa.glsl`), whose edge and weight images and lookup textures are made
at its first use and shared by the slots. Reads are kept inside the picture, so its edges do not blend with what is
past them. Holyland runs these as fragment passes; here they are compute, so SMAA's edge pass writes "no edge"
where the reference discards the pixel.

## Not yet (Holyland has them)

- SMAA T2x (the temporal one: the 3D jittered each frame, the last picture reprojected). It needs each pixel's
  motion and the 3D moved by a sub-pixel each frame, which Holyland's renderer has and Citadel's does not yet.
- Anisotropic filtering. The scene renderer filters textures itself, as the GS does (`scn_filter.glsl`), so the GPU's
  own anisotropic filtering does not apply as it does in Holyland's renderer.
