    static iTVPTexture2D* image(tTJSBinaryStream* stream, tTVPGraphicHandlerType* handler,
                              std::vector<tTVPGraphicMetaInfoPair>** metadata,
                              krkrvita::BitmapScale scale) {
        if (handler->IsPlugin || (handler->LoadHandler != TVPLoadPNG && handler->LoadHandler != TVPLoadTLG &&
                                  !TVPIsBuiltinGraphicRouter(handler))) {
            return nullptr;
        }
        const auto format = krkrvita::fused_format(*stream, scale);
        if (format == krkrvita::FusedFormat::None) return nullptr;
        struct Decode {
            krkrvita::BitmapScale scale;
            bool preserve;
            std::unique_ptr<tTVPSoftwareTexture2D_logical> texture;
            std::unique_ptr<krkrvita::ReducedScanlines> rows;
            std::vector<tTVPGraphicMetaInfoPair> metadata;
        } decode{scale, format == krkrvita::FusedFormat::TLG5, {}, {}, {}};
        const auto size = [](void* p, tjs_uint w, tjs_uint h, tTVPGraphicPixelFormat fmt) -> int {
            auto& d = *static_cast<Decode*>(p);
            d.texture.reset(new tTVPSoftwareTexture2D_logical(w, h, TVPTextureFormat::RGBA, d.scale, true));
            d.texture->opaque_ = fmt == gpfRGB || fmt == gpfLuminance;
            auto& storage = *d.texture->storage_;
            d.rows.reset(new krkrvita::ReducedScanlines(w, h, 4, d.scale,
                storage.GetScanLineForWrite(0), storage.GetPitch(), d.preserve));
            return d.rows->pitch();
        };
        const auto row = [](void* p, tjs_int y) -> void* {
            auto& d = *static_cast<Decode*>(p);
            if (y >= 0) return d.rows->row(y);
            d.rows->complete();
            return nullptr;
        };
        const auto meta = [](void* p, const ttstr& key, const ttstr& value) {
            static_cast<Decode*>(p)->metadata.emplace_back(key, value);
        };
        handler->Load(handler->FormatData, &decode, size, row, meta, stream, -1, glmNormal);
        decode.rows->finish();
        if (!decode.metadata.empty()) {
            if (!*metadata) *metadata = new std::vector<tTVPGraphicMetaInfoPair>;
            (*metadata)->insert((*metadata)->end(), decode.metadata.begin(), decode.metadata.end());
        }
        return decode.texture.release();
    }
