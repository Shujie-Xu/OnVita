// Host check of reduced-resolution bitmaps against the generated Vita sources.
//
// The same 1920x1080 scene is built twice through the real Yuri bitmap,
// render-manager and layer code: once at scale 1 and once with the canvas
// reduced to the Vita display. The reduced frame is compared with the
// scale-1 frame reduced by the same box filter, and bitmap bytes and
// compositing time are reported for the retail layer set.

#include "tjsCommHead.h"

#define private public
#define protected public
#include "LayerIntf.h"
#include "LayerManager.h"
#undef protected
#undef private

#include "LayerTreeOwner.h"
#include "RenderManager.h"
#include "krkrvita/image_scale.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

extern "C" bool krkrvita_yuri_get_software_surface(iTVPTexture2D*, const void**, int*, int*, int*);
extern void TVPInitTVPGL();

namespace {

int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}

constexpr int kWidth = 1920, kHeight = 1080;

class Owner : public iTVPLayerTreeOwner {
public:
    void TJS_INTF_METHOD RegisterLayerManager(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD UnregisterLayerManager(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD StartBitmapCompletion(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD NotifyBitmapCompleted(iTVPLayerManager*, tjs_int, tjs_int, tTVPBaseTexture*,
                                               const tTVPRect&, tTVPLayerType, tjs_int) override {}
    void TJS_INTF_METHOD EndBitmapCompletion(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD SetMouseCursor(iTVPLayerManager*, tjs_int) override {}
    void TJS_INTF_METHOD GetCursorPos(iTVPLayerManager*, tjs_int& x, tjs_int& y) override { x = y = 0; }
    void TJS_INTF_METHOD SetCursorPos(iTVPLayerManager*, tjs_int, tjs_int) override {}
    void TJS_INTF_METHOD ReleaseMouseCapture(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD SetHint(iTVPLayerManager*, iTJSDispatch2*, const ttstr&) override {}
    void TJS_INTF_METHOD NotifyLayerResize(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD NotifyLayerImageChange(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD SetAttentionPoint(iTVPLayerManager*, tTJSNI_BaseLayer*, tjs_int, tjs_int) override {}
    void TJS_INTF_METHOD DisableAttentionPoint(iTVPLayerManager*) override {}
    void TJS_INTF_METHOD SetImeMode(iTVPLayerManager*, tjs_int) override {}
    void TJS_INTF_METHOD ResetImeMode(iTVPLayerManager*) override {}
    iTJSDispatch2* TJS_INTF_METHOD GetOwnerNoAddRef() const override { return nullptr; }
};

class Layer : public tTJSNI_BaseLayer {
public:
    iTVPBaseBitmap* image() { return MainImage; }
    void attach(tTVPLayerManager* manager, Layer* parent, const tTVPRect& bounds, tTVPLayerType type) {
        Manager = manager;
        if (parent) SetParent(parent);
        SetBounds(bounds);
        SetType(type);
        SetVisible(true);
    }
};

size_t bitmap_bytes(iTVPBaseBitmap& bitmap) {
    auto* texture = bitmap.GetTexture();
    return size_t(texture->GetInternalWidth()) * texture->GetInternalHeight() * (bitmap.Is32BPP() ? 4 : 1);
}

struct Frame {
    std::vector<tjs_uint32> pixels;
    int width = 0, height = 0;
};

Frame physical_frame(iTVPBaseBitmap& bitmap) {
    const void* pixels; int pitch, width, height;
    krkrvita_yuri_get_software_surface(bitmap.GetTexture(), &pixels, &pitch, &width, &height);
    Frame frame{std::vector<tjs_uint32>(size_t(width) * height), width, height};
    for (int y = 0; y < height; ++y)
        std::copy_n(reinterpret_cast<const tjs_uint32*>(static_cast<const char*>(pixels) + y * pitch),
                    width, frame.pixels.begin() + size_t(y) * width);
    return frame;
}

// Every operation the retail scene uses, in logical 1920x1080 units.
struct Scene {
    Owner owner;
    tTVPLayerManager manager{&owner};
    Layer primary, base, message, fader;
    std::unique_ptr<tTVPBaseTexture> art, rule;
    std::unique_ptr<tTVPBaseBitmap> province;

    Scene() {
        primary.attach(&manager, nullptr, tTVPRect(0, 0, kWidth, kHeight), ltOpaque);
        manager.AttachPrimary(&primary);
        base.attach(&manager, &primary, tTVPRect(0, 0, kWidth, kHeight), ltOpaque);
        message.attach(&manager, &primary, tTVPRect(0, 432, kWidth, 1080), ltAlpha);
        fader.attach(&manager, &primary, tTVPRect(0, 0, kWidth, kHeight), ltAlpha);

        // Plugin-style direct writes through the scanline interface.
        art.reset(new tTVPBaseTexture(kWidth, kHeight));
        for (int y = 0; y < kHeight; ++y) {
            auto* row = static_cast<tjs_uint32*>(art->GetScanLineForWrite(y));
            for (int x = 0; x < kWidth; ++x)
                row[x] = 0xff000000u | (x * 255 / kWidth) << 16 | (y * 255 / kHeight) << 8 | ((x ^ y) & 0x80);
        }
        rule.reset(new tTVPBaseTexture(kWidth, kHeight, 8));
        for (int y = 0; y < kHeight; ++y) {
            auto* row = static_cast<tjs_uint8*>(rule->GetScanLineForWrite(y));
            for (int x = 0; x < kWidth; ++x) row[x] = static_cast<tjs_uint8>(x * 255 / kWidth);
        }

        auto& bg = *base.image();
        bg.CopyRect(0, 0, art.get(), tTVPRect(0, 0, kWidth, kHeight));
        bg.StretchBlt(tTVPRect(0, 0, kWidth, kHeight), tTVPRect(100, 100, 900, 550), art.get(),
                      tTVPRect(0, 0, kWidth, kHeight), bmCopy, 255, false, stFastLinear);
        const tTVPPointD corners[] = {{1200, 80}, {1800, 200}, {1080, 500}};
        bg.AffineBlt(tTVPRect(0, 0, kWidth, kHeight), art.get(), tTVPRect(0, 0, 640, 360), corners,
                     bmAlpha, 255, nullptr, false, stFastLinear);
        bg.FillColor(tTVPRect(50, 700, 650, 1000), 0x3060c0, 160);
        bg.Fill(tTVPRect(700, 700, 1300, 1000), 0xffe0e0e0);
        bg.LRFlip(tTVPRect(1400, 600, 1900, 1050));

        // Universal (rule) transition into the base layer.
        iTVPRenderMethod* univ = TVPGetRenderManager()->GetRenderMethod("UnivTransBlend");
        univ->SetParameterInt(univ->EnumParameterID("vague"), 64);
        univ->SetParameterInt(univ->EnumParameterID("phase"), 160);
        tRenderTexRectArray::Element transition[] = {
            {art->GetTexture(), tTVPRect(0, 0, kWidth, kHeight)},
            {bg.GetTexture(), tTVPRect(0, 0, kWidth, kHeight)},
            {rule->GetTexture(), tTVPRect(0, 0, kWidth, kHeight)}};
        TVPGetRenderManager()->OperateRect(univ, bg.GetTextureForRender(false, nullptr), nullptr,
            tTVPRect(0, 0, kWidth, kHeight), tRenderTexRectArray(transition));

        auto& text = *message.image();
        text.Fill(tTVPRect(0, 0, kWidth, 648), 0x00000000);
        text.FillColorOnAlpha(tTVPRect(40, 40, 1880, 608), 0x101020, 192);
        tTVPFont font = text.GetFont();
        font.Height = 48;
        text.SetFont(font);
        text.DrawText(tTVPRect(0, 0, kWidth, 648), 80, 80, TJS_W("Logical 1920x1080 text, physical glyphs"),
                      0xffffff, bmAlphaOnAlpha, 255, true, true, 255, 0x000000, 0, 2, 2);
        text.SetPoint(10, 10, 0xff00ff00);

        fader.image()->Fill(tTVPRect(0, 0, kWidth, kHeight), 0x80000000);
        fader.SetOpacity(128);

        province.reset(new tTVPBaseBitmap(kWidth, kHeight, 8));
        province->Fill(tTVPRect(0, 0, kWidth, kHeight), 0);
        province->Fill(tTVPRect(400, 300, 800, 500), 3);
    }

    Frame frame() {
        primary.Update(false);
        manager.UpdateToDrawDevice();
        return physical_frame(*manager.GetDrawBuffer());
    }
};

Frame run(bool reduced, size_t& scene_bytes, double& composite_ms, double& set_ms, size_t& set_bytes) {
    krkrvita::canvas_width = reduced ? kWidth : 0;
    krkrvita::canvas_height = reduced ? kHeight : 0;
    Scene scene;
    check(scene.base.image()->GetWidth() == kWidth && scene.message.image()->GetHeight() == 648,
          "layers keep logical sizes");
    check(scene.message.image()->GetPoint(10, 10) == 0xff00ff00u, "setMainPixel/getMainPixel round trip");
    check(scene.province->GetPoint(500, 400) == 3 && scene.province->GetPoint(399, 400) == 0,
          "province hit test in logical units");

    // Direct writable buffer: a logical shadow exists only until the next render.
    auto& raw = *scene.art;
    const tjs_uint32 original = raw.GetPoint(9, 7);
    static_cast<tjs_uint32*>(raw.GetScanLineForWrite(7))[9] = 0xff123456u;
    check(raw.GetPoint(9, 7) == 0xff123456u, "scanline write visible through GetPoint");
    check(raw.GetPitchBytes() >= kWidth * 4, "mainImageBufferPitch is logical");
    raw.Fill(tTVPRect(0, 0, 1, 1), 0xff000000u);
    check(raw.GetPoint(9, 7) != original, "scanline write folded into the stored pixels");
    scene_bytes = bitmap_bytes(raw);

    Frame frame = scene.frame();
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 30; ++i) {
        scene.fader.SetOpacity(64 + (i & 1) * 64);
        scene.frame();
    }
    composite_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30;

    // Retail layer set at the point of exhaustion.
    std::vector<std::unique_ptr<tTVPBaseTexture>> set;
    for (int i = 0; i < 6; ++i) set.emplace_back(new tTVPBaseTexture(1920, 1440));
    for (int i = 0; i < 20; ++i) set.emplace_back(new tTVPBaseTexture(1920, 648));
    for (int i = 0; i < 2; ++i) set.emplace_back(new tTVPBaseTexture(3840, 360));
    set_bytes = 0;
    for (auto& bitmap : set) set_bytes += bitmap_bytes(*bitmap);
    for (auto& bitmap : set) bitmap->Fill(tTVPRect(0, 0, bitmap->GetWidth(), bitmap->GetHeight()), 0x40808080);
    auto& target = *set[0];
    start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i)
        for (size_t n = 6; n < 26; ++n)
            target.Blt(0, 0, set[n].get(), tTVPRect(0, 0, 1920, 648), bmAlpha, 255, true);
    set_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 10;
    return frame;
}

} // namespace

int main() {
    TVPInitTVPGL();
    TVPGetRenderManager(ttstr(TJS_W("software")));
    size_t full_scene, reduced_scene, full_set, reduced_set;
    double full_ms, reduced_ms, full_set_ms, reduced_set_ms;
    const Frame full = run(false, full_scene, full_ms, full_set_ms, full_set);
    const Frame reduced = run(true, reduced_scene, reduced_ms, reduced_set_ms, reduced_set);
    check(full.width == kWidth && reduced.width == 960 && reduced.height == 540, "frame sizes");

    std::vector<tjs_uint32> expected(size_t(reduced.width) * reduced.height);
    krkrvita::reduce_pixels(full.pixels.data(), full.width * 4, 4, 0, 0, full.width, full.height,
                            expected.data(), reduced.width * 4, {1, 2});
    // Glyphs are rasterised at physical size, so the text line is expected to
    // differ from a box-reduced logical rendering; it is reported separately.
    const tTVPRect text_line(40, 250, 660, 290);
    struct Stats { double sum = 0, squared = 0; int peak = 0; size_t over = 0, count = 0; } image, text;
    for (size_t i = 0; i < expected.size(); ++i) {
        const int x = int(i % reduced.width), y = int(i / reduced.width);
        Stats& stats = x >= text_line.left && x < text_line.right && y >= text_line.top && y < text_line.bottom
            ? text : image;
        int worst = 0;
        for (int c = 0; c < 24; c += 8) {
            const int d = std::abs(int((expected[i] >> c) & 255) - int((reduced.pixels[i] >> c) & 255));
            stats.sum += d;
            stats.squared += double(d) * d;
            worst = std::max(worst, d);
        }
        stats.peak = std::max(stats.peak, worst);
        stats.over += worst > 16;
        ++stats.count;
    }
    for (const auto& [name, stats] : {std::pair<const char*, const Stats&>{"scene without text line", image},
                                      {"text line", text}}) {
        const double samples = stats.count * 3.0, mse = stats.squared / samples;
        std::printf("%s, 960x540 vs box-reduced 1920x1080 reference: mean |d| %.2f, PSNR %.1f dB, "
                    "max %d, pixels with |d|>16: %.2f%%\n", name, stats.sum / samples,
                    mse ? 10 * std::log10(255.0 * 255.0 / mse) : 99.0, stats.peak, 100.0 * stats.over / stats.count);
    }
    std::printf("bitmap bytes, one 1920x1080 bitmap: %zu -> %zu\n", full_scene, reduced_scene);
    std::printf("bitmap bytes, retail layer set (6x1920x1440, 20x1920x648, 2x3840x360): %.1f MB -> %.1f MB (%.3f)\n",
                full_set / 1048576.0, reduced_set / 1048576.0, double(reduced_set) / full_set);
    std::printf("scene composite per frame: %.2f ms -> %.2f ms\n", full_ms, reduced_ms);
    std::printf("20 message layers alpha-composited per frame: %.2f ms -> %.2f ms\n", full_set_ms, reduced_set_ms);
    check(reduced_set * 3 < full_set, "retail layer set needs about a quarter of the bytes");
    check(image.sum < image.count * 3.0, "reduced frame matches the reduced reference");
    if (failures) return 1;
    std::puts("Yuri logical bitmap checks passed");
}
