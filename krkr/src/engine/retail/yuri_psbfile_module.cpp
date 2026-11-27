#include "tjsCommHead.h"

#include "StorageIntf.h"
#include "TextStream.h"
#include "UtilStreams.h"
#include "krkrvita/psb.hpp"
#include "krkrvita/retail_bootstrap.hpp"
#include "ncbind/ncbind.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <memory>
#include <mutex>
#include <limits>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#define NCB_MODULE_NAME TJS_W("psbfile.dll")

namespace {

ttstr utf8_to_tjs(std::string_view text) {
    if (text.size() > static_cast<std::size_t>(INT_MAX))
        TVPThrowExceptionMessage(TJS_W("PSB string is too large"));
    ttstr output;
    if (!TVPStringDecode(text.data(), static_cast<int>(text.size()), output,
                         TJS_W("utf8"))) {
        TVPThrowExceptionMessage(TJS_W("PSB contains invalid UTF-8"));
    }
    return output;
}

// Builds the TJS value of a PSB while it is parsed. A scene file holds
// hundreds of thousands of nodes, too many to also keep as a second tree.
class TjsSink final : public krkrvita::PsbSink {
public:
    struct Resource {
        ttstr name;
        std::size_t offset;
        std::size_t size;
    };

    ~TjsSink() override {
        for (auto& frame : open_) frame.object->Release();
    }

    tTJSVariant root;
    // The binary members of the root object, which psb:// serves.
    std::vector<Resource> resources;

    void null_value() override { add(tTJSVariant()); }
    void boolean(bool value) override { add(tTJSVariant(value)); }
    void integer(std::int64_t value) override {
        add(tTJSVariant(static_cast<tjs_int64>(value)));
    }
    void real(double value) override {
        add(tTJSVariant(static_cast<tjs_real>(value)));
    }
    void string(std::string_view value) override {
        add(tTJSVariant(convert(strings_, value)));
    }
    void binary(const std::uint8_t* data, std::size_t size,
                std::size_t offset) override {
        if (size > static_cast<std::size_t>(std::numeric_limits<tjs_uint>::max()))
            TVPThrowExceptionMessage(TJS_W("PSB binary resource is too large"));
        if (open_.size() == 1 && !open_.back().array)
            resources.push_back({open_.back().key, offset, size});
        add(tTJSVariant(size ? data : nullptr, static_cast<tjs_uint>(size)));
    }
    void begin_array(std::size_t) override {
        open_.push_back({TJSCreateArrayObject(), true, 0, ttstr()});
    }
    void begin_object(std::size_t) override {
        open_.push_back({TJSCreateDictionaryObject(), false, 0, ttstr()});
    }
    void key(std::string_view name) override {
        open_.back().key = convert(keys_, name);
    }
    void end_array() override { close(); }
    void end_object() override { close(); }

private:
    struct Frame {
        iTJSDispatch2* object;
        bool array;
        tjs_int next;
        ttstr key;
    };

    void add(const tTJSVariant& value) {
        if (open_.empty()) {
            root = value;
            return;
        }
        auto& frame = open_.back();
        // The shared key string carries its hash; an empty key has none.
        auto* name = frame.key.AsVariantStringNoAddRef();
        const tjs_error result = frame.array
            ? frame.object->PropSetByNum(TJS_MEMBERENSURE, frame.next++,
                                         &value, frame.object)
            : name ? frame.object->PropSetByVS(TJS_MEMBERENSURE, name, &value,
                                               frame.object)
                   : frame.object->PropSet(TJS_MEMBERENSURE, TJS_W(""), nullptr,
                                           &value, frame.object);
        if (TJS_FAILED(result))
            TVPThrowExceptionMessage(TJS_W("Cannot create PSB value"));
    }

    void close() {
        const tTJSVariant value(open_.back().object, open_.back().object);
        open_.back().object->Release();
        open_.pop_back();
        add(value);
    }

