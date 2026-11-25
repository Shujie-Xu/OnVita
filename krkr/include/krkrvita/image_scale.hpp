#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <vector>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

namespace krkrvita {

// Physical pixels per logical pixel (num/den <= 1) of a reduced bitmap.
// A physical pixel p covers the logical pixels x with floor(x * num / den) == p,
// so a logical span [l, r) maps to the physical span [floor(l), end(r)).
struct BitmapScale {
    int num = 1, den = 1;

    bool reduced() const { return num < den; }
    bool operator==(const BitmapScale& other) const {
        return num == other.num && den == other.den;
    }
    bool operator!=(const BitmapScale& other) const { return !(*this == other); }
    int floor(int v) const { return div_floor(std::int64_t(v) * num, den); }
    int end(int v) const { return floor(v - 1) + 1; }
    int size(int v) const { return std::max(1, end(v)); }
    // Inverse edges: floor(left(p)) == p and end(right(p)) == p.
    int left(int p) const { return -div_floor(-std::int64_t(p) * den, num); }
    int right(int p) const { return left(p - 1) + 1; }
    double map(double v) const { return v * num / den; }

private:
    static int div_floor(std::int64_t a, std::int64_t b) {
        return static_cast<int>(a >= 0 ? a / b : -((-a + b - 1) / b));
    }
};

constexpr int display_width = 960, display_height = 544;
// CreateTexture2D flag for scratch textures that are addressed in physical pixels.
constexpr int physical_texture_flag = 0x100;
inline std::atomic<int> canvas_width{0}, canvas_height{0};

// Bitmaps created now keep the resolution the display can show.
inline BitmapScale bitmap_scale() {
    const int w = canvas_width.load(), h = canvas_height.load();
    if (w <= display_width && h <= display_height) return {};
    BitmapScale scale = std::int64_t(display_width) * h <= std::int64_t(display_height) * w
        ? BitmapScale{display_width, w} : BitmapScale{display_height, h};
    const int g = std::gcd(scale.num, scale.den);
    return {scale.num / g, scale.den / g};
}

inline constexpr auto image_scale_reciprocals = [] {
    std::array<std::uint32_t, 4096> values{};
    for (unsigned i = 1; i < values.size(); ++i) values[i] = UINT32_MAX / i;
    return values;
}();

inline unsigned image_scale_average(unsigned sum, unsigned divisor) {
    const unsigned value = sum + divisor / 2;
    if (divisor >= image_scale_reciprocals.size()) return value / divisor;
    // The rounded-down reciprocal gives the exact quotient or one less.
    const unsigned quotient = (std::uint64_t(value) * image_scale_reciprocals[divisor]) >> 32;
    return quotient + (value - quotient * divisor >= divisor);
}

#ifdef __ARM_NEON
inline uint32x4_t image_scale_average4(uint32x4_t sum, uint32x4_t divisor,
                                      uint32x4_t reciprocal) {
    const auto value = vaddq_u32(sum, vshrq_n_u32(divisor, 1));
    const auto quotient = vcombine_u32(
        vshrn_n_u64(vmull_u32(vget_low_u32(value), vget_low_u32(reciprocal)), 32),
        vshrn_n_u64(vmull_u32(vget_high_u32(value), vget_high_u32(reciprocal)), 32));
    const auto remainder = vsubq_u32(value, vmulq_u32(quotient, divisor));
    return vandq_u32(vsubq_u32(quotient, vcgeq_u32(remainder, divisor)),
                     vcgtq_u32(divisor, vdupq_n_u32(0)));
}

inline void image_scale_half4(const std::uint8_t* row0, const std::uint8_t* row1,
                              std::uint8_t* out) {
    const auto a = vld4_u8(row0), b = vld4_u8(row1);
    const auto alpha = vadd_u16(vpaddl_u8(a.val[3]), vpaddl_u8(b.val[3]));
    std::uint16_t divisors[4];
    vst1_u16(divisors, alpha);
    std::uint32_t reciprocals[4];
    bool opaque = true;
    for (int i = 0; i < 4; ++i) opaque &= divisors[i] == 1020;
    if (!opaque) for (int i = 0; i < 4; ++i)
        reciprocals[i] = image_scale_reciprocals[divisors[i]];
    uint8x8x4_t result;
    for (int c = 0; c < 3; ++c) {
        uint16x4_t color;
        if (opaque) {
            color = vshr_n_u16(vadd_u16(vadd_u16(vpaddl_u8(a.val[c]),
                vpaddl_u8(b.val[c])), vdup_n_u16(2)), 2);
        } else {
            const auto sum = vaddq_u32(vpaddlq_u16(vmull_u8(a.val[c], a.val[3])),
                                       vpaddlq_u16(vmull_u8(b.val[c], b.val[3])));
            color = vmovn_u32(image_scale_average4(sum, vmovl_u16(alpha),
                                                    vld1q_u32(reciprocals)));
        }
        result.val[c] = vmovn_u16(vcombine_u16(color, color));
    }
    const auto average_alpha = vshr_n_u16(vadd_u16(alpha, vdup_n_u16(2)), 2);
    result.val[3] = vmovn_u16(vcombine_u16(average_alpha, average_alpha));
    const auto low = vzip_u8(result.val[0], result.val[1]);
    const auto high = vzip_u8(result.val[2], result.val[3]);
    const auto packed = vzip_u16(vreinterpret_u16_u8(low.val[0]),
                                 vreinterpret_u16_u8(high.val[0]));
    vst1q_u8(out, vcombine_u8(vreinterpret_u8_u16(packed.val[0]),
                             vreinterpret_u8_u16(packed.val[1])));
}

[[gnu::noinline]] inline void image_scale_half_row(const std::uint8_t* row, int pitch,
                                                   std::uint8_t* out, int groups) {
    for (int i = 0; i < groups; ++i)
        image_scale_half4(row + i * 32, row + pitch + i * 32, out + i * 16);
}
#endif

inline std::uint32_t image_scale_small_rgba(const std::uint8_t* row, int pitch,
                                           int width, int height) {
    std::uint32_t p[4]{};
    std::memcpy(&p[0], row, 4);
    std::memcpy(&p[1], row + (width == 2 ? 4 : pitch), 4);
    const unsigned count = unsigned(width * height);
    if (count == 4) {
        std::memcpy(&p[2], row + pitch, 4);
        std::memcpy(&p[3], row + pitch + 4, 4);
    }
    if (!((p[0] | p[1] | p[2] | p[3]) >> 24)) return 0;
    if (((p[0] & p[1] & (count == 4 ? p[2] & p[3] : UINT32_MAX)) >> 24) == 255) {
        unsigned rb = 0, ga = 0;
        for (auto pixel : p) {
            rb += pixel & 0x00ff00ff;
            ga += (pixel >> 8) & 0x00ff00ff;
        }
        const unsigned bias = (count / 2) * 0x00010001;
        const unsigned shift = count == 4 ? 2 : 1;
        return (((rb + bias) >> shift) & 0x00ff00ff) |
               ((((ga + bias) >> shift) & 0x00ff00ff) << 8);
    }
    unsigned alpha = 0, sum[3]{};
    const auto add = [&](std::uint32_t pixel) {
        const unsigned a = pixel >> 24;
        alpha += a;
        for (int c = 0; c < 3; ++c) sum[c] += ((pixel >> (c * 8)) & 255) * a;
    };
    add(p[0]); add(p[1]);
    if (count == 4) { add(p[2]); add(p[3]); }
    std::uint32_t result = ((alpha + count / 2) >> (count == 4 ? 2 : 1)) << 24;
    const unsigned reciprocal = image_scale_reciprocals[alpha];
    for (int c = 0; c < 3; ++c) {
        const unsigned value = sum[c] + alpha / 2;
        const unsigned quotient = (std::uint64_t(value) * reciprocal) >> 32;
        result |= (quotient + (value - quotient * alpha >= alpha)) << (c * 8);
    }
    return result;
}

// Alpha-weighted box filter of the logical rectangle [left,right)x[top,bottom)
// (pixels points at its top-left) into the physical pixels it covers.
inline void reduce_pixels_prepared(const void* pixels, int pitch, int bytes, int left, int top,
                          int right, int bottom, void* physical, int physical_pitch,
                          BitmapScale scale, const std::vector<std::array<int, 2>>& columns) {
    if (left >= right || top >= bottom) return;
    const int first = scale.floor(left), end = scale.end(right);
    for (int py = scale.floor(top); py < scale.end(bottom); ++py) {
        const int y0 = std::max(top, scale.left(py)), y1 = std::min(bottom, scale.left(py + 1));
        auto* out = static_cast<std::uint8_t*>(physical) + std::int64_t(py) * physical_pitch;
        int px = first;
#ifdef __ARM_NEON
        if (bytes == 4 && scale.den == 2 * std::int64_t(scale.num) && y1 - y0 == 2) {
            const int start = first + (columns.front()[1] - columns.front()[0] != 2);
            const int stop = end - (columns.back()[1] - columns.back()[0] != 2);
            if (start == first && stop - start >= 4) {
                const auto* row = static_cast<const std::uint8_t*>(pixels) +
                    std::int64_t(y0 - top) * pitch + (columns.front()[0] - left) * 4;
                const int groups = (stop - start) / 4;
                image_scale_half_row(row, pitch, out + start * 4, groups);
                px += groups * 4;
            }
        }
#endif
        while (px < end) {
            const int x0 = columns[px - first][0], x1 = columns[px - first][1];
            const int output_x = px++;
            if (x1 - x0 == 1 && y1 - y0 == 1) {
                const auto* in = static_cast<const std::uint8_t*>(pixels) +
                    std::int64_t(y0 - top) * pitch + (x0 - left) * bytes;
                if (bytes == 1) out[output_x] = *in;
                else {
                    std::uint32_t pixel;
                    std::memcpy(&pixel, in, 4);
                    if (!(pixel >> 24)) pixel = 0;
                    std::memcpy(out + output_x * 4, &pixel, 4);
                }
                continue;
            }
            if (bytes == 4 && x1 - x0 <= 2 && y1 - y0 <= 2) {
                const auto* row = static_cast<const std::uint8_t*>(pixels) +
                    std::int64_t(y0 - top) * pitch + (x0 - left) * 4;
                const auto result = image_scale_small_rgba(row, pitch, x1 - x0, y1 - y0);
                std::memcpy(out + output_x * 4, &result, 4);
                continue;
            }
            unsigned count = 0, alpha = 0, sum[3]{};
            for (int y = y0; y < y1; ++y) {
                const auto* row = static_cast<const std::uint8_t*>(pixels) +
                    std::int64_t(y - top) * pitch + (x0 - left) * bytes;
                for (int x = x0; x < x1; ++x, row += bytes, ++count) {
                    if (bytes == 1) { alpha += row[0]; continue; }
                    std::uint32_t p;
                    std::memcpy(&p, row, 4);
                    const unsigned a = p >> 24;
                    alpha += a;
                    for (int c = 0; c < 3; ++c) sum[c] += ((p >> (c * 8)) & 255) * a;
                }
            }
            if (!count) continue;
            if (bytes == 1) { out[output_x] = std::uint8_t(image_scale_average(alpha, count)); continue; }
            std::uint32_t result = image_scale_average(alpha, count) << 24;
            if (alpha) for (int c = 0; c < 3; ++c)
                result |= image_scale_average(sum[c], alpha) << (c * 8);
            std::memcpy(out + output_x * 4, &result, 4);
        }
    }
}

inline void reduce_pixels(const void* pixels, int pitch, int bytes, int left, int top,
                          int right, int bottom, void* physical, int physical_pitch,
                          BitmapScale scale) {
    if (left >= right || top >= bottom) return;
    const int first = scale.floor(left), end = scale.end(right);
    std::vector<std::array<int, 2>> columns(end - first);
    for (int px = first; px < end; ++px)
        columns[px - first] = {{std::max(left, scale.left(px)),
                               std::min(right, scale.left(px + 1))}};
    reduce_pixels_prepared(pixels, pitch, bytes, left, top, right, bottom,
                          physical, physical_pitch, scale, columns);
}

// Nearest expansion of physical pixels into a logical width x height image.
inline void expand_pixels(const void* physical, int physical_pitch, int bytes, int width,
                          int height, void* pixels, int pitch, BitmapScale scale) {
    if (width <= 0 || height <= 0) return;
    std::vector<int> columns(width);
    for (int x = 0; x < width; ++x) columns[x] = scale.floor(x) * bytes;
    int previous = -1;
    for (int y = 0; y < height; ++y) {
        const int sy = scale.floor(y);
        const auto* in = static_cast<const std::uint8_t*>(physical) +
            std::int64_t(sy) * physical_pitch;
        auto* out = static_cast<std::uint8_t*>(pixels) + std::int64_t(y) * pitch;
        if (sy == previous) std::memcpy(out, out - pitch, std::size_t(width) * bytes);
        else for (int x = 0; x < width; ++x) {
            if (bytes == 1) out[x] = in[columns[x]];
            else if (bytes == 4) std::memcpy(out + x * 4, in + columns[x], 4);
            else std::copy_n(in + columns[x], bytes, out + x * bytes);
        }
        previous = sy;
    }
}

}
