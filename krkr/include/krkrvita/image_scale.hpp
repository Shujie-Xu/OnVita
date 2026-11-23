#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <numeric>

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

// Alpha-weighted box filter of the logical rectangle [left,right)x[top,bottom)
// (pixels points at its top-left) into the physical pixels it covers.
inline void reduce_pixels(const void* pixels, int pitch, int bytes, int left, int top,
                          int right, int bottom, void* physical, int physical_pitch,
                          BitmapScale scale) {
    for (int py = scale.floor(top); py < scale.end(bottom); ++py) {
        const int y0 = std::max(top, scale.left(py)), y1 = std::min(bottom, scale.left(py + 1));
        auto* out = static_cast<std::uint8_t*>(physical) + std::int64_t(py) * physical_pitch;
        for (int px = scale.floor(left); px < scale.end(right); ++px) {
            const int x0 = std::max(left, scale.left(px)), x1 = std::min(right, scale.left(px + 1));
            unsigned count = 0, alpha = 0, sum[3]{};
            for (int y = y0; y < y1; ++y) {
                const auto* row = static_cast<const std::uint8_t*>(pixels) +
                    std::int64_t(y - top) * pitch + (x0 - left) * bytes;
                for (int x = x0; x < x1; ++x, row += bytes, ++count) {
                    if (bytes == 1) { alpha += row[0]; continue; }
                    std::uint32_t p;
                    std::copy(row, row + 4, reinterpret_cast<std::uint8_t*>(&p));
                    const unsigned a = p >> 24;
                    alpha += a;
                    for (int c = 0; c < 3; ++c) sum[c] += ((p >> (c * 8)) & 255) * a;
                }
            }
            if (!count) continue;
            if (bytes == 1) { out[px] = std::uint8_t((alpha + count / 2) / count); continue; }
            std::uint32_t result = ((alpha + count / 2) / count) << 24;
            if (alpha) for (int c = 0; c < 3; ++c)
                result |= ((sum[c] + alpha / 2) / alpha) << (c * 8);
            std::copy(reinterpret_cast<const std::uint8_t*>(&result),
                      reinterpret_cast<const std::uint8_t*>(&result) + 4, out + px * 4);
        }
    }
}

// Nearest expansion of physical pixels into a logical width x height image.
inline void expand_pixels(const void* physical, int physical_pitch, int bytes, int width,
                          int height, void* pixels, int pitch, BitmapScale scale) {
    for (int y = 0; y < height; ++y) {
        const auto* in = static_cast<const std::uint8_t*>(physical) +
            std::int64_t(scale.floor(y)) * physical_pitch;
        auto* out = static_cast<std::uint8_t*>(pixels) + std::int64_t(y) * pitch;
        for (int x = 0; x < width; ++x)
            std::copy(in + scale.floor(x) * bytes, in + scale.floor(x) * bytes + bytes,
                      out + x * bytes);
    }
}

}
