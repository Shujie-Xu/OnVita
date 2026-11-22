class tTVPSoftwareTexture2D_halfscale : public iTVPSoftwareTexture2D {
    std::unique_ptr<tTVPSoftwareTexture2D> storage_;
    bool reduced_ = true;
    bool opaque_ = false;

    void materialize() {
        if (!reduced_) return;
        std::unique_ptr<tTVPSoftwareTexture2D> full(
            new tTVPSoftwareTexture2D(nullptr, 0, Width, Height, TVPTextureFormat::RGBA));
        sample(*full, 0, 0, Width, Height, Width, Height, 0);
        storage_ = std::move(full);
        reduced_ = false;
        krkrvita_boot_trace("yuri-half-image-materialized");
    }

public:
    tTVPSoftwareTexture2D_halfscale(unsigned w, unsigned h)
        : iTVPSoftwareTexture2D(w, h), storage_(new tTVPSoftwareTexture2D(
            nullptr, 0, (w + 1) / 2, (h + 1) / 2, TVPTextureFormat::RGBA)) {}

    static iTVPTexture2D* create(tTVPBitmap* bitmap) {
        const unsigned w = bitmap->GetWidth(), h = bitmap->GetHeight();
        if (!bitmap->Is32bit() || !krkrvita::image_scale_eligible(w, h)) return nullptr;
        std::unique_ptr<tTVPSoftwareTexture2D_halfscale> texture(
            new tTVPSoftwareTexture2D_halfscale(w, h));
        texture->opaque_ = bitmap->IsOpaque;
        for (unsigned y = 0; y < (h + 1) / 2; ++y) {
            auto* dst = static_cast<tjs_uint32*>(texture->storage_->GetScanLineForWrite(y));
            for (unsigned x = 0; x < (w + 1) / 2; ++x)
                dst[x] = krkrvita::image_box_pixel(
                    static_cast<const tjs_uint32*>(bitmap->GetBits()), bitmap->GetPitch() / 4,
                    w, h, x, y);
        }
        krkrvita_boot_trace("yuri-half-image-downsampled");
        return texture.release();
    }

    static iTVPTexture2D* jpeg(tTJSBinaryStream* stream) {
        if (!krkrvita::image_scale_active()) return nullptr;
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
        if (!krkrvita::image_scale_eligible(width, height)) {
            stream->SetPosition(position);
            return nullptr;
        }
        std::unique_ptr<tTVPSoftwareTexture2D_halfscale> texture(
            new tTVPSoftwareTexture2D_halfscale(width, height));
        texture->opaque_ = true;
        if (tjDecompress2(decoder.value, encoded.data(), encoded.size(),
                static_cast<unsigned char*>(texture->storage_->GetScanLineForWrite(0)),
                (width + 1) / 2, texture->storage_->GetPitch(), (height + 1) / 2,
                TJPF_RGBA, TJFLAG_FASTDCT))
            TVPThrowExceptionMessage(TJS_W("JPEG reduced decode failed"));
        krkrvita_boot_trace("yuri-half-jpeg-scaled-decode");
        return texture.release();
    }

    bool reduced() const { return reduced_; }
    void sample(tTVPSoftwareTexture2D& output, int left, int top, int width, int height,
                int destination_width, int destination_height, int row) {
        const int pw = storage_->GetWidth(), ph = storage_->GetHeight();
        for (unsigned y = 0; y < output.GetHeight() && row + y < destination_height; ++y) {
            auto* dst = static_cast<tjs_uint32*>(output.GetScanLineForWrite(y));
            const double sy = top + (row + y + 0.5) * height / destination_height - 0.5;
            const auto* src = static_cast<const tjs_uint32*>(storage_->GetScanLineForRead(
                krkrvita::image_sample_axis(sy, Height, ph)));
            for (int x = 0; x < destination_width; ++x) {
                const double sx = left + (x + 0.5) * width / destination_width - 0.5;
                dst[x] = src[krkrvita::image_sample_axis(sx, Width, pw)];
            }
        }
    }

    tjs_uint GetInternalWidth() const override { return storage_->GetPitch() / 4; }
    tjs_uint GetInternalHeight() const override { return storage_->GetHeight(); }
    TVPTextureFormat::e GetFormat() const override { return TVPTextureFormat::RGBA; }
    size_t GetBitmapSize() override { return storage_->GetPitch() * storage_->GetHeight(); }
    bool IsStatic() override { return true; }
    bool IsOpaque() override { return opaque_; }
    tjs_int GetPitch() const override {
        const_cast<tTVPSoftwareTexture2D_halfscale*>(this)->materialize();
        return storage_->GetPitch();
    }
    const void* GetScanLineForRead(tjs_uint row) override {
        materialize(); return storage_->GetScanLineForRead(row);
    }
    void* GetScanLineForWrite(tjs_uint row) override {
        opaque_ = false;
        materialize(); return storage_->GetScanLineForWrite(row);
    }
    uint32_t GetPoint(int x, int y) override { materialize(); return storage_->GetPoint(x, y); }
    void SetPoint(int x, int y, uint32_t color) override {
        opaque_ = false;
        materialize(); storage_->SetPoint(x, y, color);
    }
    void Update(const void* pixels, TVPTextureFormat::e format, int pitch,
                const tTVPRect& rect) override {
        opaque_ = false;
        materialize(); storage_->Update(pixels, format, pitch, rect);
    }
    cocos2d::Texture2D* GetAdapterTexture(cocos2d::Texture2D* original) override {
        materialize(); return storage_->GetAdapterTexture(original);
    }
};

