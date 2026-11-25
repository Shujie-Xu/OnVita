bool TVPGetFontCacheIdentity(const ttstr& name, std::u16string& identity);

class tGenericFreeTypeFace : public tBaseFreeTypeFace {
    class Source final : public krkrvita::FreeTypeSource {
        std::unique_ptr<tTJSBinaryStream> stream;
    public:
        explicit Source(std::unique_ptr<tTJSBinaryStream> file) : stream(std::move(file)) {}
        unsigned long size() override { return static_cast<unsigned long>(stream->GetSize()); }
        void read(unsigned long offset, unsigned char* data, unsigned long count) override {
            stream->SetPosition(offset);
            if(count) stream->ReadBuffer(data, count);
        }
    };
public:
    std::unique_ptr<krkrvita::FreeTypeSize> view;
    tGenericFreeTypeFace(const ttstr& fontname, tjs_uint32 options) {
        std::lock_guard<std::recursive_mutex> lock(krkrvita::freetype_mutex());
        std::u16string identity;
        TVPGetFontCacheIdentity(fontname, identity);
        auto entry = krkrvita::freetype_face_cache().acquire(FreeTypeLibrary, identity,
            TVP_GET_FACE_INDEX_FROM_OPTIONS(options), [&]() {
                std::unique_ptr<tTJSBinaryStream> stream(TVPCreateFontStream(fontname));
                if(!stream) TVPThrowExceptionMessage(TVPCannotOpenFontFile, fontname);
                return std::make_shared<Source>(std::move(stream));
            }, [](const char* name) {
                ttstr value;
                TVPEncodeUTF8ToUTF16(value, std::string(name ? name : ""));
                return std::u16string(value.c_str());
            });
        if(!entry) TVPThrowExceptionMessage(TVPFontCannotBeUsed, fontname);
        view.reset(new krkrvita::FreeTypeSize(std::move(entry)));
    }
    FT_Face GetFTFace() const override {
        view->activate();
        ++view->entry->generation;
        return view->entry->face;
    }
    void GetFaceNameList(std::vector<ttstr>& dest) const override {
        dest.clear();
        for(const auto& name : view->entry->source->names) dest.emplace_back(name.c_str());
    }
    tjs_char GetDefaultChar() const override { return L' '; }
};
