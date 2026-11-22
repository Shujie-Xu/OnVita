#undef NDEBUG
#include "krkrvita/image_scale.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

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
    std::puts("image scale: display ratio, edge mapping and inverse, alpha box, lossless expand/reduce round trip PASS");
}
