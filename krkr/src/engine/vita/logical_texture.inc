// A bitmap whose logical size is what scripts, plugins and layers observe,
// stored at krkrvita::bitmap_scale() of that size. The software render
// manager renders into and out of the physical pixels; raw pixel access sees a
// logical shadow that lives until the next render operation on the bitmap.
class tTVPSoftwareTexture2D_logical : public iTVPSoftwareTexture2D {
    std::unique_ptr<tTVPSoftwareTexture2D> storage_, shadow_;
    krkrvita::BitmapScale scale_;
    TVPTextureFormat::e Format;
    bool static_, opaque_ = false, shadow_written_ = false;

    int bytes() const { return Format == TVPTextureFormat::Gray ? 1 : 4; }
    tTVPSoftwareTexture2D& shadow() {
        if (!shadow_) {
            krkrvita::PerfTimer timer(&krkrvita::perf_expand);
            shadow_.reset(new tTVPSoftwareTexture2D(nullptr, 0, Width, Height, Format));
            krkrvita::expand_pixels(storage_->GetScanLineForRead(0), storage_->GetPitch(),
                bytes(), Width, Height, shadow_->GetScanLineForWrite(0), shadow_->GetPitch(), scale_);
        }
        return *shadow_;
    }

public:
    tTVPSoftwareTexture2D_logical(unsigned w, unsigned h, TVPTextureFormat::e format,
                                  krkrvita::BitmapScale scale, bool is_static)
        : iTVPSoftwareTexture2D(w, h), storage_(new tTVPSoftwareTexture2D(
            nullptr, 0, scale.size(w), scale.size(h), format)), scale_(scale), Format(format), static_(is_static) {}

    static iTVPTexture2D* create(unsigned w, unsigned h, TVPTextureFormat::e format) {
        const auto scale = krkrvita::bitmap_scale();
        if (!scale.reduced() || format == TVPTextureFormat::RGB) return nullptr;
        return new tTVPSoftwareTexture2D_logical(w, h, format, scale, false);
    }

    static iTVPTexture2D* create(tTVPBitmap* bitmap) {
        const auto scale = krkrvita::bitmap_scale();
        if (!scale.reduced()) return nullptr;
        auto* texture = new tTVPSoftwareTexture2D_logical(bitmap->GetWidth(), bitmap->GetHeight(),
            bitmap->Is32bit() ? TVPTextureFormat::RGBA : TVPTextureFormat::Gray, scale, true);
        texture->opaque_ = bitmap->IsOpaque;
        texture->reduce(bitmap->GetBits(), bitmap->GetPitch(), tTVPRect(0, 0, texture->Width, texture->Height));
        return texture;
    }

    // Resized or copy-on-write copy; the overlapping area keeps its content.
    static iTVPTexture2D* copy(unsigned w, unsigned h, iTVPTexture2D* source) {
        auto* logical = dynamic_cast<tTVPSoftwareTexture2D_logical*>(source);
        const auto scale = logical ? logical->scale() : krkrvita::bitmap_scale();
        if (!scale.reduced() || source->GetFormat() == TVPTextureFormat::RGB) return nullptr;
        auto* texture = new tTVPSoftwareTexture2D_logical(w, h, source->GetFormat(), scale, false);
        const tTVPRect area(0, 0, std::min(w, source->GetWidth()), std::min(h, source->GetHeight()));
        if (!logical) {
            texture->reduce(source->GetScanLineForRead(0), source->GetPitch(), area);
            return texture;
        }
        auto* from = logical->physical();
        const int rows = scale.end(area.bottom), length = scale.end(area.right) * texture->bytes();
        for (int y = 0; y < rows; ++y)
            memcpy(texture->storage_->GetScanLineForWrite(y), from->GetScanLineForRead(y), length);
        return texture;
    }

    #include "fused_texture.inc"

