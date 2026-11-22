#include "krkrvita/evb_storage.hpp"

#include "tjsCommHead.h"
#include "DebugIntf.h"
#include "MsgIntf.h"
#include "StorageIntf.h"
#include "krkrvita/evb_archive.hpp"

#include <psp2/io/dirent.h>

#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace krkrvita {
namespace {

std::u16string_view view(const ttstr& name) {
    return {name.c_str(), static_cast<size_t>(name.GetLen())};
}

bool starts_with(std::u16string_view value, std::u16string_view prefix) {
    return value.substr(0, prefix.size()) == prefix;
}

class EntryStream final : public tTJSBinaryStream {
public:
    EntryStream(const std::string& filename, const evb::Entry& entry)
        : stream_(filename, entry), size_(entry.size) {}

    tjs_uint64 TJS_INTF_METHOD Seek(tjs_int64 offset, tjs_int whence) override {
        tjs_int64 base;
        switch (whence) {
            case TJS_BS_SEEK_SET: base = 0; break;
            case TJS_BS_SEEK_CUR: base = position_; break;
            case TJS_BS_SEEK_END: base = size_; break;
            default: return position_;
        }
        if (offset >= -base && offset <= size_ - base)
            position_ = base + offset;
        return position_;
    }

    tjs_uint TJS_INTF_METHOD Read(void* buffer, tjs_uint size) override {
        try {
            const auto got = stream_.read(position_, buffer, size);
            position_ += got;
            return got;
        } catch (const std::runtime_error& error) {
            TVPThrowExceptionMessage(TJS_W("Cannot read EVB entry: %1"), ttstr(error.what()));
        }
        return 0;
    }

    tjs_uint TJS_INTF_METHOD Write(const void*, tjs_uint) override {
        TVPThrowExceptionMessage(TVPCannotWriteToArchive);
        return 0;
    }

    tjs_uint64 TJS_INTF_METHOD GetSize() override { return size_; }

private:
    evb::Stream stream_;
    const tjs_int64 size_;
    tjs_int64 position_ = 0;
};

struct Source {
    size_t container;
    evb::Entry entry;
};

struct Container {
    evb::Layout layout;
    uint64_t build_date;
    std::string filename;

    auto priority() const {
        return std::tuple<bool, uint64_t, const std::string&>{
            layout == evb::Layout::package, build_date, filename};
    }
};

class EvbMedia final : public iTVPStorageMedia {
public:
    explicit EvbMedia(const ttstr& root) : root_(view(root)) {}

    void TJS_INTF_METHOD AddRef() override { ++references_; }
    void TJS_INTF_METHOD Release() override { if (!--references_) delete this; }
    void TJS_INTF_METHOD GetName(ttstr& name) override { name = TJS_W("evb"); }
    void TJS_INTF_METHOD NormalizeDomainName(ttstr& name) override { name.ToLowerCase(); }
    void TJS_INTF_METHOD NormalizePathName(ttstr& name) override { name.ToLowerCase(); }

    bool TJS_INTF_METHOD CheckExistentStorage(const ttstr& name) override {
        return entries_.find(media_path(name)) != entries_.end();
    }

    tTJSBinaryStream* TJS_INTF_METHOD Open(const ttstr& name, tjs_uint32 flags) override {
        if ((flags & TJS_BS_ACCESS_MASK) != TJS_BS_READ)
            TVPThrowExceptionMessage(TVPCannotWriteToArchive);
        const auto found = entries_.find(media_path(name));
        if (found != entries_.end()) {
            const auto& source = found->second;
            try {
                return new EntryStream(containers_[source.container].filename, source.entry);
            } catch (const std::runtime_error& error) {
                TVPThrowExceptionMessage(TJS_W("Cannot open EVB entry: %1"), ttstr(error.what()));
            }
        }
        TVPThrowExceptionMessage(TVPCannotOpenStorage, name);
        return nullptr;
    }

    void TJS_INTF_METHOD GetListAt(const ttstr& name, iTVPStorageLister* lister) override {
        list(media_path(name), lister);
    }

    void TJS_INTF_METHOD GetLocallyAccessibleName(ttstr& name) override { name.Clear(); }

