#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace krkrvita {
inline std::atomic<bool> half_images{false};
inline std::atomic<int> image_canvas_width{0}, image_canvas_height{0};

inline bool image_scale_active() {
    return half_images.load() &&
        (image_canvas_width.load() > 960 || image_canvas_height.load() > 544);
}

inline bool image_scale_eligible(int width, int height) {
    return image_scale_active() && width > 1 && height > 1 &&
        (width > 960 || height > 544);
}

inline std::uint32_t image_box_pixel(const std::uint32_t* pixels, int pitch,
                                    int width, int height, int x, int y) {
    unsigned alpha = 0, colors[3]{}, count = 0;
    for (int sy = y * 2; sy < std::min(y * 2 + 2, height); ++sy)
        for (int sx = x * 2; sx < std::min(x * 2 + 2, width); ++sx) {
            const auto p = pixels[sy * pitch + sx];
            const unsigned a = p >> 24;
            alpha += a;
            for (int c = 0; c < 3; ++c) colors[c] += ((p >> (c * 8)) & 255) * a;
            ++count;
        }
    std::uint32_t result = ((alpha + count / 2) / count) << 24;
    if (alpha) for (int c = 0; c < 3; ++c)
        result |= ((colors[c] + alpha / 2) / alpha) << (c * 8);
    return result;
}

inline int image_sample_axis(double logical, int logical_size, int physical_size) {
    return std::clamp(static_cast<int>((logical + 0.5) * physical_size / logical_size),
                      0, physical_size - 1);
}
}