static bool TVPRenderHalfImages(iTVPRenderManager* manager, iTVPRenderMethod* method,
    iTVPTexture2D* target, iTVPTexture2D* reference, const tTVPRect& destination,
    const tRenderTexRectArray& inputs, bool nearest = true) {
    bool half = false;
    if (inputs.size() > 3 || destination.get_width() <= 0 || destination.get_height() <= 0)
        return false;
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto* texture = dynamic_cast<tTVPSoftwareTexture2D_halfscale*>(inputs[i].first);
        half |= texture && texture->reduced();
        const auto& rect = inputs[i].second;
        if (rect.left < 0 || rect.top < 0 || rect.right > inputs[i].first->GetWidth() ||
            rect.bottom > inputs[i].first->GetHeight() || rect.get_width() <= 0 ||
            rect.get_height() <= 0) return false;
        if (inputs.size() > 1 && (rect.get_width() != destination.get_width() ||
            rect.get_height() != destination.get_height())) return false;
        if (!nearest && (rect.get_width() != destination.get_width() ||
            rect.get_height() != destination.get_height())) return false;
    }
    if (!half) return false;
    std::unique_ptr<tTVPSoftwareTexture2D> tiles[3];
    const int width = destination.get_width(), height = destination.get_height();
    const int rows = std::min(32, height);
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto* texture = dynamic_cast<tTVPSoftwareTexture2D_halfscale*>(inputs[i].first);
        if (texture && texture->reduced()) tiles[i].reset(new tTVPSoftwareTexture2D(
            nullptr, 0, width, rows, TVPTextureFormat::RGBA));
    }
    for (int row = 0; row < height; row += rows) {
        const int count = std::min(rows, height - row);
        tRenderTexRectArray::Element mapped[3];
        for (size_t i = 0; i < inputs.size(); ++i) {
            mapped[i] = inputs[i];
            if (tiles[i]) {
                const auto& rect = inputs[i].second;
                static_cast<tTVPSoftwareTexture2D_halfscale*>(inputs[i].first)->sample(
                    *tiles[i], rect.left, rect.top, rect.get_width(), rect.get_height(),
                    width, height, row);
                mapped[i] = {tiles[i].get(), tTVPRect(0, 0, width, count)};
            } else {
                mapped[i].second.top += row;
                mapped[i].second.bottom = mapped[i].second.top + count;
            }
        }
        manager->OperateRect(method, target, reference,
            tTVPRect(destination.left, destination.top + row, destination.right,
                     destination.top + row + count), tRenderTexRectArray(mapped, inputs.size()));
    }
    return true;
}

static bool TVPRenderHalfQuads(iTVPRenderManager* manager, iTVPRenderMethod* method,
    int count, iTVPTexture2D* target, iTVPTexture2D* reference,
    const tTVPRect& clip, const tTVPPointD* destination,
    const tRenderTexQuadArray& inputs, bool perspective) {
    if (inputs.size() != 1 || count <= 0) return false;
    auto* half = dynamic_cast<tTVPSoftwareTexture2D_halfscale*>(inputs[0].first);
    if (!half || !half->reduced()) return false;
    const auto* source = inputs[0].second;
    if (!perspective && count == 2 &&
        source[0].y == source[1].y && source[1].x == source[5].x &&
        source[0].x == source[2].x && source[2].y == source[5].y &&
        destination[0].y == destination[1].y && destination[1].x == destination[5].x &&
        destination[0].x == destination[2].x && destination[2].y == destination[5].y)
        return false;
    tTVPSoftwareTexture2D sampled(nullptr, 0, half->GetWidth(), half->GetHeight(), TVPTextureFormat::RGBA);
    half->sample(sampled, 0, 0, half->GetWidth(), half->GetHeight(),
                 half->GetWidth(), half->GetHeight(), 0);
    tRenderTexQuadArray::Element mapped[] = {{&sampled, source}};
    if (perspective)
        manager->OperatePerspective(method, count, target, reference, clip, destination, mapped);
    else
        manager->OperateTriangles(method, count, target, reference, clip, destination, mapped);
    return true;
}
