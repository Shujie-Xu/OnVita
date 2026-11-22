#include "xp.h"
#include "xpk.h"
#include "tjsCommHead.h"
#include "tjsNative.h"
#include "tjsError.h"
#include "tjsObject.h"
#include "StorageIntf.h"
#include "tjsUtils.h"
#include "combase.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace TJS;
struct IStream;
static tTJS* engine;
static iTVPStorageMedia* media;
static int logs, host_calls, stream_deletes;

static void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
static iTJSDispatch2* TVPGetScriptDispatch() { return engine->GetGlobal(); }
static void TVPAddLog(const ttstr& text) {
    require(text == ttstr(u"xpk plugin linked via exporter"), "plugin log text");
    ++logs;
}
static void TVPThrowExceptionMessage(const tjs_char* message) { throw eTJSError(message); }
static void TVPThrowPluginUnboundFunctionError(const char* name) { throw std::runtime_error(std::string("unbound SDK export: ") + name); }
void TVPRegisterStorageMedia(iTVPStorageMedia* value) { require(!media, "duplicate storage"); media = value; media->AddRef(); }
void TVPUnregisterStorageMedia(iTVPStorageMedia* value) {
    require(media == value, "storage identity");
    auto count = xpk_proxy_count();
    media->Release(); media = nullptr;
    require(xpk_proxy_count() + 1 == count, "storage unregister drops proxy");
}
ttstr TVPGetMessageByLocale(const std::string&) { return u"integration stream error"; }
namespace TJS {
void TVPConsoleLog(const tjs_char* text) { while (*text) std::fputc(*text++ < 128 ? text[-1] : '?', stderr); std::fputc('\n', stderr); }
}
class HostStream : public tTJSBinaryStream {
    unsigned position = 0;
public:
    ~HostStream() override { ++stream_deletes; }
    tjs_uint64 TJS_INTF_METHOD Seek(tjs_int64 offset, tjs_int whence) override {
        auto next = offset + (whence == TJS_BS_SEEK_CUR ? position : whence == TJS_BS_SEEK_END ? 4 : 0);
        if (next >= 0 && next <= 4) position = next;
        return position;
    }
    tjs_uint TJS_INTF_METHOD Read(void* data, tjs_uint size) override {
        auto count = size < 4 - position ? size : 4 - position;
        std::memcpy(data, "host" + position, count); position += count; return count;
    }
    tjs_uint TJS_INTF_METHOD Write(const void*, tjs_uint) override { return 0; }
    void TJS_INTF_METHOD SetEndOfStorage() override {}
    tjs_uint64 TJS_INTF_METHOD GetSize() override { return 4; }
};
class ComStream : public tTJSBinaryStream {
    IStream* stream;
public:
    explicit ComStream(IStream* value) : stream(value) { stream->AddRef(); }
    ~ComStream() override { stream->Release(); }
    tjs_uint64 TJS_INTF_METHOD Seek(tjs_int64 offset, tjs_int whence) override {
        LARGE_INTEGER move; move.QuadPart = offset;
        ULARGE_INTEGER position{};
        require(stream->Seek(move, whence, &position) == S_OK, "COM Seek"); return position.QuadPart;
    }
    tjs_uint TJS_INTF_METHOD Read(void* data, tjs_uint size) override {
        ULONG count = 0; require(stream->Read(data, size, &count) == S_OK, "COM Read"); return count;
    }
    tjs_uint TJS_INTF_METHOD Write(const void*, tjs_uint) override { return 0; }
    void TJS_INTF_METHOD SetEndOfStorage() override {}
    tjs_uint64 TJS_INTF_METHOD GetSize() override {
        STATSTG stat{}; require(stream->Stat(&stat, STATFLAG_NONAME) == S_OK, "COM Stat"); return stat.cbSize.QuadPart;
    }
};
static tTJSBinaryStream* TVPCreateBinaryStreamAdapter(IStream* value) {
    return value ? static_cast<tTJSBinaryStream*>(new ComStream(value)) : new HostStream;
}
#ifndef __stdcall
#define __stdcall
#endif
#include "xpk_host_stubs.inc"

