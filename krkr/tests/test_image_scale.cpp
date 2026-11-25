#undef NDEBUG
#include "krkrvita/image_scale.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

static void reference_reduce(const void* pixels, int pitch, int bytes, int left, int top,
                             int right, int bottom, void* physical, int physical_pitch,
                             krkrvita::BitmapScale scale) {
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

static void reference_expand(const void* physical, int physical_pitch, int bytes, int width,
                             int height, void* pixels, int pitch, krkrvita::BitmapScale scale) {
    for (int y = 0; y < height; ++y) {
        const auto* in = static_cast<const std::uint8_t*>(physical) +
            std::int64_t(scale.floor(y)) * physical_pitch;
        auto* out = static_cast<std::uint8_t*>(pixels) + std::int64_t(y) * pitch;
        for (int x = 0; x < width; ++x)
            std::copy(in + scale.floor(x) * bytes, in + scale.floor(x) * bytes + bytes,
                      out + x * bytes);
    }
}

static void compare_filters() {
    using namespace krkrvita;
    unsigned state = 1, cases = 0;
    const auto random = [&] { state = state * 1664525u + 1013904223u; return state; };
    for (const auto scale : {BitmapScale{1, 1}, {3, 4}, {1, 2}, {1, 4},
                             {68, 75}, {5, 13}, {1, 8}, {1, 17}, {2, 4},
                             {2, 3}, {7, 10}, {960, 2120}})
    for (const auto size : {std::array<int, 2>{1, 1}, {2, 3}, {7, 5},
                            {33, 19}, {128, 97}, {67, 61}, {16, 2}, {17, 3},
                            {18, 4}, {31, 7}})
    for (const auto origin : {std::array<int, 2>{0, 0}, {5, 9}, {-3, -2}})
    for (int bytes : {1, 4}) for (int pattern = 0; pattern < 5; ++pattern) {
        const int w = size[0], h = size[1], left = origin[0], top = origin[1];
        const int source_pitch = w * bytes + 7;
        std::vector<std::uint8_t> source(source_pitch * h + 2, 0x6d);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const unsigned value = random();
            auto* pixel = source.data() + 1 + y * source_pitch + x * bytes;
            if (bytes == 1) *pixel = pattern == 0 ? 0 : pattern == 1 ? 255 : value >> 24;
            else {
                std::uint32_t rgba = value;
                if (pattern == 0) rgba &= 0xffffff;
                if (pattern == 1) rgba |= 0xff000000;
                if (pattern == 2) rgba = (rgba & 0xffffff) | (((x + y) & 1) ? 0xff000000 : 0);
                if (pattern == 3) rgba = (rgba & 0xffffff) | (((x + y) & 1) ? 0x01000000 : 0xfe000000);
                std::memcpy(pixel, &rgba, 4);
            }
        }
        const int output_pitch = (scale.size(std::max(0, left + w)) + 20) * bytes + 11;
        const int output_height = scale.size(std::max(0, top + h)) + 20;
        std::vector<std::uint8_t> actual(output_pitch * output_height + 2, 0x6d), expected = actual;
        const bool reversed = pattern == 3;
        const int input_offset = 1 + (reversed ? (h - 1) * source_pitch : 0);
        const int output_offset = 1 + (reversed ? output_height - 9 : 8) * output_pitch + 8 * bytes;
        const int sp = reversed ? -source_pitch : source_pitch;
        const int dp = reversed ? -output_pitch : output_pitch;
        reference_reduce(source.data() + input_offset, sp, bytes, left, top, left + w, top + h,
                         expected.data() + output_offset, dp, scale);
        reduce_pixels(source.data() + input_offset, sp, bytes, left, top, left + w, top + h,
                      actual.data() + output_offset, dp, scale);
        assert(actual == expected);

        const int physical_pitch = scale.size(w) * bytes + 7;
        const int physical_height = scale.size(h);
        std::vector<std::uint8_t> physical(physical_pitch * physical_height + 2);
        for (auto& v : physical) v = random() >> 24;
        actual.assign(source.size(), 0x6d); expected = actual;
        const auto* input = physical.data() + 1 + (reversed ? (physical_height - 1) * physical_pitch : 0);
        reference_expand(input, reversed ? -physical_pitch : physical_pitch, bytes, w, h,
                         expected.data() + input_offset, sp, scale);
        expand_pixels(input, reversed ? -physical_pitch : physical_pitch, bytes, w, h,
                      actual.data() + input_offset, sp, scale);
        assert(actual == expected);
        ++cases;
    }
    for (unsigned divisor = 1; divisor <= 1020; ++divisor)
        for (unsigned color = 0; color <= 255; ++color)
            for (unsigned remainder : {0u, divisor / 2, divisor - 1}) {
                const unsigned sum = color * divisor + remainder;
                assert(image_scale_average(sum, divisor) == (sum + divisor / 2) / divisor);
            }
#ifdef __ARM_NEON
    for (unsigned base = 0; base <= 1020; base += 4)
        for (unsigned color : {0u, 1u, 127u, 254u, 255u})
            for (unsigned offset = 0; offset < 3; ++offset) {
                std::uint32_t sums[4], divisors[4], reciprocals[4], result[4];
                for (unsigned lane = 0; lane < 4; ++lane) {
                    const unsigned d = std::min(base + lane, 1020u);
                    divisors[lane] = d;
                    sums[lane] = color * d + (offset == 0 ? 0 : offset == 1 ? d / 2 : d ? d - 1 : 0);
                    reciprocals[lane] = image_scale_reciprocals[d];
                }
                vst1q_u32(result, image_scale_average4(vld1q_u32(sums),
                    vld1q_u32(divisors), vld1q_u32(reciprocals)));
                for (unsigned lane = 0; lane < 4; ++lane)
                    assert(result[lane] == (divisors[lane] ?
                        (sums[lane] + divisors[lane] / 2) / divisors[lane] : 0));
            }
    std::puts("IMAGE_SCALE_NEON_PASS four-lanes/all-alpha-sums/zero/rounding-boundaries");
#endif
    for (unsigned divisor = 1; divisor <= 8192; ++divisor)
        for (unsigned sum : {0u, 1u, divisor - 1, divisor, divisor * 255,
                              UINT32_MAX, UINT32_MAX - divisor / 2, random()})
            assert(image_scale_average(sum, divisor) == (sum + divisor / 2) / divisor);
    for (unsigned divisor : {65535u, 65536u, UINT32_MAX})
        for (unsigned sum : {0u, 1u, UINT32_MAX, random()})
            assert(image_scale_average(sum, divisor) == (sum + divisor / 2) / divisor);
    for (const auto scale : {BitmapScale{3, 4}, {1, 2}}) {
        reduce_pixels(nullptr, 0, 4, 1, 1, 1, 7, nullptr, 0, scale);
        reduce_pixels(nullptr, 0, 4, 1, 1, 7, 1, nullptr, 0, scale);
        reduce_pixels(nullptr, 0, 4, 7, 7, 1, 1, nullptr, 0, scale);
        expand_pixels(nullptr, 0, 4, 0, 7, nullptr, 0, scale);
        expand_pixels(nullptr, 0, 4, 7, 0, nullptr, 0, scale);
        expand_pixels(nullptr, 0, 4, -1, -1, nullptr, 0, scale);
    }
    std::printf("IMAGE_SCALE_ORACLE_PASS cases=%u gray/RGBA/alpha/ratios/partial/negative-origin/padded/unaligned/negative-pitch max_channel_difference=0\n", cases);
    std::puts("IMAGE_SCALE_DIVIDE_PASS reciprocal-boundaries/32-bit-wrap/fallback/empty/inverted");
}

