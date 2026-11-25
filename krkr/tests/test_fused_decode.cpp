#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <png.h>
#include "krkrvita/fused_decode.hpp"
#include "tvpgl.cpp"
void TVPGL_C_Init() {}
#ifdef __ARM_NEON
#include "ARM/tvpgl_arm.cpp"
extern "C" { tjs_uint32 TVPCPUFeatures = 0x02000003; }
#endif
#if __has_include("krkrvita/tlg_compose.hpp")
#include "krkrvita/tlg_compose.hpp"
#endif
#if __has_include("krkrvita/tlg_slide.hpp")
#include "krkrvita/tlg_slide.hpp"
#endif
#include "SaveTLG.h"

#undef TJS_W
#define TJS_W(x) x
#define TJS_malloc malloc
#define TJS_realloc realloc
#define TJS_free free
#define TVPThrowExceptionMessage(...) throw std::runtime_error("decode error")
constexpr int TJS_BS_SEEK_SET = 0;
void* TJSAlignedAlloc(std::size_t n, int) { auto* p = std::malloc(n); if (!p) throw std::bad_alloc(); return p; }
void TJSAlignedDealloc(void* p) { std::free(p); }
struct ttstr : std::string {
    using std::string::string;
    explicit ttstr(int n) : std::string(std::to_string(n)) {}
};
enum tTVPGraphicLoadMode { glmNormal, glmPalettized, glmGrayscale };
enum tTVPGraphicPixelFormat { gpfRGBA, gpfRGB, gpfLuminance, gpfPalette };
using tTVPGraphicSizeCallback = int (*)(void*, unsigned, unsigned, tTVPGraphicPixelFormat);
using tTVPGraphicScanLineCallback = void* (*)(void*, int);
using tTVPMetaInfoPushCallback = void (*)(void*, const ttstr&, const ttstr&);
struct tTJSBinaryStream {
    std::vector<unsigned char> data;
    std::size_t pos = 0;
    std::size_t GetPosition() const { return pos; }
    std::size_t GetSize() const { return data.size(); }
    void SetPosition(std::size_t p) { if (p > data.size()) throw std::runtime_error("seek"); pos = p; }
    void Seek(std::size_t p, int) { SetPosition(p); }
    void SetSize(std::size_t n) { data.resize(n); }
    void* GetInternalBuffer() { return data.data(); }
    unsigned Read(void* p, unsigned n) {
        n = std::min<std::size_t>(n, data.size() - pos);
        if (n) std::memcpy(p, data.data() + pos, n);
        pos += n; return n;
    }
    void ReadBuffer(void* p, unsigned n) { if (Read(p, n) != n) throw std::runtime_error("truncated"); }
    int ReadI32LE() { unsigned char v[4]; ReadBuffer(v, 4); return unsigned(v[0]) | unsigned(v[1])<<8 | unsigned(v[2])<<16 | unsigned(v[3])<<24; }
    unsigned Write(const void* p, unsigned n) {
        if (pos + n > data.size()) data.resize(pos + n);
        std::memcpy(data.data() + pos, p, n); pos += n; return n;
    }
    void WriteBuffer(const void* p, unsigned n) { Write(p, n); }
};
using tTVPMemoryStream = tTJSBinaryStream;
struct iTVPBaseBitmap {
    unsigned width, height;
    std::vector<unsigned char> pixels;
    iTVPBaseBitmap(unsigned w, unsigned h) : width(w), height(h), pixels(w*h*4) {}
    unsigned GetWidth() const { return width; }
    unsigned GetHeight() const { return height; }
    bool Is32BPP() const { return true; }
    const void* GetScanLine(unsigned y) const { return pixels.data() + y*width*4; }
};
unsigned TVPGetRoughTickCount32() { return 0; }
#include "fused_save5.inc"
#define WriteInt32 WriteInt32_6
#include "fused_save6.inc"
#undef WriteInt32
#include "fused_tlg.inc"
#include "fused_png.inc"
using tTVPGraphicMetaInfoPair = std::pair<ttstr, ttstr>;
using Loader = decltype(&TVPLoadPNG);
struct tTVPGraphicHandlerType {
    bool IsPlugin = false;
    Loader LoadHandler;
    void* FormatData = nullptr;
    void Load(void* f, void* c, tTVPGraphicSizeCallback s, tTVPGraphicScanLineCallback r,
              tTVPMetaInfoPushCallback m, tTJSBinaryStream* b, int k, tTVPGraphicLoadMode mode) {
        LoadHandler(f, c, s, r, m, b, k, mode);
    }
};
#define UNUSED_LOADER(name) void name(void*, void*, tTVPGraphicSizeCallback, tTVPGraphicScanLineCallback, tTVPMetaInfoPushCallback, tTJSBinaryStream*, tjs_int, tTVPGraphicLoadMode) { throw std::runtime_error("unused decoder"); }
UNUSED_LOADER(TVPLoadBMP)
UNUSED_LOADER(TVPLoadJPEG)
UNUSED_LOADER(TVPLoadWEBP)
UNUSED_LOADER(TVPLoadPVRv3)
#undef UNUSED_LOADER
#include "fused_router_dispatch.inc"
#include "fused_router.inc"
#include "fused_builtin_handlers.inc"
#include "fused_layer_keys.inc"
struct TVPTextureFormat { enum e { RGBA = 4 }; };
struct iTVPTexture2D {
    unsigned w, h;
    virtual ~iTVPTexture2D() = default;
};
struct Storage {
    unsigned w, h;
    int pitch;
    std::vector<unsigned char> pixels;
    Storage(unsigned width, unsigned height) : w(width), h(height), pitch(width*4 + 12), pixels(pitch*height + 32, 0x6d) {}
    void* GetScanLineForWrite(unsigned y) { return pixels.data() + 16 + y*pitch; }
    int GetPitch() const { return pitch; }
};
struct tTVPSoftwareTexture2D_logical : iTVPTexture2D {
    std::unique_ptr<Storage> storage_;
    bool opaque_ = false, static_;
    tTVPSoftwareTexture2D_logical(unsigned width, unsigned height, TVPTextureFormat::e,
                                krkrvita::BitmapScale s, bool is_static)
        : storage_(new Storage(s.size(width), s.size(height))), static_(is_static) { w = width; h = height; }
#include "fused_texture.inc"
};
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct Output {
    unsigned w = 0, h = 0;
    bool opaque = false;
    std::vector<unsigned char> pixels;
    std::vector<tTVPGraphicMetaInfoPair> metadata;
};
int size_callback(void* p, unsigned w, unsigned h, tTVPGraphicPixelFormat fmt) {
    auto& o = *static_cast<Output*>(p); o.w = w; o.h = h;
    o.opaque = fmt == gpfRGB || fmt == gpfLuminance;
    o.pixels.resize(w*h*4); return w*4;
}
void* row_callback(void* p, int y) {
    auto& o = *static_cast<Output*>(p);
    return y < 0 ? nullptr : o.pixels.data() + y*o.w*4;
}
void meta_callback(void* p, const ttstr& k, const ttstr& v) { static_cast<Output*>(p)->metadata.emplace_back(k, v); }

