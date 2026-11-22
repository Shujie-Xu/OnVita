// Loads a game's own x86 plugin DLL and joins it to the native engine.
//
// Both sides share data in place: on 32-bit ARM the engine's tTJSVariant, tTJSString and friends have
// the layout the Windows plugin SDK expects. Only calls are converted:
//   guest -> engine function   the plugin asks for functions by signature; the signature says how to
//                              move the guest's stack arguments into a native call
//   guest -> engine object     the guest jumps to a native method address taken from the object's
//                              vtable; the object's type says how many arguments that method takes
//   engine -> guest object     the object is wrapped in a native one when it is handed to the engine
#include "tjsCommHead.h"
#include "MsgIntf.h"
#include "PluginImpl.h"
#include "StorageImpl.h"
#include "combase.h"
#include "StorageIntf.h"
#include "SysInitImpl.h"
#include "WaveImpl.h"
#include "WindowImpl.h"
#include "xp.h"

#include <cxxabi.h>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <utility>
#include <vector>

#include "FuncStubs.h"
#include "krkrvita/plugin_exports.hpp"
#include "krkrvita/psd_stream_adapter.hpp"

namespace {

// ---- the engine's plugin interface: every function a plugin may ask for, by signature ------------------
std::map<std::string, void*>& exports() {
    static std::map<std::string, void*> all;
    static bool filled;
    if (!std::exchange(filled, true)) TVPExportFunctions();
    return all;
}

[[noreturn]] void windows_only(const char* function) {
    TVPThrowExceptionMessage(TJS_W("x86 plugin: %1 exists only on Windows"), ttstr(function));
}

}  // namespace

void TVPAddExportFunction(const char* name, void* function) { exports()[name] = function; }
void TVPAddExportFunction(const tjs_char* name, void* function) { exports()[ttstr(name).AsStdString()] = function; }
void TVPThrowPluginUnboundFunctionError(const char* name) {
    TVPThrowExceptionMessage(TVPPluginUnboundFunctionError, name);
}
void TVPThrowPluginUnboundFunctionError(const tjs_char* name) {
    TVPThrowExceptionMessage(TVPPluginUnboundFunctionError, name);
}

#define WINDOWS_ONLY(result, name, parameters) result name parameters { windows_only(#name); }
WINDOWS_ONLY(iTJSTextReadStream*, TVPCreateTextStreamForReadByEncoding, (const ttstr&, const ttstr&, const ttstr&))
WINDOWS_ONLY(bool, TVPGetFileVersionOf, (const wchar_t*, tjs_int&, tjs_int&, tjs_int&, tjs_int&))
WINDOWS_ONLY(void, TVPBeginThreadTask, (tjs_int))
WINDOWS_ONLY(void, TVPExecThreadTask, (TVP_THREAD_TASK_FUNC, TVP_THREAD_PARAM))
WINDOWS_ONLY(void, TVPEndThreadTask, ())
WINDOWS_ONLY(HWND, TVPGetApplicationWindowHandle, ())
WINDOWS_ONLY(void, TVPRegisterAcceleratorKey, (HWND, char, short, short))
WINDOWS_ONLY(void, TVPUnregisterAcceleratorKey, (HWND, short))
WINDOWS_ONLY(void, TVPDeleteAcceleratorKeyTable, (HWND))
WINDOWS_ONLY(void, TVPEnsureDirect3DObject, ())
WINDOWS_ONLY(IDirect3D9*, TVPGetDirect3DObjectNoAddRef, ())
WINDOWS_ONLY(iTVPScanLineProvider*, TVPSLPLoadImage, (const ttstr&, tjs_int, tjs_uint32, tjs_uint, tjs_uint))
WINDOWS_ONLY(void, TVPRegisterDSVideoCodec,
             (const ttstr&, void*, tTVPCreateDSFilter, tTVPCreateDSFilter, tTVPCreateDSFilter, void*))