    void add(std::string filename, evb::Index index) {
        const size_t id = containers_.size();
        containers_.push_back({index.layout, index.build_date, std::move(filename)});
        for (auto& entry : index.entries) {
            if (!entry.game_relative) continue;
            auto key = std::move(entry.path);
            for (auto& c : key)
                if (c >= u'A' && c <= u'Z') c += u'a' - u'A';
            auto [found, inserted] = entries_.try_emplace(std::move(key));
            if (inserted || containers_[found->second.container].priority() <= containers_[id].priority())
                found->second = {id, std::move(entry)};
        }
    }

    ttstr place(std::u16string_view path) const {
        const auto member = project_path(path);
        if (!member) return {};
        const auto found = entries_.find(*member);
        if (found == entries_.end()) return {};
        return ttstr(TJS_W("evb://./")) + ttstr(found->first);
    }

    void list_project(std::u16string_view path, iTVPStorageLister* lister) const {
        if (const auto member = project_path(path)) list(*member, lister);
    }

    bool empty() const { return entries_.empty(); }

private:
    std::optional<std::u16string_view> project_path(std::u16string_view path) const {
        if (!starts_with(path, root_)) return std::nullopt;
        path.remove_prefix(root_.size());
        if (const auto delim = path.find(TVPArchiveDelimiter); delim != path.npos) {
            const auto archive = path.substr(0, delim);
            if (archive != u"data.exe" && (archive.size() < 4 ||
                archive.substr(archive.size() - 4) != u".xp3")) return std::nullopt;
            path.remove_prefix(delim + 1);
        }
        return path;
    }

    static std::u16string_view media_path(const ttstr& name) {
        const auto path = view(name);
        return starts_with(path, u"./") ? path.substr(2) : u"";
    }

    void list(std::u16string_view directory, iTVPStorageLister* lister) const {
        if (!directory.empty() && directory.back() != u'/') return;
        for (auto it = entries_.lower_bound(directory); it != entries_.end() &&
             starts_with(it->first, directory); ++it) {
            const auto name = std::u16string_view(it->first).substr(directory.size());
            if (name.find(u'/') == name.npos) lister->Add(ttstr(name.data(), name.size()));
        }
    }

    int references_ = 1;
    std::u16string root_;
    std::vector<Container> containers_;
    std::map<std::u16string, Source, std::less<>> entries_;
};

EvbMedia* overlay;

} // namespace

void mount_evb_storage(const ttstr& directory) {
    if (overlay) return;
    const std::string native = directory.AsNarrowStdString();
    const SceUID handle = sceIoDopen(native.c_str());
    if (handle < 0) return;
    struct CloseDirectory {
        SceUID handle;
        ~CloseDirectory() { sceIoDclose(handle); }
    } close{handle};
    std::unique_ptr<EvbMedia> media;
    SceIoDirent item{};
    while (sceIoDread(handle, &item) > 0) {
        if (!SCE_S_ISREG(item.d_stat.st_mode)) continue;
        const std::string_view name(item.d_name);
        if (name.size() < 4) continue;
        auto ext = std::string(name.substr(name.size() - 4));
        for (auto& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (ext != ".exe" && ext != ".pck") continue;
        auto path = native + std::string(name);
        evb::Index index;
        try {
            index = evb::index(path);
            if (index.layout == evb::Layout::none ||
                (index.layout == evb::Layout::package) != (ext == ".pck")) continue;
        } catch (const std::runtime_error& error) {
            TVPAddImportantLog(ttstr(TJS_W("Skipping EVB container: ")) + ttstr(path.c_str()) +
                               TJS_W(": ") + ttstr(error.what()));
            continue;
        }
        if (!media) media = std::make_unique<EvbMedia>(TVPNormalizeStorageName(directory));
        media->add(std::move(path), std::move(index));
        TVPAddImportantLog(ttstr(TJS_W("Mounted EVB container: ")) + ttstr(item.d_name));
    }
    if (!media || media->empty()) return;
    TVPRegisterStorageMedia(media.get());
    overlay = media.release();
    overlay->Release();
    TVPClearStorageCaches();
}

ttstr evb_placed_path(const ttstr& normalized) {
    return overlay ? overlay->place(view(normalized)) : ttstr();
}

void list_evb_storage(const ttstr& directory, iTVPStorageLister* lister) {
    if (overlay) overlay->list_project(view(directory), lister);
}

} // namespace krkrvita