    // A PSB stores each key and string once and refers to it by index, so
    // the parser passes the same bytes for every use: convert each once and
    // let its uses share the TJS string. A scene file has about 245,000 keys
    // and strings but only a few thousand distinct ones.
    using Converted = std::unordered_map<const char*, ttstr>;
    static const ttstr& convert(Converted& converted, std::string_view text) {
        const auto found = converted.find(text.data());
        if (found != converted.end()) return found->second;
        return converted.emplace(text.data(), utf8_to_tjs(text)).first->second;
    }

    std::vector<Frame> open_;
    Converted keys_, strings_;
};

std::vector<std::uint8_t> read_storage(const ttstr& path) {
    std::unique_ptr<tTJSBinaryStream> stream(
        TVPCreateStream(path, TJS_BS_READ));
    if (!stream) TVPThrowExceptionMessage(TJS_W("Cannot open PSB storage"));
    const auto length = stream->GetSize();
    if (length == 0 || length > 256u * 1024u * 1024u ||
        length > static_cast<tjs_uint64>(
            std::numeric_limits<std::size_t>::max())) {
        TVPThrowExceptionMessage(TJS_W("Invalid PSB storage size"));
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto request = static_cast<tjs_uint>(std::min<std::size_t>(
            bytes.size() - offset, 64u * 1024u));
        const auto amount = stream->Read(bytes.data() + offset, request);
        if (!amount) break;
        offset += amount;
    }
    if (offset != bytes.size())
        TVPThrowExceptionMessage(TJS_W("Cannot read complete PSB storage"));
    return bytes;
}

using PsbBinary = std::shared_ptr<const std::vector<std::uint8_t>>;

// Serves the images embedded in loaded PSB files as
// psb://<file name>/<resource name>, the form KAGEX scripts open them by.
class PsbMedia final : public iTVPStorageMedia {
public:
    void TJS_INTF_METHOD AddRef() override {}
    void TJS_INTF_METHOD Release() override {}
    void TJS_INTF_METHOD GetName(ttstr& name) override { name = TJS_W("psb"); }
    void TJS_INTF_METHOD NormalizeDomainName(ttstr& name) override {
        name.ToLowerCase();
    }
    void TJS_INTF_METHOD NormalizePathName(ttstr& name) override {
        name.ToLowerCase();
    }
    bool TJS_INTF_METHOD CheckExistentStorage(const ttstr& name) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return resources_.count(key(name)) != 0;
    }
    tTJSBinaryStream* TJS_INTF_METHOD Open(const ttstr& name,
                                           tjs_uint32 flags) override {
        Entry entry;
        PsbBinary held;
        {
            // The asynchronous image loader opens resources on its own thread.
            std::lock_guard<std::mutex> lock(mutex_);
            const auto found = resources_.find(key(name));
            if (flags != TJS_BS_READ || found == resources_.end())
                TVPThrowExceptionMessage(TJS_W("Cannot open PSB resource"));
            entry = found->second;
            held = entry.unpacked;
            if (!held && entry.storage == recent_storage_) held = recent_;
        }
        if (held) return new Stream(std::move(held), entry.offset, entry.size);
        auto bytes = std::make_shared<std::vector<std::uint8_t>>(entry.size);
        std::unique_ptr<tTJSBinaryStream> stream(
            TVPCreateStream(entry.storage, TJS_BS_READ));
        stream->SetPosition(entry.offset);
        stream->ReadBuffer(bytes->data(), static_cast<tjs_uint>(entry.size));
        return new Stream(std::move(bytes), 0, entry.size);
    }
    void TJS_INTF_METHOD GetListAt(const ttstr&, iTVPStorageLister*) override {}
    void TJS_INTF_METHOD GetLocallyAccessibleName(ttstr& name) override {
        name.Clear();
    }