WINDOWS_ONLY(void, TVPUnregisterDSVideoCodec,
             (const ttstr&, void*, tTVPCreateDSFilter, tTVPCreateDSFilter, tTVPCreateDSFilter, void*))
WINDOWS_ONLY(IDirectSound*, TVPGetDirectSound, ())
#undef WINDOWS_ONLY

tTJSBinaryStream* TVPCreateBinaryStreamAdapter(IStream* stream) {
    if (stream && xp_is_guest_code(**reinterpret_cast<uintptr_t**>(stream)))
        TVPThrowExceptionMessage(TJS_W("x86 plugin: a stream implemented by the plugin cannot be read yet"));
    return krkrvita_psd_create_binary_stream(stream);
}

// The PSV has no modifier keys and no message queue.
tjs_uint32 TVPGetCurrentShiftKeyState() { return 0; }
void TVPProcessApplicationMessages() {}
void TVPHandleApplicationMessage() {}

namespace {

// ---- errors ----------------------------------------------------------------------------------------
// Engine exceptions cannot unwind through the emulator's C frames. One raised under guest code is
// parked, the guest call is abandoned, and it continues from the native caller of that guest call.
std::exception_ptr parked;

template <class F>
uint64_t shielded(F&& body) {
    try {
        return body();
    } catch (...) {
        parked = std::current_exception();
        xp_fail("engine exception");
        return 0;
    }
}

void require(int completed) {
    if (completed) return;
    if (parked) std::rethrow_exception(std::exchange(parked, nullptr));
    TVPThrowExceptionMessage(TJS_W("x86 plugin: %1"), ttstr(xp_last_failure()));
}

template <class... A>
uint32_t guest(uint32_t address, A... args) {
    uint32_t result = 0;
    require(xp_call(address, &result, sizeof...(A), static_cast<uint32_t>(args)...));
    return result;
}

uint32_t address_of(const void* p) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); }

template <class... A>
uint32_t guest_method(void* object, int slot, A... args) {
    return guest((*static_cast<uint32_t**>(object))[slot], address_of(object), args...);
}

// ---- native calls ----------------------------------------------------------------------------------
// Under AAPCS-VFP a callee declared like this receives exactly the registers and stack words given,
// so any native function can be called with its arguments already placed.
enum { CORE_WORDS = 16 };
template <class R>
using Placed = R (*)(double, double, double, double, double, double, double, double,
                     uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                     uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

template <class R>
R call_placed(void* function, const double* d, const uint32_t* c) {
    return reinterpret_cast<Placed<R>>(function)(
        d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7],
        c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11], c[12], c[13], c[14], c[15]);
}

// How a call takes its arguments, one letter each: 'w' a word, 'l' a 64-bit integer, 'd' a double,
// 'm' a storage media object implemented by the guest.
int words_of(const std::string& arguments) {
    int n = 0;
    for (char kind : arguments) n += kind == 'l' || kind == 'd' ? 2 : 1;
    return n;
}

uint32_t wrap_storage_media(uint32_t guest_object);

// A guest's stack arguments, moved to where a native callee expects them.
struct Placement {
    uint32_t core[CORE_WORDS] = {};
    double real[8] = {};

    Placement(const std::string& arguments, const uint32_t* argument) {
        int used = 0, reals = 0;
        for (char kind : arguments) {
            if (kind == 'd') {
                std::memcpy(&real[reals++], argument, 8);
                argument += 2;
            } else if (kind == 'l') {
                used = (used + 1) & ~1;
                core[used++] = *argument++;
                core[used++] = *argument++;
            } else {
                core[used++] = kind == 'm' ? wrap_storage_media(*argument++) : *argument++;
            }
        }
    }
    template <class R> R call(void* function) const { return call_placed<R>(function, real, core); }
};

struct Signature {
    void* function;
    std::string arguments;
    bool returns_real = false, returns_object = false;
};