    static iTVPTexture2D* jpeg(tTJSBinaryStream* stream) {
        const auto scale = krkrvita::bitmap_scale();
        int count = 0;
        const auto* factors = tjGetScalingFactors(&count);
        if (!scale.reduced() || !factors || std::none_of(factors, factors + count,
                [&](tjscalingfactor f) { return f.num * scale.den == f.denom * scale.num; }))
            return nullptr;
        const auto position = stream->GetPosition();
        unsigned char signature[2]{};
        const auto read = stream->Read(signature, 2);
        stream->SetPosition(position);
        if (read != 2 || signature[0] != 255 || signature[1] != 216) return nullptr;
        const auto size = stream->GetSize() - position;
        if (size > 0x7fffffff) TVPThrowExceptionMessage(TJS_W("JPEG too large"));
        std::vector<unsigned char> encoded(static_cast<size_t>(size));
        stream->ReadBuffer(encoded.data(), encoded.size());
        struct Decoder {
            tjhandle value = tjInitDecompress();
            ~Decoder() { if (value) tjDestroy(value); }
        } decoder;
        int width, height, subsampling, colorspace;
        if (!decoder.value || tjDecompressHeader3(decoder.value, encoded.data(), encoded.size(),
                &width, &height, &subsampling, &colorspace))
            TVPThrowExceptionMessage(TJS_W("Invalid JPEG header"));
        std::unique_ptr<tTVPSoftwareTexture2D_logical> texture(
            new tTVPSoftwareTexture2D_logical(width, height, TVPTextureFormat::RGBA, scale, true));
        texture->opaque_ = true;
        auto& storage = *texture->storage_;
        if (tjDecompress2(decoder.value, encoded.data(), encoded.size(),
                static_cast<unsigned char*>(storage.GetScanLineForWrite(0)), storage.GetWidth(),
                storage.GetPitch(), storage.GetHeight(), TJPF_RGBA, TJFLAG_FASTDCT))
            TVPThrowExceptionMessage(TJS_W("JPEG reduced decode failed"));
        return texture.release();
    }

    // A bitmap made while the canvas had another size (the primary layer before the game sets its
    // resolution) moves to the current scale when it is next used, so drawing it onto bitmaps
    // made since is a 1:1 copy instead of a resample every time. A reduced bitmap stays reduced
    // when the canvas no longer needs it, since its detail is already gone.
    void follow_canvas() {
        const auto current = krkrvita::bitmap_scale();
        if (!current.reduced() || current == scale_) return;
        auto& pixels = shadow();
        scale_ = current;
        storage_.reset(new tTVPSoftwareTexture2D(nullptr, 0, scale_.size(Width), scale_.size(Height), Format));
        reduce(pixels.GetScanLineForRead(0), pixels.GetPitch(), tTVPRect(0, 0, Width, Height));
        shadow_.reset();
        shadow_written_ = false;
    }

    const krkrvita::BitmapScale& scale() {
        follow_canvas();
        return scale_;
    }

    // The pixels render operations use; folds a held logical shadow back first.
    tTVPSoftwareTexture2D* physical() {
        follow_canvas();
        if (shadow_) {
            if (shadow_written_)
                reduce(shadow_->GetScanLineForRead(0), shadow_->GetPitch(), tTVPRect(0, 0, Width, Height));
            shadow_.reset();
            shadow_written_ = false;
        }
        return storage_.get();
    }

    void reduce(const void* pixels, int pitch, const tTVPRect& rect) {
        krkrvita::PerfTimer timer(&krkrvita::perf_reduce);
        krkrvita::reduce_pixels(pixels, pitch, bytes(), rect.left, rect.top, rect.right, rect.bottom,
            storage_->GetScanLineForWrite(0), storage_->GetPitch(), scale_);
    }

    TVPTextureFormat::e GetFormat() const override { return Format; }
    tjs_uint GetInternalWidth() const override { return storage_->GetWidth(); }
    tjs_uint GetInternalHeight() const override { return storage_->GetHeight(); }
    size_t GetBitmapSize() override {
        return storage_->GetPitch() * storage_->GetHeight() +
            (shadow_ ? shadow_->GetPitch() * Height : 0);
    }
    bool IsStatic() override { return static_; }
    bool IsOpaque() override { return opaque_; }
    // The shadow's pitch without expanding one: drawText asks for the pitch of
    // every target and then draws into the physical pixels. tTVPBitmap pads a
    // row to 4 pixels at 32 bits and to 16 at 8 bits.
    tjs_int GetPitch() const override {
        if (shadow_) return shadow_->GetPitch();
        return Format == TVPTextureFormat::Gray ? (Width + 15) / 16 * 16 : (Width + 3) / 4 * 16;
    }
    const void* GetScanLineForRead(tjs_uint row) override { return shadow().GetScanLineForRead(row); }
    void* GetScanLineForWrite(tjs_uint row) override {
        opaque_ = false;
        shadow_written_ = true;
        return shadow().GetScanLineForWrite(row);
    }
    uint32_t GetPoint(int x, int y) override {
        return shadow_ ? shadow_->GetPoint(x, y) : storage_->GetPoint(scale_.floor(x), scale_.floor(y));
    }
    void SetPoint(int x, int y, uint32_t color) override {
        opaque_ = false;
        physical()->SetPoint(scale_.floor(x), scale_.floor(y), color);
    }
    void Update(const void* pixels, TVPTextureFormat::e format, int pitch, const tTVPRect& rect) override {
        opaque_ = false;
        if (format != Format) {
            shadow_written_ = true;
            shadow().Update(pixels, format, pitch, rect);
            return;
        }
        physical();
        reduce(pixels, pitch, tTVPRect(rect.left, rect.top, std::min<int>(rect.right, Width),
                                       std::min<int>(rect.bottom, Height)));
    }
    cocos2d::Texture2D* GetAdapterTexture(cocos2d::Texture2D* original) override {
        return shadow().GetAdapterTexture(original);
    }
};