    // Replaces the resources of one file, so reloading it does not leak.
    // Only their location is kept: a UI file embeds megabytes of images. The
    // bytes of the last loaded file that has images are held as well
    // (`bytes`, null for an MDF file, whose payload `unpacked` holds; up to
    // recent_limit), since its images are usually opened right after it is
    // loaded and the memory card reads only about 14 MB/s.
    void set(const ttstr& storage, const std::vector<TjsSink::Resource>& found,
             PsbBinary unpacked, PsbBinary bytes) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (bytes && !found.empty()) {
            recent_storage_ = storage;
            recent_ = bytes->size() <= recent_limit ? std::move(bytes) : nullptr;
        }
        ttstr domain = TVPExtractStorageName(storage);
        domain.ToLowerCase();
        const ttstr prefix = domain + TJS_W("/");
        for (auto it = resources_.begin(); it != resources_.end();) {
            if (it->first.StartsWith(prefix)) it = resources_.erase(it);
            else ++it;
        }
        for (const auto& resource : found) {
            ttstr leaf = resource.name;
            leaf.ToLowerCase();
            resources_[prefix + leaf] =
                {storage, resource.offset, resource.size, unpacked};
        }
    }

private:
    static constexpr std::size_t recent_limit = 8u * 1024u * 1024u;

    // A resource read in place from the bytes that hold it.
    class Stream final : public tTVPMemoryStream {
    public:
        Stream(PsbBinary bytes, std::size_t offset, std::size_t size)
            : tTVPMemoryStream(bytes->data() + offset,
                               static_cast<tjs_uint>(size)),
              bytes_(std::move(bytes)) {}
    private:
        PsbBinary bytes_;
    };

    static ttstr key(const ttstr& name) {
        ttstr result = name;
        while (result.StartsWith(TJS_W("./")) || result.StartsWith(TJS_W("/")))
            result = result.c_str() + (result[0] == TJS_W('/') ? 1 : 2);
        result.ToLowerCase();
        return result;
    }

    struct Entry {
        ttstr storage;
        std::size_t offset;
        std::size_t size;
        // The whole payload of an MDF-compressed file, which has no
        // seekable form on disk.
        PsbBinary unpacked;
    };

    std::mutex mutex_;
    std::map<ttstr, Entry> resources_;
    ttstr recent_storage_;
    PsbBinary recent_;
};

PsbMedia& psb_media() {
    static PsbMedia* media = [] {
        auto* created = new PsbMedia();
        TVPRegisterStorageMedia(created);
        return created;
    }();
    return *media;
}

class NI_PSBFile final : public tTJSNativeInstance {
public:
    tjs_error TJS_INTF_METHOD Construct(tjs_int numparams,
                                        tTJSVariant** param,
                                        iTJSDispatch2*) override {
        // Both plugin generations are in use: `new PSBFile(storage)` and
        // `new PSBFile()` followed by `load(storage)`.
        if (numparams >= 1) load(*param[0]);
        return TJS_S_OK;
    }

    void load(const tTJSVariant& source) {
        const std::uint8_t* data = nullptr;
        std::size_t size = 0;
        std::shared_ptr<std::vector<std::uint8_t>> storage;
        if (source.Type() == tvtOctet) {
            const auto* octet = source.AsOctetNoAddRef();
            if (!octet) TVPThrowExceptionMessage(TJS_W("Empty PSB octet"));
            data = octet->GetData();
            size = octet->GetLength();
        } else if (source.Type() == tvtString) {
            storage = std::make_shared<std::vector<std::uint8_t>>(
                read_storage(ttstr(source)));
            data = storage->data();
            size = storage->size();
        } else {
            TVPThrowExceptionMessage(TJS_W("PSBFile requires a storage or octet"));
        }
        PsbBinary unpacked;
        if (krkrvita::is_mdf(data, size)) {
            auto payload = std::make_shared<std::vector<std::uint8_t>>();
            if (!krkrvita::unpack_mdf(data, size, *payload))
                TVPThrowExceptionMessage(TJS_W("Cannot decompress PSB"));
            storage.reset();
            data = payload->data();
            size = payload->size();
            unpacked = std::move(payload);
        }
        TjsSink sink;
        std::string error;
        if (!krkrvita::parse_psb(data, size, sink, &error)) {
            const auto message = utf8_to_tjs("Cannot parse PSB: " + error);
            TVPThrowExceptionMessage(message.c_str());
        }
        root_ = sink.root;
        if (source.Type() == tvtString)
            psb_media().set(ttstr(source), sink.resources, unpacked,
                            std::move(storage));
    }