tTJSBinaryStream png_fixture(unsigned w, unsigned h, int depth, int type, int interlace = 0, bool pattern = false, bool trns = false) {
    tTJSBinaryStream stream;
    auto* p = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, PNG_error, PNG_warning);
    auto* info = png_create_info_struct(p);
    png_set_write_fn(p, &stream, [](png_structp p, png_bytep b, png_size_t n) {
        static_cast<tTJSBinaryStream*>(png_get_io_ptr(p))->WriteBuffer(b, n);
    }, [](png_structp) {});
    png_set_IHDR(p, info, w, h, depth, type, interlace, 0, 0);
    png_set_oFFs(p, info, 17, -9, PNG_OFFSET_PIXEL);
    png_color palette[256]; png_byte transparency[256];
    png_color_16 transparent{};
    transparent.red = transparent.gray = depth == 16 ? 0x1234 : 1;
    transparent.green = depth == 16 ? 0x5678 : 2;
    transparent.blue = depth == 16 ? 0x9abc : 3;
    if (trns) png_set_tRNS(p, info, nullptr, 1, &transparent);
    if (type == PNG_COLOR_TYPE_PALETTE) {
        for (int i = 0; i < 256; ++i) { palette[i] = {png_byte(i), png_byte(255-i), png_byte(i*7)}; transparency[i] = i; }
        png_set_PLTE(p, info, palette, 1 << depth);
        png_set_tRNS(p, info, transparency, 1 << depth, nullptr);
    }
    png_write_info(p, info);
    const auto stride = png_get_rowbytes(p, info);
    std::vector<png_byte> bytes(stride*h); std::vector<png_bytep> rows(h);
    unsigned random = 41;
    for (auto& b : bytes) { random = random*1664525 + 1013904223; b = random >> 24; }
    if (trns) {
        if (type == 2) {
            const unsigned samples[] = {transparent.red, transparent.green, transparent.blue};
            for (int c = 0; c < 3; ++c) {
                if (depth == 16) { bytes[c*2] = samples[c] >> 8; bytes[c*2+1] = samples[c]; }
                else bytes[c] = samples[c];
            }
        } else if (depth == 16) { bytes[0] = transparent.gray >> 8; bytes[1] = transparent.gray; }
        else if (depth == 8) bytes[0] = transparent.gray;
        else bytes[0] = (bytes[0] & ((1 << (8-depth))-1)) | (transparent.gray << (8-depth));
    }
    if (pattern) for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
        auto* p = bytes.data() + y*stride + x*(type == 6 ? 4 : 3);
        p[0] = x/3 + y/5 + x*y%17; p[1] = x/7 + y/2 + x*y%13; p[2] = x/4 + y/11 + x*y%23;
        if (type == 6) p[3] = (x/17 + y/9) % 256;
    }
    for (unsigned y = 0; y < h; ++y) rows[y] = bytes.data() + y*stride;
    png_write_image(p, rows.data()); png_write_end(p, info); png_destroy_write_struct(&p, &info);
    stream.pos = 0; return stream;
}
tTJSBinaryStream tlg_fixture(unsigned w, unsigned h, bool six, bool rgb, bool pattern = false) {
    iTVPBaseBitmap bitmap(w, h);
    unsigned random = 92;
    for (auto& b : bitmap.pixels) { random = random*1664525 + 1013904223; b = random >> 24; }
    if (pattern) for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
        auto* p = bitmap.pixels.data() + (y*w + x)*4;
        p[0] = x/3 + y/5 + x*y%17; p[1] = x/7 + y/2 + x*y%13; p[2] = x/4 + y/11 + x*y%23;
        p[3] = rgb ? 255 : (x/17 + y/9) % 256;
    }
    tTJSBinaryStream stream;
    if (six) SaveTLG6(&stream, &bitmap, rgb); else SaveTLG5(&stream, &bitmap, rgb);
    stream.pos = 0; return stream;
}

