#include "xpk.h"
#include "tjsCommHead.h"
#include "tjsNative.h"
#include "tjsError.h"
#include "tjsUtils.h"
#include "StorageIntf.h"
#include "XP3Archive.h"
#include "EventIntf.h"
#include "PluginImpl.h"
#include "GraphicsLoaderIntf.h"
#include "combase.h"
#include "transhandler.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>
#include "tjsObject.h"

using namespace TJS;
namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
uint32_t address(const void* value) { return reinterpret_cast<uint32_t>(value); }
uint32_t export_address(const char* name) {
    uint32_t object = xpk_exporter(), result = 0, output = 0;
    require(xp_call((*reinterpret_cast<uint32_t**>(object))[1], &result, 4, object, address(&name), address(&output), 1), "export query");
    xpk_rethrow(); require(result && output, "export not registered"); return output;
}
uint32_t blob(std::initializer_list<uint8_t> bytes) {
    auto code = static_cast<uint8_t*>(xp_alloc(bytes.size()));
    std::copy(bytes.begin(), bytes.end(), code); xp_code(code, bytes.size()); return address(code);
}
struct guest_object {
    uint32_t table, refs = 1, low = 0, high = 0;
    explicit guest_object(size_t count) {
        auto slots = static_cast<uint32_t*>(xp_alloc(count * 4));
        std::fill(slots, slots + count, blob({0x31,0xc0,0xc3}));
        table = address(slots);
    }
    uint32_t& slot(size_t i) { return reinterpret_cast<uint32_t*>(table)[i]; }
};
uint64_t ref_call(uint32_t* args, void* add) {
    auto object = reinterpret_cast<guest_object*>(args[0]);
    if (add) ++object->refs; else --object->refs;
    return object->refs;
}
uint64_t rejected_release(uint32_t* args, void* output) {
    require(!*static_cast<iTVPBaseTransHandler**>(output), "clear output before guest Release");
    return ref_call(args, nullptr);
}
class native_transition : public iTVPBaseTransHandler {
public:
    int refs = 1;
    tjs_error TJS_INTF_METHOD AddRef() override { ++refs; return TJS_S_OK; }
    tjs_error TJS_INTF_METHOD Release() override { --refs; return TJS_S_OK; }
    tjs_error TJS_INTF_METHOD SetOption(iTVPSimpleOptionProvider*) override { return TJS_S_OK; }
};
struct transition_result {
    uint32_t handler;
    tTVPTransUpdateType update;
    tjs_error status = TJS_S_OK;
};
uint64_t start_transition(uint32_t* args, void* context) {
    auto result = static_cast<transition_result*>(context);
    if (TJS_FAILED(result->status)) return static_cast<uint32_t>(result->status);
    if (args[8]) *reinterpret_cast<tTVPTransType*>(args[8]) = ttSimple;
    if (args[9]) *reinterpret_cast<tTVPTransUpdateType*>(args[9]) = result->update;
    if (args[10]) *reinterpret_cast<uint32_t*>(args[10]) = result->handler;
    return result->status;
}
uint64_t divisible_process(uint32_t* args, void*) {
    auto data = reinterpret_cast<tTVPDivisibleData*>(args[1]);
    data->DestLeft = data->Left + data->Width;
    return TJS_S_OK;
}
uint64_t give_update_process(uint32_t* args, void*) {
    auto handler = reinterpret_cast<guest_object*>(args[0]);
    handler->low = args[1]; handler->high = args[2];
    require(!args[3] && !args[4] && !args[5] && !args[6], "give-update pointer arguments");
    return 29;
}
void construct_variant(tTJSVariant* value) { new (value) tTJSVariant(); }
iTJSDispatch2* expected_dispatch;
bool throw_variant;
void inspect_variant(tTJSVariant* value, iTJSDispatch2* context) {
    require(value->AsObjectNoAddRef() == expected_dispatch && context == expected_dispatch, "typed variant/interface enter");
    if (throw_variant) throw std::runtime_error("native variant exception");
}
tTJSVariant class_result(tTJSVariant*, const tTJSVariant& value) {
    require(value.AsObjectNoAddRef() == expected_dispatch, "typed reference enter");
    return tTJSVariant(expected_dispatch);
}
tTJSVariant& closure_argument(tTJSVariant* value, tTJSVariantClosure closure) {
    require(closure.Object == expected_dispatch && closure.ObjThis == expected_dispatch, "by-value closure enter");
    return *value;
}
double real_result(tTJSVariant*) { return 1.25; }
unsigned graphic_registrations;
void register_graphics(const ttstr&, tTVPGraphicLoadingHandlerForPlugin, tTVPGraphicHeaderLoadingHandlerForPlugin,
                       tTVPGraphicSaveHandlerForPlugin, tTVPGraphicAcceptSaveHandler, void*) {
    ++graphic_registrations;
}
uint64_t guest_stat(uint32_t* args, void*) {
    if (!args[1]) return static_cast<uint32_t>(E_INVALIDARG);
    auto words = reinterpret_cast<uint32_t*>(args[1]);
    for (uint32_t i = 0; i < 18; ++i) words[i] = 0x1000 + i;
    return static_cast<uint32_t>(args[2] ? E_FAIL : S_OK);
}
class NativeCom : public IStream {
public:
    ULONG references = 1;
    HRESULT QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG AddRef() override { return ++references; }
    ULONG Release() override { return --references; }
    HRESULT Read(void* data, ULONG count, ULONG* read) override {
        if (count) *static_cast<char*>(data) = 'x';
        if (read) *read = count ? 1 : 0;
        return S_OK;
    }
    HRESULT Write(const void*, ULONG, ULONG*) override { return E_NOTIMPL; }
    HRESULT Seek(LARGE_INTEGER, DWORD, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT Commit(DWORD) override { return E_NOTIMPL; }
    HRESULT Revert() override { return E_NOTIMPL; }
    HRESULT LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT Stat(STATSTG* output, DWORD flags) override {
        if (!output) return E_INVALIDARG;
        std::memset(output, 0xab, sizeof *output);
        output->cbSize.QuadPart = UINT64_C(0x123456789abcdef0);
        output->grfStateBits = 0x87654321;
        return flags ? E_FAIL : S_OK;
    }
    HRESULT Clone(IStream**) override { return E_NOTIMPL; }
};
class ThreadedCom : public NativeCom {
public:
    NativeCom exposed;
    HRESULT Read(void* data, ULONG count, ULONG* read) override {
        xpk_to_guest("IStream *", &exposed);
        return NativeCom::Read(data, count, read);
    }
};
void threaded_bridge(bool callbacks_only = false) {
    constexpr int iterations = 12000;
    auto baseline = xpk_proxy_count();
    guest_object stream(14), transient(14), media(9);
    auto release = blob({0x31,0xc0,0xc2,4,0});
    stream.slot(3) = blob({0x8b,0x44,0x24,8,0xc6,0,0x61,0x8b,0x44,0x24,16,
                           0xc7,0,1,0,0,0,0x31,0xc0,0xc2,16,0});
    stream.slot(5) = blob({0x8b,0x44,0x24,20,0x8b,0x54,0x24,8,0x89,0x10,
                           0x8b,0x54,0x24,12,0x89,0x50,4,0x31,0xc0,0xc2,20,0});
    stream.slot(2) = transient.slot(2) = release;
    std::atomic<uint32_t> media_refs{1};
    media.slot(0) = xp_host("threaded.AddRef", +[](uint32_t*, void* value) -> uint64_t {
        return ++*static_cast<std::atomic<uint32_t>*>(value);
    }, &media_refs, 1, XP_CDECL);
    media.slot(1) = xp_host("threaded.Release", +[](uint32_t*, void* value) -> uint64_t {
        return --*static_cast<std::atomic<uint32_t>*>(value);
    }, &media_refs, 1, XP_CDECL);
    auto proxy = static_cast<IStream*>(xpk_to_host("IStream *", address(&stream)));
    auto owner = static_cast<iTVPStorageMedia*>(xpk_to_host("iTVPStorageMedia *", address(&media)));
    owner->AddRef();
    ThreadedCom native[2];
    tTJSNativeClassMethodCallback callbacks[2];
    for (int i = 0; i < 2; ++i) {
        xpk_to_guest("IStream *", &native[i]);
        callbacks[i] = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host(
            "tTJSNativeClassMethodCallback", blob({0x8b,0x44,0x24,8,0x83,0xc0,static_cast<uint8_t>(17 + i),0xc3})));
    }
    std::array<uint32_t, 128> callback_code;
    for (auto& code : callback_code) code = blob({0x31,0xc0,0xc3});
    auto type = +[](tTJSVariant* value) { return value->Type(); };
    const char* signature = "tTJSVariantType tTJSVariant::Type()";
    xpk_add_export(signature, reinterpret_cast<void*>(type));
    std::atomic<int> ready{0};
    std::atomic<bool> start{false};
    std::exception_ptr errors[3];
    auto run = [&](int index) {
        try {
            xp_init();
            ++ready;
            while (!start.load()) std::this_thread::yield();
            tTJSVariant value(123);
            tTJSVariant* arguments[] = {&value};
            for (int i = 0; i < (callbacks_only ? 2000000 : iterations); ++i) {
                require(callbacks[index](&value, 1, arguments, nullptr) == 18 + index, "concurrent callback selected another context");
                if (callbacks_only) continue;
                char data = 0;
                ULONG read = 0;
                uint32_t result;
                auto table = *reinterpret_cast<uint32_t**>(&native[index]);
                require(xp_call(table[3], &result, 4, address(&native[index]), address(&data), 1, address(&read)) &&
                        result == S_OK && data == 'x' && read == 1, "concurrent native IStream Read");
                require(proxy->Read(&data, 1, &read) == S_OK && data == 'a' && read == 1, "concurrent guest IStream Read");
                LARGE_INTEGER offset; offset.QuadPart = UINT64_C(0x1234567887654321) + index;
                ULARGE_INTEGER position;
                require(proxy->Seek(offset, 0, &position) == S_OK && position.QuadPart == static_cast<uint64_t>(offset.QuadPart),
                        "concurrent guest IStream Seek");
                owner->AddRef(); owner->Release();
                require(xpk_to_host("IStream *", address(&stream)) == proxy &&
                        xpk_to_guest("IStream *", proxy) == address(&stream), "concurrent proxy identity");
                if (!(i % 32)) require(xp_call(export_address(signature), &result, 1, address(&value)) &&
                                      result == tvtInteger, "concurrent export query");
            }
        } catch (...) { errors[index] = std::current_exception(); }
    };
    std::thread first(run, 0), second(run, 1), writer;
    if (!callbacks_only) writer = std::thread([&] {
        try {
            xp_init(); ++ready;
            while (!start.load()) std::this_thread::yield();
            for (int i = 0; i < 1000; ++i) {
                NativeCom object;
                xpk_to_guest("IStream *", &object);
                uint32_t result;
                require(xp_call((*reinterpret_cast<uint32_t**>(&object))[2], &result, 1, address(&object)) && !result,
                        "concurrent native retirement");
                auto temporary = static_cast<IStream*>(xpk_to_host("IStream *", address(&transient)));
                require(temporary == xpk_to_host("IStream *", address(&transient)), "borrowed cache hit");
                temporary->Release();
                xpk_to_host("tTJSNativeClassMethodCallback", callback_code[i % callback_code.size()]);
                if (!(i % 8)) xpk_add_export(signature, reinterpret_cast<void*>(type));
            }
        } catch (...) { errors[2] = std::current_exception(); }
    });
    while (ready.load() != (callbacks_only ? 2 : 3)) std::this_thread::yield();
    start = true;
    first.join(); second.join(); if (writer.joinable()) writer.join();
    for (auto error : errors) if (error) std::rethrow_exception(error);
    owner->Release();
    require(media_refs == 1, "concurrent explicit AddRef/Release balance");
    proxy->Release();
    for (auto& object : native) for (IStream* item : {static_cast<IStream*>(&object), static_cast<IStream*>(&object.exposed)}) {
        if (callbacks_only && item == &object.exposed) continue;
        uint32_t result;
        require(xp_call((*reinterpret_cast<uint32_t**>(item))[2], &result, 1, address(item)) && !result, "native stress cleanup");
    }
    require(xpk_proxy_count() == baseline, "concurrent proxy retirement leaves no registrations");
    std::puts(callbacks_only ? "PASS concurrent distinct callbacks of the same type" :
        "PASS concurrent foreign/proxy Read/Seek, same-type callbacks, AddRef/Release, registry mutation and retirement");
}
class NativeDispatch : public tTJSDispatch {
public:
    bool failed = false;
    iTJSNativeInstance* instance = nullptr;
    virtual int Extra(int value) { return value + 1; }
    virtual int Extra(double value) { return static_cast<int>(value) + 2; }
    ~NativeDispatch() override = default;
    tjs_error TJS_INTF_METHOD CreateNew(tjs_uint32, const tjs_char*, tjs_uint32*, iTJSDispatch2** output,
                                      tjs_int, tTJSVariant**, iTJSDispatch2*) override {
        if (!failed && output) *output = expected_dispatch;
        return failed ? TJS_E_FAIL : TJS_S_OK;
    }
    tjs_error TJS_INTF_METHOD NativeInstanceSupport(tjs_uint32 flag, tjs_int32, iTJSNativeInstance** output) override {
        if (flag == TJS_NIS_REGISTER) require(*output == instance, "native instance registration enter");
        else if (!failed && output) *output = instance;
        return failed ? TJS_E_FAIL : TJS_S_OK;
    }
    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char*, tjs_uint32*, tTJSVariant*,
                                     tjs_int count, tTJSVariant** args, iTJSDispatch2*) override {
        if (count) require(count == 1 && args[0]->AsObjectNoAddRef() == expected_dispatch, "variant array enter");
        return failed ? TJS_E_FAIL : TJS_S_OK;
    }
};
class concrete : public tTJSDispatch, public iTVPStorageLister {
public:
    void TJS_INTF_METHOD Add(const ttstr&) override {}
};
class NativeCall : public XpkThiscallFixture {
public:
    iTVPStorageLister* received = nullptr;
    uint32_t Pointer(iTVPStorageLister* value) override { received = value; return 41; }
    uint32_t Empty() override { return 42; }
};
class NextNativeCall : public NativeCall {
public:
    uint32_t Pointer(iTVPStorageLister* value) override { received = value; return 51; }
    uint32_t Empty() override { return 52; }
};
class NativeStack : public XpkStackFixture {
public:
    uint32_t Value() override { return 62; }
};
void rejected_native(uint32_t target, uint32_t ecx, const std::initializer_list<uint32_t>& args, const char* message) {
    uint64_t result;
    require(!xp_call_ex(target, ecx, &result, args.size(), args.begin()), "unsafe foreign call must abort");
    bool caught = false;
    try { xpk_rethrow(); }
    catch (const std::runtime_error& error) { caught = !std::strcmp(error.what(), message); }
    require(caught, "foreign provenance failure message");
}
void native_provenance() {
    const char* unknown = "xpk: foreign call has no matching typed native provenance";
    const char* ambiguous = "xpk: ambiguous native call provenance";
    NativeCall call;
    concrete factory;
    auto lister = static_cast<iTVPStorageLister*>(&factory);
    xpk_to_guest("iTJSDispatch2 *", static_cast<iTJSDispatch2*>(&factory));
    xpk_to_guest("XpkThiscallFixture *", &call);
    auto table = *reinterpret_cast<uint32_t**>(&call);
    uint32_t argument = address(lister);
    uint64_t result;
    require(xp_call_ex(table[1], address(&call), &result, 1, &argument) && result == 41 && call.received == lister,
            "thiscall pointer-first argument may itself have native provenance");
    require(xp_call_ex(table[2], address(&call), &result, 0, nullptr) && result == 42, "zero-argument thiscall");
    uint8_t stale_code[] = {0x68,0x34,0x12,0xdc,0xfe,0xb9,0,0,0,0,0xb8,0,0,0,0,0xff,0xd0,0x83,0xc4,0x04,0xc3};
    auto receiver = address(&call), target = table[2];
    std::memcpy(stale_code + 6, &receiver, 4); std::memcpy(stale_code + 11, &target, 4);
    auto stale = static_cast<uint8_t*>(xp_alloc(sizeof stale_code));
    std::memcpy(stale, stale_code, sizeof stale_code); xp_code(stale, sizeof stale_code);
    uint32_t narrow;
    require(xp_call(address(stale), &narrow, 0) && narrow == 42, "zero-argument thiscall ignores unrelated high stack word");

    NativeStack stack;
    auto original = *reinterpret_cast<uint32_t**>(&stack);
    std::array<uint32_t, 5> alias_table;
    std::copy(original - 2, original + 3, alias_table.begin());
    alias_table[3] = target;
    *reinterpret_cast<uint32_t**>(&stack) = alias_table.data() + 2;
    xpk_to_guest("XpkStackFixture *", &stack);
    auto stack_receiver = address(&stack);
    for (int i = 0; i < 2; ++i) {
        require(xp_call_ex(target, 0xfedc5678, &result, 1, &stack_receiver) && result == 62, "shared target uses stack vtable adapter");
        require(xp_call_ex(target, receiver, &result, 0, nullptr) && result == 42, "shared target retains ECX vtable adapter");
    }
    rejected_native(target, receiver, {stack_receiver}, ambiguous);
    rejected_native(target, 0xfedc5678, {0xfedc1234}, unknown);
    NativeCall unexposed;
    require(xpk_to_host("XpkThiscallFixture *", address(&unexposed)) == &unexposed, "incoming native pointer retains identity");
    rejected_native(target, address(&unexposed), {0xfedc1234}, unknown);

    std::array<uint32_t, 6> duplicate_table;
    std::copy(table - 2, table + 4, duplicate_table.begin());
    duplicate_table[2] = target;
    *reinterpret_cast<uint32_t**>(&call) = duplicate_table.data() + 2;
    xpk_to_guest("XpkThiscallFixture *", &call);
    rejected_native(target, receiver, {}, ambiguous);
    *reinterpret_cast<uint32_t**>(&call) = table;
    xpk_to_guest("XpkThiscallFixture *", &call);
    *reinterpret_cast<uint32_t**>(&stack) = original;
    xpk_to_guest("XpkStackFixture *", &stack);

    guest_object guest(3);
    auto proxy = static_cast<XpkThiscallFixture*>(xpk_to_host("XpkThiscallFixture *", address(&guest)));
    require(xpk_to_guest("XpkThiscallFixture *", proxy) == address(&guest), "proxy unwrap precedes native registration");
    rejected_native((*reinterpret_cast<uint32_t**>(proxy))[2], address(proxy), {}, unknown);
    delete proxy;

    alignas(NextNativeCall) uint8_t storage[sizeof(NextNativeCall)];
    auto first = new (storage) NativeCall;
    xpk_to_guest("XpkThiscallFixture *", first);
    first->~NativeCall();
    auto next = new (storage) NextNativeCall;
    xpk_to_guest("XpkThiscallFixture *", next);
    auto next_table = *reinterpret_cast<uint32_t**>(next);
    require(xp_call_ex(next_table[2], address(next), &result, 0, nullptr) && result == 52, "typed re-exposure refreshes reused address and vtable");
    uint32_t flags = 0;
    require(xp_call_ex(next_table[0], address(next), &result, 1, &flags), "native nondeleting destructor");
    rejected_native(next_table[2], address(next), {0xfedc1234}, unknown);
    std::puts("PASS typed native provenance: pointer-first/zero-arg thiscall, stale/poison inputs, vtable/CC aliases, ambiguity, proxy unwrap and address reuse/destruction");
}
tTJSNativeClassMethodCallback nested_callback;
bool catch_nested, nested_caught;
void throw_engine(const tjs_char* message) { throw eTJSError(message); }
void nested_engine() {
    if (!catch_nested) { nested_callback(nullptr, 0, nullptr, nullptr); return; }
    try { nested_callback(nullptr, 0, nullptr, nullptr); }
    catch (const eTJSError& error) {
        require(error.GetMessage() == ttstr(u"original engine exception"), "inner engine exception message");
        nested_caught = true;
    }
}
uint32_t callback_export(uint32_t target, uint32_t argument = 0, bool has_argument = false) {
    uint8_t code[] = {0x68,0,0,0,0,0xb8,0,0,0,0,0xff,0xd0,0x31,0xc0,0xc3};
    std::memcpy(code + 1, &argument, 4); std::memcpy(code + 6, &target, 4);
    size_t offset = has_argument ? 0 : 5;
    auto bytes = static_cast<uint8_t*>(xp_alloc(sizeof code - offset));
    std::memcpy(bytes, code + offset, sizeof code - offset); xp_code(bytes, sizeof code - offset);
    return address(bytes);
}
void nested_exceptions() {
    xpk_add_export("void ::TVPThrowExceptionMessage(const tjs_char *)", reinterpret_cast<void*>(&throw_engine));
    xpk_add_export("void ::TVPProcessApplicationMessages()", reinterpret_cast<void*>(&nested_engine));
    auto entry = callback_export(export_address("void ::TVPThrowExceptionMessage(const tjs_char *)"), address(u"original engine exception"), true);
    nested_callback = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host("tTJSNativeClassMethodCallback", entry));
    auto outer = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host("tTJSNativeClassMethodCallback", callback_export(export_address("void ::TVPProcessApplicationMessages()"))));
    auto succeeds = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host("tTJSNativeClassMethodCallback", blob({0xb8,0x07,0,0,0,0xc3})));
    for (int depth = 1; depth <= 3; ++depth) {
        catch_nested = depth == 3;
        bool caught = false;
        try { (depth == 1 ? nested_callback : outer)(nullptr, 0, nullptr, nullptr); }
        catch (const eTJSError& error) { caught = error.GetMessage() == ttstr(u"original engine exception"); }
        require(caught && (depth != 3 || nested_caught), "outer engine exception type/message at nested boundary");
        require(succeeds(nullptr, 0, nullptr, nullptr) == 7, "successful call after native exception");
        xpk_rethrow();
    }
    std::puts("PASS original eTJSError type/message at depth 1/2, caught inner failure, and later successful calls");
}
void captured_error() { throw std::runtime_error("captured owner error"); }
int reject(uint32_t, uint32_t*, uint64_t*) { xp_fail("test abort"); return -1; }
}
ttstr TVPGetMessageByLocale(const std::string&) { return u"test error"; }
namespace TJS { void TVPConsoleLog(const tjs_char*) {} }