static tTVPSoftwareTexture2D_logical* TVPLogicalTexture(iTVPTexture2D* texture) {
    return dynamic_cast<tTVPSoftwareTexture2D_logical*>(texture);
}

krkrvita::BitmapScale TVPGetTextureScale(iTVPTexture2D* texture) {
    auto* logical = TVPLogicalTexture(texture);
    return logical ? logical->scale() : krkrvita::BitmapScale{};
}

static iTVPTexture2D* TVPPhysicalTexture(iTVPTexture2D* texture) {
    auto* logical = TVPLogicalTexture(texture);
    return logical ? logical->physical() : texture;
}

static tTVPRect TVPPhysicalRect(const tTVPRect& rect, krkrvita::BitmapScale scale) {
    const auto map = [&](int low, int high, bool first) {
        return (low <= high) == first ? scale.floor(first ? low : high) : scale.end(first ? low : high);
    };
    return tTVPRect(map(rect.left, rect.right, true), map(rect.top, rect.bottom, true),
                    map(rect.left, rect.right, false), map(rect.top, rect.bottom, false));
}

extern "C" bool krkrvita_yuri_get_software_surface(iTVPTexture2D* texture, const void** pixels,
                                                   int* pitch, int* width, int* height) {
    auto* physical = static_cast<iTVPSoftwareTexture2D*>(TVPPhysicalTexture(texture));
    *pixels = physical->GetScanLineForRead(0);
    *pitch = physical->GetPitch();
    *width = physical->GetWidth();
    *height = physical->GetHeight();
    return *pixels != nullptr;
}

// Maps an operation on logical bitmaps onto their physical pixels. Inputs whose
// scale differs from the target's are resampled into target-resolution tiles.
static bool TVPOperateLogicalRect(iTVPRenderManager* manager, iTVPRenderMethod* method,
    iTVPTexture2D* target, iTVPTexture2D* reference, const tTVPRect& destination,
    const tRenderTexRectArray& inputs) {
    bool logical = TVPLogicalTexture(target) || TVPLogicalTexture(reference);
    for (size_t i = 0; i < inputs.size(); ++i) logical |= TVPLogicalTexture(inputs[i].first) != nullptr;
    if (!logical || inputs.size() > 3) return false;
    const auto scale = TVPGetTextureScale(target);
    tTVPRect rect = TVPPhysicalRect(destination, scale);
    tRenderTexRectArray::Element mapped[3];
    std::unique_ptr<tTVPSoftwareTexture2D> tiles[3];
    // Several inputs, or one at the target's scale and of the destination's
    // logical size, cover the destination 1:1. Rounding can make a physical span
    // a pixel longer or shorter than the destination's, so such inputs take the
    // destination's physical size instead of being resampled to it.
    const bool one_to_one = inputs.size() > 1 ||
        (inputs.size() == 1 && TVPGetTextureScale(inputs[0].first) == scale &&
         inputs[0].second.get_width() == destination.get_width() &&
         inputs[0].second.get_height() == destination.get_height());
    for (size_t i = 0; i < inputs.size(); ++i) {
        mapped[i] = {TVPPhysicalTexture(inputs[i].first),
                     TVPPhysicalRect(inputs[i].second, TVPGetTextureScale(inputs[i].first))};
        if (!one_to_one) break;
        auto& source = mapped[i].second;
        if (TVPGetTextureScale(inputs[i].first) != scale &&
            (source.get_width() != rect.get_width() || source.get_height() != rect.get_height())) {
            tiles[i].reset(new tTVPSoftwareTexture2D(nullptr, 0, std::max(1, rect.get_width()),
                std::max(1, rect.get_height()), mapped[i].first->GetFormat()));
            const auto& from = inputs[i].second;
            const int bytes = tiles[i]->GetFormat() == TVPTextureFormat::Gray ? 1 : 4;
            for (int y = 0; y < rect.get_height(); ++y) {
                const int sy = from.top + (y * 2 + 1) * from.get_height() / (rect.get_height() * 2);
                const auto* row = static_cast<const tjs_uint8*>(inputs[i].first->GetScanLineForRead(sy));
                auto* out = static_cast<tjs_uint8*>(tiles[i]->GetScanLineForWrite(y));
                for (int x = 0; x < rect.get_width(); ++x) {
                    const int sx = from.left + (x * 2 + 1) * from.get_width() / (rect.get_width() * 2);
                    memcpy(out + x * bytes, row + sx * bytes, bytes);
                }
            }
            mapped[i] = {tiles[i].get(), tTVPRect(0, 0, rect.get_width(), rect.get_height())};
        }
        rect.right = rect.left + std::min<int>(rect.get_width(), mapped[i].first->GetWidth() - source.left);
        rect.bottom = rect.top + std::min<int>(rect.get_height(), mapped[i].first->GetHeight() - source.top);
    }
    for (size_t i = 0; one_to_one && i < inputs.size(); ++i) {
        auto& source = mapped[i].second;
        source.right = source.left + rect.get_width();
        source.bottom = source.top + rect.get_height();
    }
    if (rect.get_width() > 0 && rect.get_height() > 0) {
        const bool resampled = inputs.size() == 1 &&
            inputs[0].second.get_width() == destination.get_width() &&
            inputs[0].second.get_height() == destination.get_height() &&
            (mapped[0].second.get_width() != rect.get_width() ||
             mapped[0].second.get_height() != rect.get_height());
        krkrvita::PerfTimer render(&krkrvita::perf_render);
        krkrvita::PerfTimer copy(resampled ? &krkrvita::perf_resampled_copy : nullptr);
        manager->OperateRect(method, TVPPhysicalTexture(target), TVPPhysicalTexture(reference), rect,
                             tRenderTexRectArray(mapped, inputs.size()));
    }
    return true;
}