class HostClosure : public tTJSDispatch {
public:
    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char* name, tjs_uint32*, tTJSVariant* result,
                                     tjs_int count, tTJSVariant** args, iTJSDispatch2*) override {
        if (name) return TJS_E_MEMBERNOTFOUND;
        if (count != 1) return TJS_E_BADPARAMCOUNT;
        ++host_calls;
        if (result) *result = tTJSVariant(static_cast<tjs_int>(*args[0]) + 20);
        return TJS_S_OK;
    }
};
class Lister : public iTVPStorageLister {
public:
    int calls = 0;
    void TJS_INTF_METHOD Add(const ttstr& file) override { require(file == ttstr(u"data"), "storage lister data"); ++calls; }
};
static void expression(const tjs_char* script, const tTJSVariant& expected) {
    tTJSVariant result;
    engine->EvalExpression(script, &result, engine->GetGlobalNoAddRef());
    if (!result.DiscernCompare(expected)) {
        TVPConsoleLog(script);
        TVPConsoleLog(ttstr(result).c_str());
        TVPConsoleLog(ttstr(expected).c_str());
        throw std::runtime_error("script expression result");
    }
}
static void set_global(const tjs_char* name, const tTJSVariant& value) {
    auto global = engine->GetGlobalNoAddRef();
    require(TJS_SUCCEEDED(global->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, name, nullptr, &value, global)), "set global");
}
int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        require(argc == 2, "usage: xpk_e2e plugin.dll");
        engine = new tTJS;
        xp_init(); xpk_init();