int main(int argc, char** argv) {
    try {
        xp_init(); xpk_init();
        if (argc == 2 && !std::strcmp(argv[1], "--callbacks-only")) { threaded_bridge(true); return 0; }
        threaded_bridge();
        nested_exceptions();
        guest_object dispatch(29);
        dispatch.slot(0) = xp_host("AddRef", ref_call, &dispatch, 0, XP_CDECL);
        dispatch.slot(1) = xp_host("Release", ref_call, nullptr, 0, XP_CDECL);
        dispatch.slot(18) = blob({0xb8,0x05,0x40,0x00,0x80,0xc3});
        auto object = static_cast<iTJSDispatch2*>(xpk_to_host("iTJSDispatch2 *", address(&dispatch)));
        require(object == xpk_to_host("iTJSDispatch2*", address(&dispatch)), "proxy identity");
        require(xpk_to_guest("iTJSDispatch2 *", object) == address(&dispatch), "reverse unwrap");
        iTJSDispatch2* unwritten = reinterpret_cast<iTJSDispatch2*>(1);
        require(TJS_FAILED(object->CreateNew(0,nullptr,nullptr,&unwritten,0,nullptr,nullptr)), "CreateNew must fail");
        require(unwritten == reinterpret_cast<iTJSDispatch2*>(1), "failed output was inspected");
        tTJSVariant_S variant{};
        variant.vt = tvtObject;
        variant.Object = {reinterpret_cast<iTJSDispatch2*>(address(&dispatch)), reinterpret_cast<iTJSDispatch2*>(address(&dispatch))};
        void* variants[] = {&variant, nullptr};
        xpk_variant_array(variants, 2, true);
        require(variant.Object.Object == object && variant.Object.ObjThis == object, "variant array conversion");
        xpk_closure(&variant.Object, false);
        require(address(variant.Object.Object) == address(&dispatch) && address(variant.Object.ObjThis) == address(&dispatch), "closure unwrap");
        xpk_closure(&variant.Object, true);
        xpk_variant(&variant, false);
        require(address(variant.Object.Object) == address(&dispatch), "variant unwrap");
        variant.vt = tvtVoid;
        variant.Object = {reinterpret_cast<iTJSDispatch2*>(1), reinterpret_cast<iTJSDispatch2*>(1)};
        xpk_variant(&variant, true);
        xpk_variant(nullptr, true); xpk_closure(nullptr, false); xpk_variant_array(nullptr, 0, false);
        object->Release();
        std::puts("PASS identity/reverse/null and failed CreateNew preserves unwritten output");
        std::puts("PASS variant/closure/array round trips and empty helpers");

        guest_object media(9);
        media.slot(0) = xp_host("media.AddRef", ref_call, &media, 0, XP_CDECL);
        media.slot(1) = xp_host("media.Release", ref_call, nullptr, 0, XP_CDECL);
        auto baseline = xpk_proxy_count();
        auto storage = static_cast<iTVPStorageMedia*>(xpk_to_host("iTVPStorageMedia *", address(&media)));
        storage->AddRef(); require(media.refs == 2, "host registration reference");
        storage->Release();
        require(media.refs == 1 && xpk_proxy_count() == baseline, "unregister must drop borrowed proxy");
        require(!xpk_to_host("iTVPStorageMedia *", 0) && !xpk_to_guest("iTVPStorageMedia *", nullptr), "null");
        std::puts("PASS storage register/unregister drops proxy without adopting plugin reference");

        guest_object counted(14);
        counted.slot(1) = xp_host("counted.AddRef", ref_call, &counted, 1, XP_STDCALL);
        auto zero_release = blob({0x31,0xc0,0xc2,4,0});
        counted.slot(2) = zero_release;
        auto counted_proxy = static_cast<IStream*>(xpk_to_host("IStream *", address(&counted)));
        require(counted_proxy->AddRef() == 2 && counted_proxy->AddRef() == 3, "forwarded count-returning AddRefs");
        require(counted_proxy->Release() == 0 && xpk_proxy_count() == baseline,
                "guest count zero retires proxy despite forwarded AddRefs");
        counted_proxy = static_cast<IStream*>(xpk_to_host("IStream *", address(&counted)));
        require(xpk_proxy_count() == baseline + 1 &&
                counted_proxy == xpk_to_host("IStream *", address(&counted)) &&
                xpk_to_guest("IStream *", counted_proxy) == address(&counted), "retired proxy identity is recreated");
        counted.slot(2) = blob({0xb8,1,0,0,0,0xc2,4,0});
        require(counted_proxy->Release() == 1 && xpk_proxy_count() == baseline + 1,
                "nonzero guest count preserves borrowed proxy");
        counted.slot(2) = zero_release;
        require(counted_proxy->Release() == 0 && xpk_proxy_count() == baseline, "recreated proxy retires at guest count zero");
        std::puts("PASS count-returning Release zero overrides forwarded AddRefs; identity recreation and nonzero Release");

        guest_object event(1);
        require(!xp_is_guest_code(event.table), "non-code guest vtable");
        event.slot(0) = blob({0x8b,0x4c,0x24,0x04,0x8b,0x44,0x24,0x08,0x89,0x41,0x08,
                             0x8b,0x44,0x24,0x0c,0x89,0x41,0x0c,0xc3});
        auto callback = static_cast<tTVPContinuousEventCallbackIntf*>(xpk_to_host("tTVPContinuousEventCallbackIntf *", address(&event)));
        callback->OnContinuousCallback(UINT64_C(0x123456789abcdef0));
        require(event.low == 0x9abcdef0 && event.high == 0x12345678, "continuous callback arguments");
        std::puts("PASS export-reachable continuous event interface host invocation with uint64 argument");

        guest_object provider_object(4), divisible_object(7), give_update_object(4);
        transition_result transition{address(&divisible_object), tutDivisibleFade};
        provider_object.slot(1) = xp_host("provider.Release", ref_call, nullptr, 0, XP_CDECL);
        provider_object.slot(3) = xp_host("StartTransition", start_transition, &transition, 0, XP_CDECL);
        divisible_object.slot(1) = give_update_object.slot(1) = xp_host("handler.Release", ref_call, nullptr, 0, XP_CDECL);
        divisible_object.slot(3) = blob({0x8b,0x4c,0x24,0x04,0x8b,0x44,0x24,0x08,0x89,0x41,0x08,
                                       0x8b,0x44,0x24,0x0c,0x89,0x41,0x0c,0x31,0xc0,0xc3});
        divisible_object.slot(4) = blob({0xb8,17,0,0,0,0xc3});
        divisible_object.slot(5) = xp_host("divisible.Process", divisible_process, nullptr, 0, XP_CDECL);
        give_update_object.slot(3) = xp_host("give-update.Process", give_update_process, nullptr, 0, XP_CDECL);
        auto provider = static_cast<iTVPTransHandlerProvider*>(xpk_to_host("iTVPTransHandlerProvider *", address(&provider_object)));
        auto transition_baseline = xpk_proxy_count();
        tTVPTransType trans_type;
        tTVPTransUpdateType update_type;
        iTVPBaseTransHandler* handler = nullptr;
        auto start = [&](tTVPTransUpdateType* update, iTVPBaseTransHandler** output) {
            return provider->StartTransition(nullptr,nullptr,ltOpaque,16,16,16,16,&trans_type,update,output);
        };
        for (auto update : {tutDivisibleFade, tutDivisible, tutGiveUpdate}) {
            transition.update = update;
            transition.handler = update == tutGiveUpdate ? address(&give_update_object) : address(&divisible_object);
            divisible_object.refs = give_update_object.refs = 1;
            require(start(&update_type, &handler) == TJS_S_OK && update_type == update && trans_type == ttSimple, "transition outputs");
            require(xpk_to_guest("iTVPBaseTransHandler *", handler) == transition.handler, "handler reverse unwrap");
            require(handler->SetOption(nullptr) == TJS_S_OK, "inherited handler slot");
            if (update != tutGiveUpdate) {
                require(dynamic_cast<iTVPDivisibleTransHandler*>(handler), "divisible handler dynamic type");
                auto derived = static_cast<iTVPDivisibleTransHandler*>(handler);
                require(derived == xpk_to_host("iTVPDivisibleTransHandler *", transition.handler), "divisible identity");
                require(derived->StartProcess(UINT64_C(0x123456789abcdef0)) == TJS_S_OK &&
                        divisible_object.low == 0x9abcdef0 && divisible_object.high == 0x12345678, "StartProcess tick");
                require(derived->EndProcess() == 17, "EndProcess slot");
                tTVPDivisibleData data{}; data.Left = 7; data.Width = 16;
                require(derived->Process(&data) == TJS_S_OK && data.DestLeft == 23, "divisible Process slot");
                iTVPScanLineProvider* dest = nullptr;
                require(derived->MakeFinalImage(&dest,nullptr,nullptr) == TJS_S_OK && !dest, "MakeFinalImage slot");
            } else {
                require(dynamic_cast<iTVPGiveUpdateTransHandler*>(handler), "give-update handler dynamic type");
                auto derived = static_cast<iTVPGiveUpdateTransHandler*>(handler);
                require(derived == xpk_to_host("iTVPGiveUpdateTransHandler *", transition.handler), "give-update identity");
                require(derived->Process(UINT64_C(0xfedcba9876543210),nullptr,nullptr,nullptr,nullptr) == 29 &&
                        give_update_object.low == 0x76543210 && give_update_object.high == 0xfedcba98, "give-update Process slot");
            }
            handler->Release();
            require(xpk_proxy_count() == transition_baseline, "derived handler retirement");
        }
        transition.handler = 0;
        require(start(nullptr, &handler) == TJS_S_OK && !handler, "null handler output");
        require(start(&update_type, nullptr) == TJS_S_OK, "null output storage");
        transition.status = TJS_E_FAIL;
        handler = reinterpret_cast<iTVPBaseTransHandler*>(1);
        require(TJS_FAILED(start(reinterpret_cast<tTVPTransUpdateType*>(1), &handler)) &&
                handler == reinterpret_cast<iTVPBaseTransHandler*>(1), "failed transition preserves unwritten outputs");
        transition.status = TJS_S_OK; transition.handler = address(&divisible_object);
        divisible_object.slot(1) = xp_host("rejected.Release", rejected_release, &handler, 0, XP_CDECL);
        divisible_object.refs = 1;
        transition.update = static_cast<tTVPTransUpdateType>(99);
        bool invalid_update = false;
        try { start(&update_type, &handler); }
        catch (const std::runtime_error& error) { invalid_update = std::strstr(error.what(), "unknown transition update type"); }
        require(invalid_update && !handler && divisible_object.refs == 0 &&
                xpk_proxy_count() == transition_baseline, "invalid update must release and clear handler");
        divisible_object.refs = 1;
        bool missing_update = false;
        try { start(nullptr, &handler); }
        catch (const std::runtime_error& error) { missing_update = std::strstr(error.what(), "missing transition update type"); }
        require(missing_update && !handler && divisible_object.refs == 0 &&
                xpk_proxy_count() == transition_baseline, "missing update must release and clear handler");
        native_transition native_handler;
        transition.handler = address(&native_handler);
        invalid_update = false;
        try { start(&update_type, &handler); }
        catch (const std::runtime_error& error) { invalid_update = std::strstr(error.what(), "unknown transition update type"); }
        require(invalid_update && !handler && native_handler.refs == 0, "rejected native handler Release");
        provider->Release();
        std::puts("PASS transition update-type selection, derived slots/uint64, identity/reverse and Release");
        std::puts("PASS transition null/failed outputs and invalid/missing update types");
        std::puts("PASS rejected transition clears output before guest Release and releases native handlers");

        guest_object stream(6);
        stream.slot(0) = blob({0x8b,0x44,0x24,0x08,0x8b,0x54,0x24,0x0c,0xc3});
        stream.slot(5) = blob({0x8b,0x44,0x24,0x04,0x89,0x41,0x08,0xc2,0x04,0});
        auto binary = static_cast<tTJSBinaryStream*>(xpk_to_host("tTJSBinaryStream *", address(&stream)));
        require(binary->Seek(INT64_C(0x123456789abcdef),0) == UINT64_C(0x123456789abcdef), "EDX:EAX");
        delete binary; xpk_rethrow(); require(stream.low == 1, "ECX deleting destructor flags");
        std::puts("PASS stream EDX:EAX return and MSVC ECX scalar-deleting destructor");

        auto function = blob({0xb8,0x07,0,0,0,0xc3});
        auto trampoline = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host("tTJSNativeClassMethodCallback", function));
        require(trampoline(nullptr,0,nullptr,nullptr) == 7, "callback invocation");
        require(xpk_to_guest("tTJSNativeClassMethodCallback", reinterpret_cast<void*>(trampoline)) == function, "callback reverse");
        require(xpk_to_host("tTJSNativeClassMethodCallback", function) == reinterpret_cast<void*>(trampoline), "callback reuse");
        require(!xpk_to_host("tTJSNativeClassMethodCallback", 0), "null callback");
        auto failed_function = blob({0xb8,0x05,0x40,0,0x80,0xc3});
        auto failed_callback = reinterpret_cast<tTJSNativeClassMethodCallback>(xpk_to_host("tTJSNativeClassMethodCallback", failed_function));
        tTJSVariant_S callback_output{};
        callback_output.vt = tvtObject;
        callback_output.Object = {reinterpret_cast<iTJSDispatch2*>(1), reinterpret_cast<iTJSDispatch2*>(1)};
        require(TJS_FAILED(failed_callback(reinterpret_cast<tTJSVariant*>(&callback_output),0,nullptr,nullptr)) &&
                callback_output.Object.Object == reinterpret_cast<iTJSDispatch2*>(1), "failed callback output");
        constexpr uint32_t callback_count = 10000;
        auto callback_code = static_cast<uint8_t*>(xp_alloc(callback_count * 6));
        for (uint32_t i = 0; i < callback_count; ++i) {
            callback_code[i * 6] = 0xb8;
            std::memcpy(callback_code + i * 6 + 1, &i, 4);
            callback_code[i * 6 + 5] = 0xc3;
        }
        xp_code(callback_code, callback_count * 6);
        std::vector<tTJSNativeClassMethodCallback> callbacks;
        for (uint32_t i = 0; i < callback_count; ++i) {
            auto guest = address(callback_code + i * 6);
            auto host = xpk_to_host("tTJSNativeClassMethodCallback", guest);
            callbacks.push_back(reinterpret_cast<tTJSNativeClassMethodCallback>(host));
            require(xpk_to_host("tTJSNativeClassMethodCallback", guest) == host, "callback identity");
            require(xpk_to_guest("tTJSNativeClassMethodCallback", host) == guest, "callback reverse map");
        }
        for (uint32_t i = callback_count; i-- > 0;)
            require(callbacks[i](nullptr,0,nullptr,nullptr) == static_cast<tjs_error>(i), "runtime callback invocation");
        auto property = xpk_to_host("tTJSNativeClassPropertyGetCallback", address(callback_code));
        require(property != reinterpret_cast<void*>(callbacks[0]), "callback type identity");
        require(reinterpret_cast<tTJSNativeClassPropertyGetCallback>(property)(nullptr,nullptr) == 0 &&
                xpk_to_guest("tTJSNativeClassPropertyGetCallback", property) == address(callback_code), "property callback invocation/reverse");
        std::puts("PASS 10000 distinct runtime callbacks, invocation, identity and reverse maps");
        bool unsupported = false;
        try { xpk_to_host("tTVPGraphicLoadingHandlerForPlugin", function); }
        catch (const std::runtime_error&) { unsupported = true; }
        require(unsupported, "callback absent from SDK must fail loudly");
        auto bool_code = blob({0xb8,0,0,0x34,0x12,0xba,0x78,0x56,0x34,0x12,0xc3});
        auto catch_callback = reinterpret_cast<tTVPCatchBlockFunction>(xpk_to_host("tTVPCatchBlockFunction", bool_code));
        tTVPExceptionDesc description{};
        require(!catch_callback(nullptr, description), "MSVC bool result uses AL, not stale EDX/EAX bits");
        auto filter_code = blob({0x8b,0x44,0x24,0x04,0xc7,0,0x11,0,0,0,0xc2,4,0});
        auto filter = reinterpret_cast<tTVPXP3ArchiveExtractionFilter>(xpk_to_host("tTVPXP3ArchiveExtractionFilter", filter_code));
        uint32_t marker = 0;
        filter(reinterpret_cast<tTVPXP3ExtractionFilterInfo*>(&marker), nullptr);
        require(marker == 17, "SDK stdcall filter with engine-only trailing context");
        std::puts("PASS typed callback trampoline identity/reverse and invocation");
        std::puts("PASS MSVC AL bool return and SDK stdcall XP3 callback with engine context omitted");
        std::puts("PASS failed callback output, null callback and unsupported SDK callback");

        alignas(tTJSVariant) uint8_t destination[sizeof(tTJSVariant)];
        auto poison = reinterpret_cast<tTJSVariant_S*>(destination);
        poison->vt = tvtObject;
        poison->Object = {reinterpret_cast<iTJSDispatch2*>(1), reinterpret_cast<iTJSDispatch2*>(1)};
        xpk_add_export("tTJSVariant::tTJSVariant()", reinterpret_cast<void*>(&construct_variant));
        uint32_t arg = address(destination);
        uint32_t result;
        require(xp_call(export_address("tTJSVariant::tTJSVariant()"), &result, 1, arg), "constructor call");
        require(reinterpret_cast<tTJSVariant*>(destination)->Type() == tvtVoid, "constructor destination");
        reinterpret_cast<tTJSVariant*>(destination)->~tTJSVariant();
        concrete factory;
        require(xpk_to_guest("iTJSDispatch2 *", static_cast<iTJSDispatch2*>(&factory)) == address(&factory), "concrete factory identity");
        auto lister = static_cast<iTVPStorageLister*>(&factory);
        ttstr filename(u"entry");
        require(xp_call(**reinterpret_cast<uint32_t**>(lister), &result, 2, address(lister), address(&filename)), "concrete interface subobject call");
        std::puts("PASS generated marshaller ignores poisoned constructor storage and discovers concrete interface subobjects");
        native_provenance();

        NativeCom native_com;
        require(xpk_to_guest("IStream *", &native_com) == address(&native_com), "native COM typed exposure");
        char byte = 0; ULONG read_count = 99;
        auto read_target = (*reinterpret_cast<uint32_t**>(&native_com))[3];
        require(xp_call(read_target, &result, 4, address(&native_com), address(&byte), 1, address(&read_count)) && result == S_OK && byte == 'x' && read_count == 1, "native COM stdcall");
        require(xp_call(read_target, &result, 4, address(&native_com), 0, 0, address(&read_count)) && read_count == 0, "native COM empty Read and cached target");
        std::puts("PASS guest calls native IStream stdcall, empty Read and cached dispatch");

        guest_object com(14);
        com.slot(12) = xp_host("Stat", guest_stat, nullptr, 3, XP_STDCALL);
        auto com_proxy = static_cast<IStream*>(xpk_to_host("IStream *", address(&com)));
        struct { uint32_t before[2]; STATSTG value; uint32_t after[2]; } guarded;
        std::memset(&guarded, 0xcd, sizeof guarded);
        require(com_proxy->Stat(&guarded.value, 0) == S_OK, "guest Stat success");
        require(guarded.before[0] == 0xcdcdcdcd && guarded.after[0] == 0xcdcdcdcd && guarded.after[1] == 0xcdcdcdcd, "guest Stat bounds");
        require(address(guarded.value.pwcsName) == 0x1000 && guarded.value.type == 0x1001 &&
                guarded.value.cbSize.QuadPart == UINT64_C(0x100300001002) &&
                guarded.value.grfStateBits == 0x1010 && guarded.value.reserved == 0x1011, "guest Stat fields and shifted tail");
        uint32_t native_fields[14]; std::memcpy(native_fields, &guarded.value, sizeof native_fields);
        for (uint32_t i = 0; i < 12; ++i) require(native_fields[i] == 0x1000 + i, "guest Stat common fields");
        auto saved_stat = guarded.value;
        require(com_proxy->Stat(&guarded.value, 1) == E_FAIL && !std::memcmp(&saved_stat, &guarded.value, sizeof saved_stat), "failed guest Stat output unchanged");
        require(com_proxy->Stat(nullptr, 0) == E_INVALIDARG, "null guest Stat output");
        uint32_t windows_stat[19]; std::fill(std::begin(windows_stat), std::end(windows_stat), 0xcdcdcdcd);
        auto stat_target = (*reinterpret_cast<uint32_t**>(&native_com))[12];
        require(xp_call(stat_target, &result, 3, address(&native_com), address(windows_stat), 0) && result == S_OK, "native Stat success");
        require(windows_stat[2] == 0x9abcdef0 && windows_stat[3] == 0x12345678 && windows_stat[16] == 0x87654321 && windows_stat[18] == 0xcdcdcdcd, "native Stat Windows fields and bounds");
        for (size_t i = 12; i < 16; ++i) require(!windows_stat[i], "native Stat absent CLSID is zero");
        std::fill(std::begin(windows_stat), std::end(windows_stat), 0xcdcdcdcd);
        require(xp_call(stat_target, &result, 3, address(&native_com), address(windows_stat), 1) && static_cast<HRESULT>(result) == E_FAIL, "native Stat failure");
        for (auto word : windows_stat) require(word == 0xcdcdcdcd, "failed native Stat output unchanged");
        require(xp_call(stat_target, &result, 3, address(&native_com), 0, 0) && static_cast<HRESULT>(result) == E_INVALIDARG, "null native Stat output");
        std::puts("PASS IStream Stat Windows/native layouts, all fields, canaries, null and failed outputs in both directions");
        require(xp_call((*reinterpret_cast<uint32_t**>(&native_com))[2], &result, 1, address(&native_com)) && !result, "terminal native Release");
        rejected_native(read_target, 0xfedc5678, {address(&native_com), 0, 0, 0}, "xpk: foreign call has no matching typed native provenance");
        xpk_to_guest("IStream *", &native_com);
        require(xp_call(read_target, &result, 4, address(&native_com), 0, 0, address(&read_count)) && read_count == 0, "typed re-exposure after terminal Release");
        std::puts("PASS terminal native Release retires provenance before address re-exposure");

        dispatch.refs = 100;
        expected_dispatch = static_cast<iTJSDispatch2*>(xpk_to_host("iTJSDispatch2 *", address(&dispatch)));
        require(xpk_to_guest("iTJSDispatch2 *", &dispatch) == address(&dispatch), "already guest-layout object is not registered as native");
        tTJSVariant_S shared{};
        shared.vt = tvtObject;
        shared.Object = {reinterpret_cast<iTJSDispatch2*>(address(&dispatch)), reinterpret_cast<iTJSDispatch2*>(address(&dispatch))};
        const char* inspect_name = "void tTJSVariant::ChangeClosureObjThis(iTJSDispatch2 *)";
        xpk_add_export(inspect_name, reinterpret_cast<void*>(&inspect_variant));
        auto inspect = export_address(inspect_name);
        require(xp_call(inspect, &result, 2, address(&shared), address(&dispatch)), "variant export");
        require(address(shared.Object.Object) == address(&dispatch), "variant leave");
        throw_variant = true;
        require(!xp_call(inspect, &result, 2, address(&shared), address(&dispatch)), "exception aborts export");
        require(address(shared.Object.Object) == address(&dispatch), "exception restores borrowed variant");
        bool caught = false;
        try { xpk_rethrow(); } catch (const std::runtime_error& error) { caught = !std::strcmp(error.what(), "native variant exception"); }
        require(caught, "native exception parked"); throw_variant = false;
        const char* class_name = "tTJSVariant tTJSVariant::operator ||(const tTJSVariant &) const";
        xpk_add_export(class_name, reinterpret_cast<void*>(&class_result));
        alignas(tTJSVariant) uint8_t class_output[sizeof(tTJSVariant)];
        require(xp_call(export_address(class_name), &result, 3, address(class_output), address(&shared), address(&shared)), "hidden class result");
        require(result == address(class_output) && address(reinterpret_cast<tTJSVariant_S*>(class_output)->Object.Object) == address(&dispatch), "hidden result EAX and conversion");
        xpk_variant(class_output, true); reinterpret_cast<tTJSVariant*>(class_output)->~tTJSVariant();
        const char* closure_name = "tTJSVariant & tTJSVariant::operator =(tTJSVariantClosure)";
        xpk_add_export(closure_name, reinterpret_cast<void*>(&closure_argument));
        require(xp_call(export_address(closure_name), &result, 3, address(&shared), address(&dispatch), address(&dispatch)) && result == address(&shared), "by-value closure and reference return");
        xpk_add_export("tTVReal tTJSVariant::AsReal() const", reinterpret_cast<void*>(&real_result));
        auto real = export_address("tTVReal tTJSVariant::AsReal() const");
        double floating = 0;
        uint8_t real_code[] = {0x6a,0,0xb8,0,0,0,0,0xff,0xd0,0xdd,0x1d,0,0,0,0,0xc3};
        auto floating_address = address(&floating);
        std::memcpy(real_code + 3, &real, 4); std::memcpy(real_code + 11, &floating_address, 4);
        auto real_entry = static_cast<uint8_t*>(xp_alloc(sizeof real_code));
        std::memcpy(real_entry, real_code, sizeof real_code); xp_code(real_entry, sizeof real_code);
        require(xp_call(address(real_entry), &result, 0) && floating == 1.25, "x87 real result");
        auto exporter = xpk_exporter();
        require(xp_call((*reinterpret_cast<uint32_t**>(exporter))[1], &result, 4, exporter, 0, 0, 0) && result == 1, "empty export query");
        const char* absent = "absent"; uint32_t absent_output = 1;
        require(xp_call((*reinterpret_cast<uint32_t**>(exporter))[1], &result, 4, exporter, address(&absent), address(&absent_output), 1) && !result && !absent_output, "missing export query");
        bool invalid_export = false;
        try { xpk_add_export("absent", reinterpret_cast<void*>(&real_result)); } catch (const std::invalid_argument&) { invalid_export = true; }
        require(invalid_export, "unknown export registration");
        std::puts("PASS typed exports: variants/references, hidden class/EAX, by-value closure, x87 real, exception restore and empty/missing queries");

        const char* graphics_name = "void ::TVPRegisterGraphicLoadingHandler(const ttstr &,tTVPGraphicLoadingHandlerForPlugin,tTVPGraphicHeaderLoadingHandlerForPlugin,tTVPGraphicSaveHandlerForPlugin,tTVPGraphicAcceptSaveHandler,void *)";
        xpk_add_export(graphics_name, reinterpret_cast<void*>(&register_graphics));
        auto graphics = export_address(graphics_name);
        ttstr extension(TJS_W("test"));
        require(xp_call(graphics, &result, 6, address(&extension), 0, 0, 0, 0, 0) && graphic_registrations == 1, "null missing-SDK callbacks pass unchanged");
        auto native_callback = +[](void*, const ttstr&, iTJSDispatch2**) -> bool { return true; };
        require(xp_call(graphics, &result, 6, address(&extension), 0, 0, 0, reinterpret_cast<uint32_t>(native_callback), 0) && graphic_registrations == 2, "native callback requires no guest wrapper");
        for (unsigned argument = 1; argument <= 4; ++argument) {
            uint32_t arguments[] = {address(&extension), 0, 0, 0, 0, 0};
            arguments[argument] = function;
            uint64_t callback_result;
            require(!xp_call_ex(graphics, 0, &callback_result, 6, arguments), "typed crossing rejects SDK-absent guest callback");
            bool rejected = false;
            try { xpk_rethrow(); }
            catch (const std::runtime_error& error) { rejected = !std::strcmp(error.what(), "xpk: callback declaration absent from SDK"); }
            require(rejected && graphic_registrations == 2, "SDK-absent callback rejected before native function");
        }
        require(xp_call(graphics, &result, 6, address(&extension), 0, 0, 0, 0, 0) && graphic_registrations == 3, "callback rejection recovery");
        std::puts("PASS typed export rejects all SDK-absent graphics callbacks, permits null/native callbacks and recovers");

        NativeDispatch native_dispatch;
        xpk_to_guest("iTJSDispatch2 *", &native_dispatch);
        auto native_table = *reinterpret_cast<uint32_t**>(&native_dispatch);
        auto out_dispatch = reinterpret_cast<iTJSDispatch2*>(1);
        native_dispatch.failed = true;
        require(xp_call(native_table[18], &result, 8, address(&native_dispatch), 0, 0, 0, address(&out_dispatch), 0, 0, 0) && TJS_FAILED(static_cast<tjs_error>(result)) && out_dispatch == reinterpret_cast<iTJSDispatch2*>(1), "failed native interface output not read");
        native_dispatch.failed = false;
        require(xp_call(native_table[18], &result, 8, address(&native_dispatch), 0, 0, 0, address(&out_dispatch), 0, 0, 0) && address(out_dispatch) == address(&dispatch), "native interface output unwrap");
        auto input_variant = reinterpret_cast<tTJSVariant*>(&shared);
        tTJSVariant* input_array[] = {input_variant};
        for (bool failure : {false, true}) {
            native_dispatch.failed = failure;
            require(xp_call(native_table[2], &result, 8, address(&native_dispatch), 0, 0, 0, 0, 1, address(input_array), 0) && TJS_FAILED(static_cast<tjs_error>(result)) == failure && address(shared.Object.Object) == address(&dispatch), "variant array restore on success/failure");
        }
        require(xp_call(native_table[2], &result, 8, address(&native_dispatch), 0, 0, 0, 0, 0, 0, 0), "empty variant array");
        guest_object guest_instance(3);
        native_dispatch.instance = static_cast<iTJSNativeInstance*>(xpk_to_host("iTJSNativeInstance *", address(&guest_instance)));
        auto instance_pointer = reinterpret_cast<iTJSNativeInstance*>(address(&guest_instance));
        require(xp_call(native_table[25], &result, 4, address(&native_dispatch), TJS_NIS_REGISTER, 0, address(&instance_pointer)) && TJS_FAILED(static_cast<tjs_error>(result)) && address(instance_pointer) == address(&guest_instance), "failed registration restores instance");
        instance_pointer = reinterpret_cast<iTJSNativeInstance*>(1);
        require(xp_call(native_table[25], &result, 4, address(&native_dispatch), TJS_NIS_GETINSTANCE, 0, address(&instance_pointer)) && instance_pointer == reinterpret_cast<iTJSNativeInstance*>(1), "failed instance output untouched");
        native_dispatch.failed = false;
        require(xp_call(native_table[25], &result, 4, address(&native_dispatch), TJS_NIS_GETINSTANCE, 0, address(&instance_pointer)) && address(instance_pointer) == address(&guest_instance), "successful instance output unwrap");
        std::puts("PASS native virtuals with destructor/overloads/extra slots, interface outputs, counted/empty variants and native-instance register/get success/failure");

        event.slot(0) = 0x1234;
        xp_foreign(reject); xpk_set_rethrow_hook(captured_error);
        try { callback->OnContinuousCallback(0); throw std::runtime_error("missing abort"); }
        catch (const std::runtime_error& error) { require(!std::strcmp(error.what(),"captured owner error"), "captured exception hook"); }
        xpk_set_rethrow_hook(nullptr); xp_foreign(reject);
        try { callback->OnContinuousCallback(0); throw std::runtime_error("missing abort"); }
        catch (const std::runtime_error& error) { require(!std::strcmp(error.what(),"xpk: test abort"), "generic abort error"); }
        guest_object broken_stream(6);
        broken_stream.slot(5) = 0x1234;
        auto broken = static_cast<tTJSBinaryStream*>(xpk_to_host("tTJSBinaryStream *", address(&broken_stream)));
        auto before_delete = xpk_proxy_count();
        delete broken;
        require(xpk_proxy_count() + 1 == before_delete, "failed destructor detaches proxy");
        bool deferred = false;
        try { xpk_rethrow(); }
        catch (const std::runtime_error& error) { deferred = !std::strcmp(error.what(), "xpk: test abort"); }
        require(deferred, "noexcept destructor captures failure");
        xpk_rethrow();
        std::puts("PASS owner abort propagation and captured-exception rethrow hook");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