template <bool Perspective>
static bool TVPOperateLogicalQuads(iTVPRenderManager* manager, iTVPRenderMethod* method, int count,
    iTVPTexture2D* target, iTVPTexture2D* reference, const tTVPRect& clip,
    const tTVPPointD* destination, const tRenderTexQuadArray& inputs) {
    if (inputs.size() != 1 || count <= 0 ||
        (!TVPLogicalTexture(target) && !TVPLogicalTexture(inputs[0].first))) return false;
    // Two triangles that only move a whole-pixel rectangle (affineCopy of an
    // untransformed layer) are a 1:1 operation. Mapped to physical pixels as
    // points they would round to a rectangle a pixel off in size and be
    // resampled, so they take the rectangle path instead.
    if (!Perspective && count == 2) {
        const tTVPPointD *d = destination, *s = inputs[0].second;
        const auto rectangle = [](const tTVPPointD* p) {
            return p[1].x == p[3].x && p[1].y == p[3].y && p[2].x == p[4].x && p[2].y == p[4].y &&
                p[0].y == p[1].y && p[1].x == p[5].x && p[0].x == p[2].x && p[2].y == p[5].y &&
                p[0].x == int(p[0].x) && p[0].y == int(p[0].y) && p[5].x == int(p[5].x) && p[5].y == int(p[5].y) &&
                p[5].x > p[0].x && p[5].y > p[0].y;
        };
        if (rectangle(d) && rectangle(s) && d[5].x - d[0].x == s[5].x - s[0].x &&
            d[5].y - d[0].y == s[5].y - s[0].y) {
            const tTVPRect moved(int(d[0].x), int(d[0].y), int(d[5].x), int(d[5].y));
            tTVPRect rect;
            if (!TVPIntersectRect(&rect, clip, moved)) return true;
            const int dx = int(s[0].x) - moved.left, dy = int(s[0].y) - moved.top;
            tRenderTexRectArray::Element input[] = {{inputs[0].first,
                tTVPRect(rect.left + dx, rect.top + dy, rect.right + dx, rect.bottom + dy)}};
            if (TVPOperateLogicalRect(manager, method, target, reference, rect, tRenderTexRectArray(input, 1)))
                return true;
        }
    }
    const int points = Perspective ? count * 4 : count * 3;
    const auto target_scale = TVPGetTextureScale(target), source_scale = TVPGetTextureScale(inputs[0].first);
    std::vector<tTVPPointD> mapped(points * 2);
    for (int i = 0; i < points; ++i) {
        mapped[i] = {target_scale.map(destination[i].x), target_scale.map(destination[i].y)};
        mapped[points + i] = {source_scale.map(inputs[0].second[i].x), source_scale.map(inputs[0].second[i].y)};
    }
    tRenderTexQuadArray::Element source[] = {{TVPPhysicalTexture(inputs[0].first), mapped.data() + points}};
    iTVPTexture2D* physical = TVPPhysicalTexture(target);
    const tTVPRect rect = TVPPhysicalRect(clip, target_scale);
    krkrvita::PerfTimer render(&krkrvita::perf_render);
    if (Perspective)
        manager->OperatePerspective(method, count, physical, TVPPhysicalTexture(reference), rect, mapped.data(), source);
    else
        manager->OperateTriangles(method, count, physical, TVPPhysicalTexture(reference), rect, mapped.data(), source);
    return true;
}
