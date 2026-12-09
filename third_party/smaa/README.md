# SMAA (third party)

Jorge Jimenez et al.'s SMAA, from https://github.com/iryoku/smaa at commit
`71c806a838bdd7d517df19192a20f0c61b3ca29d` (2013-11-06), MIT (`LICENSE.txt`), as Holyland has it. Copied unchanged:

- `SMAA.hlsl`: the method, included by `port/gs/scene/shaders/scn_smaa.glsl` as GLSL (`SMAA_GLSL_4`);
- `Textures/AreaTex.h`, `Textures/SearchTex.h`: its lookup textures, uploaded by `port/gs/scene/scn_vulkan.cpp`.

Used by the scene renderer's SMAA (`PORT_AA_SMAA`, docs/ANTI_ALIASING.md). Take a newer commit by copying the three
files again (the textures and the shader change together) and naming the commit here.
