/* The native renderer's memory layout (port/gs/native/gs_swizzle.c) against paraLLEl-GS's (third_party, the
   reference renderer; only this test uses its header). Every format, two buffer widths, block-aligned bases. */
#include <cstdio>

#include <vulkan/vulkan.h>

#include "muglm/muglm_impl.hpp"
#include "shaders/swizzle_utils.h"

extern "C" {
#include "gs_swizzle.h"
}

int main() {
    static const uint32_t formats[] = {GS_PSMCT32, GS_PSMCT24, GS_PSMCT16, GS_PSMCT16S, GS_PSMT8,  GS_PSMT4,
                                       GS_PSMT8H,  GS_PSMT4HL, GS_PSMT4HH, GS_PSMZ32,   GS_PSMZ24, GS_PSMZ16,
                                       GS_PSMZ16S};
    static const uint32_t widths[] = {2, 10};
    static const uint32_t bases[] = {0, 32, 0x1A40};
    int failures = 0;

    for (uint32_t psm : formats) {
        GsLayout layout = gs_layout_of(psm);

        for (uint32_t width : widths) {
            for (uint32_t base : bases) {
                for (uint32_t y = 0; y < 256 && failures < 20; y++) {
                    for (uint32_t x = 0; x < width * 64 && failures < 20; x++) {
                        uint32_t want = ParallelGS::swizzle_PS2(x, y, base, width, psm, GS_VRAM_BYTES - 1);
                        uint32_t got = gs_swizzle_address(layout, base, width, x, y);

                        if (got != want) {
                            std::fprintf(stderr, "psm %02x width %u base %u (%u, %u): %u, want %u\n", psm, width,
                                         base, x, y, got, want);
                            failures++;
                        }
                    }
                }
            }
        }
    }
    if (failures) {
        return 1;
    }
    std::puts("gs_swizzle: ok");
    return 0;
}