using Clock = std::chrono::steady_clock;
struct Result { double old_ms, ms; };
Result compare(tTJSBinaryStream& stream, Loader load, krkrvita::BitmapScale scale, bool fused, bool eligible, bool reverse = false, Output* preallocated = nullptr, bool routed = false) {
    const auto run = [&](bool fast) {
        stream.pos = 0;
        tTVPGraphicHandlerType handler{false, routed ? (load == TVPLoadPNG ? registered_png : registered_tlg) : load, nullptr};
        std::vector<tTVPGraphicMetaInfoPair>* meta = nullptr;
        std::unique_ptr<iTVPTexture2D> texture;
        Output local;
        auto& original = preallocated && !fast ? *preallocated : local;
        original.metadata.clear();
        auto start = Clock::now();
        if (fast) texture.reset(tTVPSoftwareTexture2D_logical::image(&stream, &handler, &meta, scale));
        check(bool(texture) == (fast && eligible), "fused selection mismatch");
        std::unique_ptr<Storage> reduced;
        bool opaque;
        if (!texture) {
            load(nullptr, &original, size_callback, row_callback, meta_callback, &stream, -1, glmNormal);
            reduced.reset(new Storage(scale.size(original.w), scale.size(original.h)));
            krkrvita::reduce_pixels(original.pixels.data(), original.w*4, 4, 0, 0, original.w, original.h,
                reduced->GetScanLineForWrite(0), reduced->GetPitch(), scale);
            opaque = original.opaque;
        } else {
            auto& t = *static_cast<tTVPSoftwareTexture2D_logical*>(texture.get());
            check(t.static_, "fused image is not static");
            reduced = std::move(t.storage_); opaque = t.opaque_;
            original.w = t.w; original.h = t.h;
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        auto result = std::make_tuple(ms, reduced->pixels, original.w, original.h, stream.pos,
            meta ? *meta : original.metadata, opaque);
        delete meta; return result;
    };
    auto a = run(reverse ? fused : false), b = run(reverse ? false : fused);
    auto& old = reverse ? b : a;
    auto& next = reverse ? a : b;
    check(std::get<1>(old) == std::get<1>(next), "fused pixels or guards differ");
    check(std::get<2>(old) == std::get<2>(next) && std::get<3>(old) == std::get<3>(next), "logical dimensions differ");
    check(std::get<4>(old) == std::get<4>(next), "stream positions differ");
    check(std::get<5>(old) == std::get<5>(next), "metadata differs");
    check(std::get<6>(old) == std::get<6>(next), "opacity differs");
    return {std::get<0>(old), std::get<0>(next)};
}

void row_oracle() {
    unsigned cases = 0;
    for (auto scale : {krkrvita::BitmapScale{1,2}, {3,4}, {7,10}, {1,3}, {1,9}})
        for (int w : {1,7,8,9,37,960}) for (int h : {1,2,3,19,35})
            for (int bytes : {1,4}) for (bool preserve : {false,true}) {
                std::vector<unsigned char> source(w*h*bytes);
                unsigned random = 43;
                for (auto& p : source) { random = random*1664525 + 1013904223; p = random >> 24; }
                const int pitch = scale.size(w)*bytes + 17;
                std::vector<unsigned char> old(pitch*scale.size(h) + 32, 0x6d), next = old;
                krkrvita::reduce_pixels(source.data(), w*bytes, bytes, 0, 0, w, h, old.data()+16, pitch, scale);
                krkrvita::ReducedScanlines rows(w, h, bytes, scale, next.data()+16, pitch, preserve);
                check(rows.pitch() % 16 == 0, "unaligned row stride");
                for (int y = 0; y < h; ++y) {
                    auto* row = rows.row(y);
                    check(reinterpret_cast<std::uintptr_t>(row) % 16 == 0, "unaligned row storage");
                    std::memcpy(row, source.data() + y*w*bytes, w*bytes);
                    rows.complete();
                }
                rows.finish();
                check(old == next, "row-bin reducer differs");
                check(rows.scratch_bytes() <= std::size_t((w*bytes+15)&~15)*scale.left(1)*2 + scale.size(w)*8,
                    "row scratch is not bounded");
                ++cases;
            }
    bool rejected = false;
    unsigned char out[16]{};
    krkrvita::ReducedScanlines rows(1, 2, 4, {1,2}, out, 4, false);
    try { rows.row(1); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "out-of-order rows accepted");
    rejected = false;
    try { rows.finish(); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "incomplete rows accepted");
    std::printf("FUSED_ROWS_PASS cases=%u gray/RGBA/ratios/tiny/odd/guards/bounded-scratch/order/incomplete max_byte_difference=0\n", cases);
}

void malformed_oracle() {
    auto png = png_fixture(37, 19, 8, 6);
    unsigned cases = 0;
    for (std::size_t length : {std::size_t(0), std::size_t(1), std::size_t(8), std::size_t(32),
                              std::size_t(64), png.data.size()/2, png.data.size()-1}) {
        auto src = png; src.data.resize(length);
        std::string error[2];
        for (int fast = 0; fast < 2; ++fast) {
            src.pos = 0;
            try {
                tTVPGraphicHandlerType handler{false, TVPLoadPNG, nullptr};
                std::vector<tTVPGraphicMetaInfoPair>* meta = nullptr;
                std::unique_ptr<iTVPTexture2D> tex;
                if (fast) tex.reset(tTVPSoftwareTexture2D_logical::image(&src, &handler, &meta, {1,2}));
                delete meta;
                if (!tex) { Output o; TVPLoadPNG(nullptr, &o, size_callback, row_callback, meta_callback, &src, -1, glmNormal); }
            } catch (const std::exception& e) { error[fast] = e.what(); }
        }
        check(!error[0].empty() && error[0] == error[1], "malformed error surface differs"); ++cases;
    }
    std::printf("FUSED_ERRORS_PASS cases=%u empty/truncated/error-surface\n", cases);
}

void eligibility_oracle() {
    auto src = png_fixture(37, 19, 8, 6);
    tTVPGraphicHandlerType handler{true, TVPLoadPNG, nullptr};
    std::vector<tTVPGraphicMetaInfoPair>* meta = nullptr;
    check(!tTVPSoftwareTexture2D_logical::image(&src, &handler, &meta, {1,2}) && src.pos == 0 && !meta,
          "plugin load did not fall back without side effects");
    handler.IsPlugin = false;
    for (auto scale : {krkrvita::BitmapScale{1,1}, {0,1}, {1,33}})
        check(!tTVPSoftwareTexture2D_logical::image(&src, &handler, &meta, scale) && src.pos == 0 && !meta,
              "unsupported scale did not fall back");
    src = tlg_fixture(37, 19, false, false);
    src.data[20] = 17;
    handler.LoadHandler = TVPLoadTLG;
    check(!tTVPSoftwareTexture2D_logical::image(&src, &handler, &meta, {1,2}) && src.pos == 0,
          "large TLG block did not fall back");
    std::puts("FUSED_ELIGIBILITY_PASS plugin/native-scale/invalid-scale/large-bin/large-TLG-block/position");
}

void router_oracle() {
    using namespace krkrvita;
    check(registered_png == TVPLoadGraphicRouter && registered_tlg == TVPLoadGraphicRouter,
          "built-in registration no longer uses the router");
    check(registered_png != TVPLoadPNG && registered_tlg != TVPLoadTLG, "old gate regression not exercised");
    check(native_cl_none == TVP_clNone && builtin_direct_request(glmNormal, native_cl_none, 0, 0),
          "native Layer clNone rejected");
    for (unsigned key : {0U, 0x00ffffffU, 0x01ffffffU, 0x30000003U, 0x04010203U})
        check(!builtin_direct_request(glmNormal, key, 0, 0), "real color key accepted");
    check(!builtin_direct_request(glmGrayscale, 0x1fffffff, 0, 0), "mode accepted");
    check(!builtin_direct_request(glmNormal, 0x1fffffff, 1, 0), "tiling accepted");
    unsigned cases = 0;
    for (auto scale : {BitmapScale{1,2}, {3,4}, {7,10}}) {
        for (bool png : {false,true}) {
            auto source = png ? png_fixture(37,19,8,6) : tlg_fixture(37,19,false,false);
            compare(source, png ? TVPLoadPNG : TVPLoadTLG, scale, true, true, false, nullptr, true);
            ++cases;
        }
    }
    auto source = png_fixture(37,19,8,6);
    tTVPGraphicHandlerType custom{false, TVPLoadJPEG, nullptr};
    std::vector<tTVPGraphicMetaInfoPair>* metadata = nullptr;
    check(!tTVPSoftwareTexture2D_logical::image(&source, &custom, &metadata, {1,2}) && source.pos == 0,
          "arbitrary native handler accepted");
    custom = {true, registered_png, nullptr};
    check(!tTVPSoftwareTexture2D_logical::image(&source, &custom, &metadata, {1,2}), "plugin router accepted");
    source = png_fixture(37,19,8,6,1);
    check(fused_format(source, {1,2}) == FusedFormat::None, "Adam7 accepted");
    source = tlg_fixture(37,19,true,false);
    check(fused_format(source, {1,2}) == FusedFormat::None, "TLG6 accepted");
    std::printf("FUSED_ROUTER_PASS cases=%u actual-registrations/router-dispatch/clNone/real-keys/mode/tiling/plugins/native-handlers\n", cases);
}

void benchmark(const std::string& directory, bool generate) {
    for (bool rgb : {false,true}) for (bool png : {false,true}) {
        const unsigned w = rgb ? 2120 : 1920, h = rgb ? 1280 : 1080;
        const auto path = directory + "/" + std::to_string(w) + "x" + std::to_string(h) + (png ? ".png" : ".tlg5");
        tTJSBinaryStream source;
        if (generate) {
            source = png ? png_fixture(w, h, 8, rgb ? 2 : 6, 0, true) : tlg_fixture(w, h, false, rgb, true);
            auto* file = std::fopen(path.c_str(), "wb"); check(file, "fixture open failed");
            check(std::fwrite(source.data.data(), 1, source.data.size(), file) == source.data.size(), "fixture write failed");
            std::fclose(file);
            continue;
        }
        auto* file = std::fopen(path.c_str(), "rb"); check(file, "fixture read open failed");
        std::fseek(file, 0, SEEK_END); source.data.resize(std::ftell(file)); std::rewind(file);
        check(std::fread(source.data.data(), 1, source.data.size(), file) == source.data.size(), "fixture read failed");
        std::fclose(file);
        Output preallocated;
        size_callback(&preallocated, w, h, gpfRGBA);
        std::vector<double> times[2];
        for (int i = 0; i < 8; ++i) {
            const auto result = compare(source, png ? TVPLoadPNG : TVPLoadTLG, {1,2}, true, true, i&1, &preallocated);
            if (i) { times[0].push_back(result.old_ms); times[1].push_back(result.ms); }
        }
        for (auto& t : times) std::sort(t.begin(), t.end());
        std::printf("FUSED_BENCH %ux%u %s %s input=%zu decode_reduce_ms=%.3f fused_ms=%.3f speedup=%.3f pixels=exact\n",
            w, h, rgb ? "RGB" : "RGBA", png ? "PNG" : "TLG5", source.data.size(), times[0][3], times[1][3], times[0][3]/times[1][3]);
    }
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        TVPInitTVPGL(); TVPFillARGB = TVPFillARGB_c;
#ifdef __ARM_NEON
        TVPGL_ASM_Init();
#if __has_include("krkrvita/tlg_compose.hpp")
        TVPTLG5ComposeColors3To4 = krkrvita::compose_tlg5<3>;
        TVPTLG5ComposeColors4To4 = krkrvita::compose_tlg5<4>;
#endif
#if __has_include("krkrvita/tlg_slide.hpp")
        TVPTLG5DecompressSlide = krkrvita::decode_tlg5_slide;
#endif
#endif
        if (argc > 2) { benchmark(argv[2], std::string(argv[1]) == "--generate"); return 0; }
        row_oracle(); malformed_oracle(); eligibility_oracle(); router_oracle();
        for (auto scale : {krkrvita::BitmapScale{1,2}, {3,4}, {7,10}})
            for (unsigned width : {9U,17U,37U}) for (bool rgb : {false,true}) {
                auto source = tlg_fixture(width,19,false,rgb);
                compare(source,TVPLoadTLG,scale,true,true,false,nullptr,true);
            }
        std::puts("FUSED_TLG5_ALIGNMENT_PASS cases=18 odd-width-RGB/RGBA/aligned-stride/aligned-storage");
        unsigned cases = 0;
        for (auto scale : {krkrvita::BitmapScale{1,2}, {3,4}, {7,10}}) {
            for (int type : {0,2,3,4,6}) for (int depth : {1,2,4,8,16}) {
                if ((type == 3 && depth == 16) || ((type == 2 || type == 4 || type == 6) && depth < 8)) continue;
                for (int interlace : {0,1}) {
                    auto src = png_fixture(37, 19, depth, type, interlace);
                    compare(src, TVPLoadPNG, scale, true, !interlace, false, nullptr, true); ++cases;
                    if (type == 0 || type == 2) {
                        src = png_fixture(37, 19, depth, type, interlace, false, true);
                        compare(src, TVPLoadPNG, scale, true, !interlace, false, nullptr, true); ++cases;
                    }
                }
            }
            for (bool six : {false,true}) for (bool rgb : {false,true}) {
                auto src = tlg_fixture(37, 19, six, rgb);
                compare(src, TVPLoadTLG, scale, true, !six, false, nullptr, true); ++cases;
                auto raw = src.data;
                src.data.clear(); src.pos = 0;
                src.WriteBuffer("TLG0.0\x00sds\x1a", 11);
                unsigned char length[4];
                for (int i = 0; i < 4; ++i) length[i] = raw.size() >> (i*8);
                src.WriteBuffer(length, 4); src.WriteBuffer(raw.data(), raw.size());
                const char tags[] = "4:LEFT=2:20,3:TOP=3:120,";
                src.WriteBuffer("tags", 4);
                for (int i = 0; i < 4; ++i) length[i] = (sizeof(tags)-1) >> (i*8);
                src.WriteBuffer(length, 4); src.WriteBuffer(tags, sizeof(tags)-1);
                src.pos = 0;
                compare(src, TVPLoadTLG, scale, true, !six, false, nullptr, true); ++cases;
            }
        }
        std::printf("FUSED_DECODE_ORACLE_PASS cases=%u PNG/TLG5/TLG6-fallback/gray/palette-tRNS/strip16/Adam7-fallback/odd/logical-size/metadata/opacity/guards/stream-position max_byte_difference=0\n", cases);
    } catch (const std::exception& e) { std::fprintf(stderr, "FAIL %s\n", e.what()); return 1; }
}