uint64_t call_engine(uint32_t* stack, void* user) {
    const Signature& signature = *static_cast<const Signature*>(user);
    return shielded([&]() -> uint64_t {
        Placement placed(signature.arguments, stack);
        if (signature.returns_real) {
            xp_return_real(placed.call<double>(signature.function));
            return 0;
        }
        uint64_t result = placed.call<uint64_t>(signature.function);
        return signature.returns_object ? stack[0] : result;  // the caller's buffer comes back in EAX
    });
}

bool is_value(const std::string& type) { return type.find_first_of("*&") == std::string::npos; }
bool has_word(const std::string& type, const char* word) { return type.find(word) != std::string::npos; }

std::string trimmed(const std::string& text) {
    size_t first = text.find_first_not_of(' '), last = text.find_last_not_of(' ');
    return first == std::string::npos ? "" : text.substr(first, last - first + 1);
}

// Signatures read "result Class::name(type,type) const", with the class empty for free functions and
// the result absent for constructors, destructors and conversion operators.
Signature parse_signature(const std::string& text, void* function) {
    Signature signature{function, ""};
    size_t open = text.rfind('('), close = text.rfind(')'), scope = text.find("::");
    if (open == std::string::npos || close == std::string::npos || scope == std::string::npos)
        TVPThrowExceptionMessage(TJS_W("x86 plugin: unreadable signature %1"), ttstr(text.c_str()));
    size_t class_start = text.find_last_of(' ', scope);
    class_start = class_start == std::string::npos ? 0 : class_start + 1;
    std::string result = trimmed(text.substr(0, class_start));
    size_t conversion = text.find("operator ", scope);
    if (result.empty() && conversion != std::string::npos && conversion < open)
        result = trimmed(text.substr(conversion + 9, open - conversion - 9));

    bool is_real = has_word(result, "tjs_real") || has_word(result, "tTVReal");
    signature.returns_real = is_value(result) && is_real;
    signature.returns_object = result == "tTJSVariant" || result == "tTJSString" || result == "ttstr";
    if (signature.returns_object) signature.arguments += 'w';
    if (scope > class_start) signature.arguments += 'w';  // this
    for (size_t at = open + 1; at < close;) {
        size_t comma = std::min(text.find(',', at), close);
        std::string type = trimmed(text.substr(at, comma - at));
        at = comma + 1;
        if (type.empty() || type == "void") continue;
        if (has_word(type, "iTVPStorageMedia")) signature.arguments += 'm';
        else if (!is_value(type)) signature.arguments += 'w';
        else if (has_word(type, "tjs_real") || has_word(type, "tTVReal")) signature.arguments += 'd';
        else if (has_word(type, "int64") || has_word(type, "tTVInteger")) signature.arguments += 'l';
        else if (has_word(type, "tTJSVariantClosure")) signature.arguments += "ww";
        else signature.arguments += 'w';
    }
    if (words_of(signature.arguments) + 1 > CORE_WORDS)
        TVPThrowExceptionMessage(TJS_W("x86 plugin: too many arguments in %1"), ttstr(text.c_str()));
    return signature;
}

// Guest address of the engine function with this signature, or 0.
uint32_t engine_function(const std::string& text) {
    static std::map<std::string, uint32_t> known;
    auto found = known.find(text);
    if (found != known.end()) return found->second;
    uint32_t address = 0;
    auto exported = exports().find(text);
    if (exported != exports().end()) {
        auto* signature = new Signature(parse_signature(text, exported->second));  // lives as long as the trap
        address = xp_host(exported->first.c_str(), call_engine, signature, words_of(signature->arguments), XP_STDCALL);
    }
    return known[text] = address;
}