    const tTJSVariant& root() const { return root_; }

private:
    tTJSVariant root_;
};

iTJSNativeInstance* TJS_INTF_METHOD create_psb_instance() {
    return new NI_PSBFile();
}

#ifdef TJS_NATIVE_CLASSID_NAME
#undef TJS_NATIVE_CLASSID_NAME
#undef TJS_NCM_REG_THIS
#undef TJS_NATIVE_SET_ClassID
#endif
#define TJS_NATIVE_CLASSID_NAME ClassID_PSBFile
static tjs_int32 TJS_NATIVE_CLASSID_NAME = -1;

iTJSDispatch2* create_psb_class() {
    tTJSNativeClassForPlugin* classobj =
        TJSCreateNativeClassForPlugin(TJS_W("PSBFile"), create_psb_instance);
#define TJS_NCM_REG_THIS classobj
#define TJS_NATIVE_SET_ClassID TJS_NATIVE_CLASSID_NAME = TJS_NCM_CLASSID;
    TJS_BEGIN_NATIVE_MEMBERS(PSBFile)
        TJS_DECL_EMPTY_FINALIZE_METHOD
        TJS_BEGIN_NATIVE_CONSTRUCTOR_DECL(_this, NI_PSBFile, PSBFile)
        {
            return TJS_S_OK;
        }
        TJS_END_NATIVE_CONSTRUCTOR_DECL(PSBFile)
        TJS_BEGIN_NATIVE_METHOD_DECL(load)
        {
            TJS_GET_NATIVE_INSTANCE(_this, NI_PSBFile);
            if (numparams < 1) return TJS_E_BADPARAMCOUNT;
            _this->load(*param[0]);
            if (result) *result = true;
            return TJS_S_OK;
        }
        TJS_END_NATIVE_METHOD_DECL(load)
        TJS_BEGIN_NATIVE_PROP_DECL(root)
        {
            TJS_BEGIN_NATIVE_PROP_GETTER
            {
                TJS_GET_NATIVE_INSTANCE(_this, NI_PSBFile);
                *result = _this->root();
                return TJS_S_OK;
            }
            TJS_END_NATIVE_PROP_GETTER
            TJS_DENY_NATIVE_PROP_SETTER
        }
        TJS_END_NATIVE_PROP_DECL(root)
    TJS_END_NATIVE_MEMBERS
    return classobj;
}

void add_global_member(iTJSDispatch2* global, const tjs_char* name,
                       iTJSDispatch2* member) {
    tTJSVariant value(member);
    member->Release();
    if (TJS_FAILED(global->PropSet(TJS_MEMBERENSURE, name, nullptr,
                                   &value, global))) {
        TVPThrowExceptionMessage(TJS_W("Cannot register PSBFile"));
    }
}

void register_psbfile() {
    iTJSDispatch2* global = TVPGetScriptDispatch();
    if (!global) TVPThrowExceptionMessage(TJS_W("No script engine for PSBFile"));
    add_global_member(global, TJS_W("PSBFile"), create_psb_class());
    psb_media();
    global->Release();
}

void mark_psbfile_ready() {
    krkrvita_boot_trace("retail-psbfile-ready");
}

} // namespace

NCB_PRE_REGIST_CALLBACK(register_psbfile);
NCB_POST_REGIST_CALLBACK(mark_psbfile_ready);
