#pragma once

// TLG reconstruction follows TVP2, Copyright (C) 2000-2007 W.Dee and
// contributors. See the pinned Yuri source's LICENSE.
#include <cstdint>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace krkrvita {

template<int Channels>
inline void compose_tlg5(std::uint8_t* output, const std::uint8_t* upper,
                         std::uint8_t* const* planes, int width) {
    unsigned carry[4]{};
    int x = 0;
#ifdef __ARM_NEON
    auto previous = vdup_n_u8(0);
    uint8x8_t last[4] = {previous, previous, previous, previous};
    for (; x + 8 <= width; x += 8) {
        uint8x8x4_t value;
        value.val[1] = vld1_u8(planes[1] + x);
        value.val[0] = vadd_u8(vld1_u8(planes[2] + x), value.val[1]);
        value.val[2] = vadd_u8(vld1_u8(planes[0] + x), value.val[1]);
        if constexpr (Channels == 4) value.val[3] = vld1_u8(planes[3] + x);
        const auto up = vld4_u8(upper + x * 4);
        for (int c = 0; c < Channels; ++c) {
            auto p = value.val[c];
            p = vadd_u8(p, vext_u8(previous, p, 7));
            p = vadd_u8(p, vext_u8(previous, p, 6));
            p = vadd_u8(p, vext_u8(previous, p, 4));
            last[c] = vadd_u8(p, vdup_n_u8(vget_lane_u8(last[c], 7)));
            value.val[c] = vadd_u8(last[c], up.val[c]);
        }
        if constexpr (Channels == 3) value.val[3] = vdup_n_u8(255);
        vst4_u8(output + x * 4, value);
    }
    for (int c = 0; c < Channels; ++c) carry[c] = vget_lane_u8(last[c], 7);
#endif
    for (; x < width; ++x) {
        const unsigned delta[4] = {unsigned(planes[2][x]) + planes[1][x],
            planes[1][x], unsigned(planes[0][x]) + planes[1][x],
            Channels == 4 ? unsigned(planes[3][x]) : 0};
        for (int c = 0; c < Channels; ++c) {
            carry[c] += delta[c];
            output[x * 4 + c] = std::uint8_t(carry[c] + upper[x * 4 + c]);
        }
        if constexpr (Channels == 3) output[x * 4 + 3] = 255;
    }
}

template<class Composer>
inline void select_tlg5_compose(bool enabled, Composer& rgb, Composer& rgba) {
    if (enabled) {
        rgb = compose_tlg5<3>;
        rgba = compose_tlg5<4>;
    }
}

}