uint64_t query_functions(uint32_t* a, void* narrow) {
    return shielded([&]() -> uint64_t {
        auto** names = reinterpret_cast<const void**>(static_cast<uintptr_t>(a[1]));
        auto* functions = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(a[2]));
        bool all = true;
        for (uint32_t i = 0; i < a[3]; ++i) {
            std::string name = narrow ? std::string(static_cast<const char*>(names[i]))
                                      : ttstr(static_cast<const tjs_char*>(names[i])).AsStdString();
            all &= (functions[i] = engine_function(name)) != 0;
        }
        return all;
    });
}

// ---- engine objects called by the guest --------------------------------------------------------------
template <class T>
std::string argument_kind() {
    if (std::is_reference_v<T>) return "w";
    if (std::is_floating_point_v<T>) return "d";
    if (alignof(T) == 8) return "l";
    return std::string((sizeof(T) + 3) / 4, 'w');
}

template <class R, class C, class... A>
std::string method_arguments(R (C::*)(A...)) {
    return ("w" + ... + argument_kind<A>());  // this first
}

struct Interface {
    const std::type_info* type;
    bool callee_pops;                  // COM methods are __stdcall, the engine's own are __cdecl
    std::vector<std::string> methods;  // in vtable order
};

const std::vector<Interface>& interfaces() {
#define D(name) method_arguments(&iTJSDispatch2::name)
#define S(name) method_arguments(&IStream::name)
    static const std::vector<Interface> all = {
        {&typeid(iTJSDispatch2), false,
         {D(AddRef), D(Release), D(FuncCall), D(FuncCallByNum), D(PropGet), D(PropGetByNum), D(PropSet),
          D(PropSetByNum), D(GetCount), D(GetCountByNum), D(PropSetByVS), D(EnumMembers), D(DeleteMember),
          D(DeleteMemberByNum), D(Invalidate), D(InvalidateByNum), D(IsValid), D(IsValidByNum),
          D(CreateNew), D(CreateNewByNum), D(Reserved1), D(IsInstanceOf), D(IsInstanceOfByNum),
          D(Operation), D(OperationByNum), D(NativeInstanceSupport), D(ClassInstanceInfo), D(Reserved2),
          D(Reserved3)}},
        {&typeid(IStream), true,
         {S(QueryInterface), S(AddRef), S(Release), S(Read), S(Write), S(Seek), S(SetSize), S(CopyTo),
          S(Commit), S(Revert), S(LockRegion), S(UnlockRegion), S(Stat), S(Clone)}},
    };
#undef D
#undef S
    return all;
}

struct Method {
    const std::string* arguments;
    int popped;
};

// What the method at a native address takes. The address comes from the vtable of the object the
// guest is calling, and that vtable's type_info names the interface.
const Method* method_at(uint32_t target, void** vtable) {
    static std::unordered_map<uint32_t, Method> known;
    auto found = known.find(target);
    if (found != known.end()) return &found->second;
    auto* type = static_cast<const std::type_info*>(vtable[-1]);
    for (const Interface& interface : interfaces()) {
        void* ignored = nullptr;
        if (*type != *interface.type &&
            !type->__do_upcast(static_cast<const abi::__class_type_info*>(interface.type), &ignored))
            continue;
        for (size_t slot = 0; slot < interface.methods.size(); ++slot) {
            if (address_of(vtable[slot]) != target) continue;
            const std::string& arguments = interface.methods[slot];
            return &(known[target] = {&arguments, interface.callee_pops ? words_of(arguments) : 0});
        }
    }
    return nullptr;
}

int call_engine_method(uint32_t target, uint32_t* stack, uint64_t* result) {
    const Method* method = method_at(target, *reinterpret_cast<void***>(static_cast<uintptr_t>(stack[0])));
    if (!method) return -1;
    *result = shielded([&] {
        return Placement(*method->arguments, stack).call<uint64_t>(reinterpret_cast<void*>(static_cast<uintptr_t>(target)));
    });
    return method->popped;
}

