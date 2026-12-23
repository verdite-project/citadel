// The GS's blend as the GPU's (scn_blend.h).
#include "scn_blend.h"

namespace scn {
namespace {

// A coefficient: k = c * C + one (c, one each -1, 0 or 1)
struct Coef {
    int c = 0, one = 0;
};

} // namespace

BlendChoice choose_blend(uint64_t alpha) {
    auto sel = [&](int lo) { return static_cast<uint32_t>((alpha >> lo) & 3u); };
    return choose_blend(sel(0), sel(2), sel(4), sel(6));
}

BlendChoice choose_blend(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    BlendChoice out;
    Coef ks, kd;

    out.enable = true;
    out.c = c == 0 ? BlendC::source_alpha : c == 1 ? BlendC::dest_alpha : BlendC::fix;
    // (A - B) * C + D, with 0 Cs, 1 Cd, 2 zero
    auto add = [&](uint32_t which, int c_part, int one_part) {
        Coef *k = which == 0 ? &ks : which == 1 ? &kd : nullptr;
        if (k != nullptr) {
            k->c += c_part;
            k->one += one_part;
        }
    };
    add(a, 1, 0);
    add(b, -1, 0);
    add(d, 0, 1);
    if (out.c == BlendC::dest_alpha && (ks.c != 0 || kd.c != 0)) {
        out.exact = false; // Ad: drawn as if it were As
        out.c = BlendC::source_alpha;
    }
    // the source: Cs * |ks|, its sign taken by the operation
    // (a coefficient is negative, for C from 0 to 1, when its constant part is, or it is -C)
    auto negative = [](const Coef &k) { return k.one < 0 || (k.one == 0 && k.c < 0); };
    int sign_s = 1;
    if (negative(ks)) {
        sign_s = -1;
        ks.c = -ks.c;
        ks.one = -ks.one;
    }
    if (ks.c == 0 && ks.one == 0) {
        out.source = SourceScale::zero;
    } else if (ks.c == 0 && ks.one == 1) {
        out.source = SourceScale::one;
    } else if (ks.c == 1 && ks.one == 0) {
        out.source = SourceScale::c;
    } else if (ks.c == -1 && ks.one == 1) {
        out.source = SourceScale::one_minus_c;
    } else {
        out.source = SourceScale::one; // 1 + C: not met
        out.exact = false;
    }
    // the destination: Cd * kd, its sign taken by the operation
    int sign_d = 1;
    if (negative(kd)) {
        sign_d = -1;
        kd.c = -kd.c;
        kd.one = -kd.one;
    }
    if (kd.c == 0 && kd.one == 0) {
        out.dest = DestFactor::zero;
    } else if (kd.c == 0 && kd.one == 1) {
        out.dest = DestFactor::one;
    } else if (kd.c == 1 && kd.one == 0) {
        out.dest = DestFactor::c;
    } else if (kd.c == -1 && kd.one == 1) {
        out.dest = DestFactor::one_minus_c;
    } else {
        out.dest = DestFactor::one; // 1 + C: not met
        out.exact = false;
    }
    if (sign_s > 0 && sign_d > 0) {
        out.op = BlendOp::add;
    } else if (sign_s > 0) {
        out.op = BlendOp::subtract;
    } else if (sign_d > 0) {
        out.op = BlendOp::reverse_subtract;
    } else {
        // -S - Cd * kd: always 0 or less, which the colour clamp makes 0
        out.source = SourceScale::zero;
        out.dest = DestFactor::zero;
        out.op = BlendOp::add;
    }
    return out;
}

} // namespace scn
