#include "xpk_marshaller.h"
#include "tjsObject.h"

namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
uint32_t address(const void* value) { return reinterpret_cast<uint32_t>(value); }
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
class concrete : public tTJSDispatch, public iTVPStorageLister {
public:
    void TJS_INTF_METHOD Add(const ttstr&) override {}
};
void captured_error() { throw std::runtime_error("captured owner error"); }
int reject(uint32_t, uint32_t*, uint64_t*) { xp_fail("test abort"); return -1; }
}
ttstr TVPGetMessageByLocale(const std::string&) { return u"test error"; }
namespace TJS { void TVPConsoleLog(const tjs_char*) {} }

int main() {
    try {
        xp_init(); xpk_init();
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
        guest_call(address(reinterpret_cast<void*>(&construct_variant)), &arg, std::make_index_sequence<1>{});
        require(reinterpret_cast<tTJSVariant*>(destination)->Type() == tvtVoid, "constructor destination");
        reinterpret_cast<tTJSVariant*>(destination)->~tTJSVariant();
        concrete factory;
        require(to_pointer(&factory) == address(&factory), "concrete factory result");
        require(native_objects.count(address(static_cast<iTJSDispatch2*>(&factory))) &&
                native_objects.count(address(static_cast<iTVPStorageLister*>(&factory))), "concrete interface bases");
        std::puts("PASS test marshaller ignores poisoned constructor storage and registers concrete factory interface bases");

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