// ---- guest objects called by the engine --------------------------------------------------------------
class GuestStorageMedia : public iTVPStorageMedia {
    void* object;
    tjs_int references = 1;
    template <class... A> uint32_t call(int slot, A... args) { return guest_method(object, slot, address_of(args)...); }

public:
    explicit GuestStorageMedia(uint32_t guest_object) : object(reinterpret_cast<void*>(static_cast<uintptr_t>(guest_object))) {
        guest_method(object, 0);
    }
    void TJS_INTF_METHOD AddRef() override { ++references; }
    void TJS_INTF_METHOD Release() override {
        if (--references) return;
        guest_method(object, 1);
        delete this;
    }
    void TJS_INTF_METHOD GetName(ttstr& name) override { call(2, &name); }
    void TJS_INTF_METHOD NormalizeDomainName(ttstr& name) override { call(3, &name); }
    void TJS_INTF_METHOD NormalizePathName(ttstr& name) override { call(4, &name); }
    bool TJS_INTF_METHOD CheckExistentStorage(const ttstr& name) override { return call(5, &name) & 0xff; }
    tTJSBinaryStream* TJS_INTF_METHOD Open(const ttstr& name, tjs_uint32 flags) override {
        return reinterpret_cast<tTJSBinaryStream*>(static_cast<uintptr_t>(guest_method(object, 6, address_of(&name), flags)));
    }
    void TJS_INTF_METHOD GetListAt(const ttstr& name, iTVPStorageLister* lister) override { call(7, &name, lister); }
    void TJS_INTF_METHOD GetLocallyAccessibleName(ttstr& name) override { call(8, &name); }
};

uint32_t wrap_storage_media(uint32_t guest_object) {
    static std::map<uint32_t, GuestStorageMedia*> wrappers;  // registration and removal name the same object
    GuestStorageMedia*& wrapper = wrappers[guest_object];
    if (!wrapper) wrapper = new GuestStorageMedia(guest_object);
    return address_of(wrapper);
}

// ---- loading ---------------------------------------------------------------------------------------
uint32_t function_exporter() {
    static uint32_t exporter;
    if (exporter) return exporter;
    auto* object = static_cast<uint32_t*>(xp_alloc(12));
    object[0] = address_of(object + 1);
    object[1] = xp_host("QueryFunctions", query_functions, nullptr, 4, XP_CDECL);
    object[2] = xp_host("QueryFunctionsByNarrowString", query_functions, object, 4, XP_CDECL);
    return exporter = address_of(object);
}

// Where Windows looks for a plugin: the script's search path, then beside the executable.
ttstr plugin_path(const ttstr& name) {
    ttstr path = TVPGetPlacedPath(name);
    if (!path.IsEmpty()) return path;
    const ttstr game = TVPExtractStoragePath(TVPNormalizeStorageName(TVPNativeProjectDir));
    for (const tjs_char* folder : {TJS_W(""), TJS_W("system/"), TJS_W("plugin/")}) {
        path = game + folder + TVPExtractStorageName(name);
        if (TVPIsExistentStorageNoSearch(path)) return path;
    }
    return ttstr();
}

}  // namespace

namespace krkrvita {

bool load_x86_plugin(const ttstr& name) {
    ttstr path = plugin_path(name);
    if (path.IsEmpty()) return false;
    std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(path, TJS_BS_READ));
    std::vector<uint8_t> file(static_cast<size_t>(stream->GetSize()));
    stream->ReadBuffer(file.data(), file.size());

    static bool started;
    if (!std::exchange(started, true)) {
        xp_init();
        xp_foreign(call_engine_method);
    }
    xp_module module;
    if (!xp_load(&module, file.data(), file.size(), 0, xp_win32)) return false;
    enum { DLL_PROCESS_ATTACH = 1 };
    if (!guest(address_of(module.base) + module.entry, address_of(module.base), DLL_PROCESS_ATTACH, 0)) return false;
    if (uint32_t link = xp_export(&module, "V2Link")) guest(link, function_exporter());
    return true;
}

}  // namespace krkrvita
