/* Anisotropic filtering (Holyland's --native-aniso): up to this many reads along a pixel's footprint on a texture, for
   floors and walls seen at a grazing angle (--anisotropy, settings.json's "anisotropy"). 1 is off: the PS2's bilinear.
   The scene renderer has it (port/gs/scene/scn_vulkan.cpp, "grazing" reads): the 3D's bilinear textures read by the
   GPU's own filter, at the level their footprint wants of smaller levels made on the GPU. */
#ifndef PORT_ANISOTROPY_H
#define PORT_ANISOTROPY_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_ANISO_OFF = 1, /* the PS2's: bilinear at the texture's one level */
    PORT_ANISO_MOST = 16
};

/* 1 when taps is one the option takes: 1, 2, 4, 8 or 16 */
static inline int port_anisotropy_valid(long taps) {
    return taps >= PORT_ANISO_OFF && taps <= PORT_ANISO_MOST && (taps & (taps - 1)) == 0;
}

#ifdef __cplusplus
}
#endif

#endif