int main() {
    using namespace krkrvita;
    canvas_width = 960; canvas_height = 544;
    assert(!bitmap_scale().reduced());
    canvas_width = 1920; canvas_height = 1080;
    assert(bitmap_scale() == (BitmapScale{1, 2}));
    canvas_width = 1280; canvas_height = 720;
    assert(bitmap_scale() == (BitmapScale{3, 4}));
    canvas_width = 800; canvas_height = 600;
    assert(bitmap_scale() == (BitmapScale{68, 75}));

    const BitmapScale s{3, 4};
    assert(s.size(1920) == 1440 && s.size(1) == 1 && s.size(7) == 5);
    assert(s.floor(-1) == -1 && s.end(0) == 0 && s.floor(7) == 5 && s.end(7) == 5);
    for (int p = -20; p < 20; ++p) {
        assert(s.floor(s.left(p)) == p && s.end(s.right(p)) == p);
        assert(s.left(p) <= s.right(p + 1));
    }

    const std::uint32_t alpha[] = {0x000000ff, 0x000000ff, 0x000000ff, 0xffff0000};
    std::uint32_t out = 0;
    reduce_pixels(alpha, 8, 4, 0, 0, 2, 2, &out, 4, {1, 2});
    assert(out == 0x40ff0000);

    const int w = 7, h = 5, pw = s.size(w), ph = s.size(h);
    std::vector<std::uint8_t> gray(w * h), physical(pw * ph), expanded(w * h);
    for (int i = 0; i < w * h; ++i) gray[i] = std::uint8_t(i * 7);
    reduce_pixels(gray.data(), w, 1, 0, 0, w, h, physical.data(), pw, s);
    for (int py = 0; py < ph; ++py) for (int px = 0; px < pw; ++px) {
        unsigned sum = 0, count = 0;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
            if (s.floor(x) == px && s.floor(y) == py) sum += gray[y * w + x], ++count;
        assert(count && physical[py * pw + px] == (sum + count / 2) / count);
    }
    expand_pixels(physical.data(), pw, 1, w, h, expanded.data(), w, s);
    std::vector<std::uint8_t> again(pw * ph);
    reduce_pixels(expanded.data(), w, 1, 0, 0, w, h, again.data(), pw, s);
    assert(again == physical);
    compare_filters();
    std::puts("image scale: display ratio, edge mapping and inverse, alpha box, lossless expand/reduce round trip PASS");
}