#include "xpk_host_exports.inc"
        std::ifstream input(argv[1], std::ios::binary);
        std::vector<unsigned char> image{std::istreambuf_iterator<char>(input), {}};
        xp_module module{};
        require(xp_load(&module, image.data(), image.size(), 0, xp_win32), "xp_load DLL");
        require(xpk_link(&module) == 0 && logs == 1 && media, "V2Link/exporter");
        std::puts("PASS PE DLL xp_load, SDK V2Link/exporter, global/native class registration, TVPAddLog");
        engine->ExecScript(u"var instance = new XpkClass(9); instance.value = 12;", nullptr, engine->GetGlobalNoAddRef());
        expression(u"instance.value", tTJSVariant(12));
        expression(u"instance.add(5)", tTJSVariant(17));
        expression(u"guestStats()", tTJSVariant(100));
        std::puts("PASS native class constructor, iTJSNativeInstance, method/property, callback objthis virtual calls");
        expression(u"guestEcho(123)", tTJSVariant(123));
        expression(u"guestEcho(2.5)", tTJSVariant(2.5));
        expression(u"guestEcho('bridge string')", tTJSVariant(u"bridge string"));
        expression(u"guestEcho(void)", tTJSVariant());
        expression(u"guestEcho(instance) === instance", tTJSVariant(1));
        auto closure = new HostClosure;
        set_global(u"hostOnlyVariant", tTJSVariant(closure));
        closure->Release();
        engine->ExecScript(u"var storedHost = guestEcho(hostOnlyVariant);", nullptr, engine->GetGlobalNoAddRef());
        expression(u"storedHost === hostOnlyVariant", tTJSVariant(1));
        expression(u"guestCallHost(hostOnlyVariant)", tTJSVariant(26));
        require(host_calls == 1, "variant-only host virtual FuncCall");
        expression(u"guestCallHost(function(x) { return x + 30; })", tTJSVariant(36));
        expression(u"guestClosure()(7)", tTJSVariant(21));
        engine->ExecScript(u"var errors = 0; try { guestEcho(); } catch(e) { ++errors; } "
                           u"try { guestCallHost(void); } catch(e) { ++errors; }", nullptr, engine->GetGlobalNoAddRef());
        expression(u"errors", tTJSVariant(2));
        std::puts("PASS int/real/string/void/object variants, variant-only raw host vptr call, host/script and plugin closures");
        const tjs_uint8 bytes[] = {1, 2, 3};
        set_global(u"hostOctets", tTJSVariant(bytes, 3));
        expression(u"guestEcho(hostOctets) === hostOctets", tTJSVariant(1));
        tTJSVariant octet_result;
        engine->EvalExpression(u"guestOctets(hostOctets)", &octet_result, engine->GetGlobalNoAddRef());
        auto octet = octet_result.AsOctetNoAddRef();
        require(octet->GetLength() == 3 && octet->GetData()[0] == 2 && octet->GetData()[2] == 4, "octet bytes");
        set_global(u"emptyOctets", tTJSVariant(bytes, 0));
        expression(u"guestEcho(emptyOctets).length", tTJSVariant(0));
        engine->ExecScript(u"try { guestOctets(emptyOctets); } catch(e) { ++errors; }", nullptr, engine->GetGlobalNoAddRef());
        expression(u"errors", tTJSVariant(3));
        std::puts("PASS octet variants and explicit octet allocation/data/length exchange");
        expression(u"guestReadHost()", tTJSVariant(1));
        require(stream_deletes == 1, "host stream deleting destructor");
        expression(u"guestReadCom()", tTJSVariant(1));
        std::puts("PASS guest IStream through native binary stream adapter and raw host-object identity");
        ttstr name; media->GetName(name); require(name == ttstr(u"guest"), "media name");
        Lister lister; media->GetListAt(u"", &lister); require(lister.calls == 1, "lister callback");
        std::unique_ptr<tTJSBinaryStream> stream(media->Open(u"data", 0));
        char data[8] = {};
        require(stream->GetSize() == 5 && stream->Read(data, 8) == 5 && std::string(data, 5) == "guest", "guest stream read");
        require(stream->Read(data, 1) == 0 && stream->Seek(-1, TJS_BS_SEEK_END) == 4 && stream->Read(data, 8) == 1 && data[0] == 't', "guest stream EOF/seek");
        stream.reset(); xpk_rethrow();
        std::puts("PASS host stream to guest, guest storage/stream to host, lister callback, Seek/EOF/deleting destructors");
        engine->ExecScript(u"var caught = ''; try { guestRaise(); } catch(e) { caught = e.message; }", nullptr, engine->GetGlobalNoAddRef());
        expression(u"caught", tTJSVariant(u"xpk guest exception"));
        bool caught_native = false;
        try { expression(u"guestRaise()", tTJSVariant()); } catch (const eTJSError& error) {
            caught_native = error.GetMessage() == ttstr(u"xpk guest exception");
        }
        require(caught_native, "eTJSError exception type");
        expression(u"guestEcho(42)", tTJSVariant(42));
        std::puts("PASS TVPThrowExceptionMessage, host eTJSError, TJS script try/catch, post-abort recovery");
        engine->ExecScript(u"invalidate instance; instance = void;", nullptr, engine->GetGlobalNoAddRef());
        expression(u"guestStats()", tTJSVariant(111));
        uint32_t result;
        require(xp_call(xp_export(&module, "V2Unlink"), &result, 0), "V2Unlink"); xpk_rethrow();
        require(result == 0 && !media, "storage unregister");
        octet_result.Clear(); engine->Shutdown(); engine->Release();
        std::puts("PASS native instance Invalidate/Destruct and V2Unlink/storage release");
        return 0;
    } catch (const eTJS& error) {
        std::fprintf(stderr, "FAIL TJS: "); TVPConsoleLog(error.GetMessage().c_str());
    } catch (const std::exception& error) { std::fprintf(stderr, "FAIL: %s\n", error.what()); }
    return 1;
}
