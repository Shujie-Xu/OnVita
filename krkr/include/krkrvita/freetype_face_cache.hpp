#pragma once

#include "krkrvita/font_metrics.hpp"
#include "krkrvita/ms_gothic_fast_path.hpp"
#include <cstdint>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_SIZES_H
#include FT_TRUETYPE_TABLES_H
#include <algorithm>
#include <exception>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace krkrvita {

inline std::recursive_mutex& freetype_mutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

struct FreeTypeSource {
    virtual ~FreeTypeSource() = default;
    virtual unsigned long size() = 0;
    virtual void read(unsigned long offset, unsigned char* data, unsigned long count) = 0;
    std::vector<std::u16string> names;
    bool names_ready = false;
    std::exception_ptr error;
};

inline std::uint32_t next_freetype_face_serial() {
    std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
    static std::uint32_t serial = 0;
    return ++serial;
}

struct FreeTypeCachedFace {
    const std::uint32_t serial = next_freetype_face_serial();
    FT_Library library;
    std::shared_ptr<FreeTypeSource> source;
    FT_StreamRec stream{};
    FT_Face face = nullptr;
    int ascent = 0;
    const void* owner = nullptr;
    std::uint64_t generation = 0;

    FreeTypeCachedFace(FT_Library lib, std::shared_ptr<FreeTypeSource> file)
        : library(lib), source(std::move(file)) {
        stream.size = source->size();
        FT_Reference_Library(library);
        stream.descriptor.pointer = source.get();
        stream.read = [](FT_Stream io, unsigned long offset, unsigned char* data, unsigned long count) -> unsigned long {
            auto& file = *static_cast<FreeTypeSource*>(io->descriptor.pointer);
            try { file.read(offset, data, count); return count; }
            catch (...) {
                if (!file.error) file.error = std::current_exception();
                return count ? 0 : 1;
            }
        };
        stream.close = [](FT_Stream) {};
    }
    ~FreeTypeCachedFace() {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        if (face) FT_Done_Face(face);
        FT_Done_Library(library);
    }
    void check_read() {
        auto error = std::move(source->error);
        source->error = nullptr;
        if (error) std::rethrow_exception(error);
    }
    bool open(long index) {
        FT_Open_Args args{};
        args.flags = FT_OPEN_STREAM;
        args.stream = &stream;
        const auto error = FT_Open_Face(library, &args, index, &face);
        check_read();
        if (error) return false;
        if (!face->charmap) {
            for (int i = 0; i < face->num_charmaps; ++i) {
                const auto encoding = face->charmaps[i]->encoding;
                if (encoding != FT_ENCODING_NONE && encoding != FT_ENCODING_APPLE_ROMAN &&
                    !FT_Select_Charmap(face, encoding)) break;
            }
        }
        const auto* os2 = face->ascender > face->units_per_EM
            ? static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(face, ft_sfnt_os2)) : nullptr;
        ascent = font_em_ascent(face->units_per_EM, face->ascender,
            os2 ? os2->sTypoAscender : 0, os2 ? os2->sTypoDescender : 0);
        check_read();
        return true;
    }
};

struct FreeTypeReadCheck {
    FreeTypeCachedFace* entry;
    int exceptions = std::uncaught_exceptions();
    ~FreeTypeReadCheck() noexcept(false) {
        if (std::uncaught_exceptions() == exceptions) entry->check_read();
    }
};

class FreeTypeFaceCache {
    struct Item {
        std::shared_ptr<FreeTypeCachedFace> face;
    };
    std::list<Item> resident_;
    struct File {
        std::weak_ptr<FreeTypeSource> source;
        std::map<long, std::weak_ptr<FreeTypeCachedFace>> faces;
    };
    std::map<std::u16string, File> files_;
    std::size_t limit_;

public:
    explicit FreeTypeFaceCache(std::size_t limit = 16) : limit_(limit) {}
    void clear() {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        resident_.clear(); files_.clear();
    }
    std::size_t resident_count() const {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        return resident_.size();
    }

    template<class Factory, class Convert>
    std::shared_ptr<FreeTypeCachedFace> acquire(FT_Library library,
        const std::u16string& identity, long index, Factory factory, Convert convert) {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        for (auto it = files_.begin(); it != files_.end();)
            if (it->second.source.expired()) it = files_.erase(it); else ++it;
        File temporary;
        auto& file = identity.empty() ? temporary : files_[identity];
        auto source = file.source.lock();
        if (!source) { source = factory(); file.source = source; }
        if (!source) return nullptr;
        const auto get = [&](long which) -> std::shared_ptr<FreeTypeCachedFace> {
            auto value = file.faces[which].lock();
            if (value && value->library == library) {
                for (auto it = resident_.begin(); it != resident_.end(); ++it)
                    if (it->face == value) { resident_.splice(resident_.begin(), resident_, it); break; }
                return value;
            }
            value = std::make_shared<FreeTypeCachedFace>(library, source);
            if (!value->open(which)) return nullptr;
            if (!identity.empty()) {
                while (resident_.size() >= limit_ && !resident_.empty()) {
                    auto it = std::find_if(resident_.rbegin(), resident_.rend(),
                        [](const Item& item) { return item.face.use_count() == 1; });
                    if (it == resident_.rend()) break;
                    resident_.erase(std::next(it).base());
                }
                if (resident_.size() < limit_) resident_.push_front({value});
                file.faces[which] = value;
            }
            return value;
        };
        std::shared_ptr<FreeTypeCachedFace> selected;
        if (!source->names_ready) {
            source->names.clear();
            long count = 1;
            for (long i = 0; i < count; ++i) {
                auto value = get(i);
                if (!value) source->names.emplace_back();
                else {
                    count = value->face->num_faces;
                    source->names.push_back(convert(value->face->family_name));
                    if (i == index) selected = value;
                }
            }
            source->names_ready = true;
        }
        return selected ? selected : get(index);
    }
};

inline FreeTypeFaceCache& freetype_face_cache() {
    static FreeTypeFaceCache cache;
    return cache;
}

// The glyph slot values Yuri reads to measure a glyph, captured after
// FT_Load_Glyph and the bold/italic transforms.
struct FreeTypeGlyphMetrics {
    FT_Glyph_Metrics metrics;
    FT_Vector advance;
};

// One process-wide table bounds memory however many faces are alive and lets
// a face's metrics outlive the Yuri objects that come and go around it. Keys
// carry the shared face's serial, which is never reused.
inline YuriGlyphMetricsCache<FreeTypeGlyphMetrics, 2048>& freetype_glyph_metrics_cache() {
    static YuriGlyphMetricsCache<FreeTypeGlyphMetrics, 2048> cache;
    return cache;
}

class FreeTypeSize {
public:
    std::shared_ptr<FreeTypeCachedFace> entry;
    FT_Size size = nullptr;
    std::uint64_t generation = 0;
    explicit FreeTypeSize(std::shared_ptr<FreeTypeCachedFace> face) : entry(std::move(face)) {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        if (FT_New_Size(entry->face, &size)) throw std::bad_alloc();
    }
    FreeTypeSize(const FreeTypeSize&) = delete;
    ~FreeTypeSize() {
        std::lock_guard<std::recursive_mutex> lock(freetype_mutex());
        if (entry->owner == this) entry->owner = nullptr;
        FT_Done_Size(size);
    }
    bool activate() {
        if (entry->owner != this) { entry->owner = this; ++entry->generation; }
        if (entry->face->size != size) FT_Activate_Size(size);
        const bool changed = generation != entry->generation;
        generation = entry->generation;
        return changed;
    }
};

} // namespace krkrvita
