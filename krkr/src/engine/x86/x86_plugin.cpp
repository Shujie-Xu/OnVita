// Loads a game's own x86 plugin DLL and joins it to the native engine.
//
// Both sides share data in place: on 32-bit ARM the engine's tTJSVariant, tTJSString and friends have
// the layout the Windows plugin SDK expects. Only calls are converted:
//   guest -> engine function   the plugin asks for functions by signature; the signature says how to
//                              move the guest's stack arguments into a native call
//   guest -> engine object     the guest jumps to a native method address taken from the object's
//                              vtable; the object's type says how many arguments that method takes
//   engine -> guest object     xpk gives the engine a native object or function that calls the guest's;
//                              the types in the signature say which arguments may be one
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
#include "xpk.h"

#include <cxxabi.h>
#include <cctype>
#include <cstdlib>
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
void* pointer_of(uint32_t address) { return reinterpret_cast<void*>(static_cast<uintptr_t>(address)); }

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

// ---- arguments -------------------------------------------------------------------------------------
// A type as xpk names it: no spaces, const or namespace. Whether a const was dropped is kept.
struct Spelling {
    std::string name;
    bool constant = false;

    explicit Spelling(const std::string& type) {
        for (size_t at = 0; at < type.size();) {
            size_t end = at;
            while (end < type.size() && (std::isalnum(static_cast<unsigned char>(type[end])) || type[end] == '_' || type[end] == ':')) ++end;
            if (end == at) {
                if (type[at] != ' ') name += type[at];
                ++at;
                continue;
            }
            std::string word = type.substr(at, end - at);
            if (word == "const") constant = true;
            else name += word.rfind("TJS::", 0) == 0 ? word.substr(5) : word;
            at = end;
        }
    }
};

// An argument that means something different on each side: an object or callback the guest may
// have implemented, or a variant that may hold one.
struct Crossing {
    enum Kind : char {
        None,
        Value,           // an object or a callback
        ValueOut,        // where the callee stores an object
        Instance,        // NativeInstanceSupport's instance: read when registering, stored otherwise
        Variant,         // a variant the callee reads
        VariantOut,      // a variant the callee stores
        Variants,        // an array of variants, counted by the argument before it
        Closure,         // a closure passed by value
        ClosureAt,       // a closure the callee reads
        ClosureOut,      // a closure the callee stores
    };
    Kind kind;
    int word;          // its place among the call's stack words
    std::string type;  // for the two Value kinds, the type xpk knows the value by

    static Kind of(const Spelling& type) {
        const std::string& name = type.name;
        if (name == "tTJSVariant&" || name == "tTJSVariant*") return type.constant || name.back() == '&' ? Variant : VariantOut;
        if (name == "tTJSVariant**") return Variants;
        if (name == "tTJSVariantClosure") return Closure;
        if (name == "tTJSVariantClosure&" || name == "tTJSVariantClosure*")
            return type.constant || name.back() == '&' ? ClosureAt : ClosureOut;
        if (name == "iTJSNativeInstance**") return Instance;
        if (xpk_converts(name.c_str())) return Value;
        if (name.size() > 2 && name.back() == '*' && xpk_converts(name.substr(0, name.size() - 1).c_str())) return ValueOut;
        return None;
    }

    void enter(uint32_t* words) const {
        uint32_t& word = words[this->word];
        void* target = pointer_of(word);
        switch (kind) {
        case Value: word = address_of(xpk_to_host(type.c_str(), word)); break;
        case Closure: xpk_closure(&word, true); break;
        case Variant: xpk_variant(target, true); break;
        case ClosureAt: xpk_closure(target, true); break;
        case Variants: if (target) xpk_variant_array(static_cast<void**>(target), words[this->word - 1], true); break;
        case Instance: if (target && registers(words)) store(target, xpk_to_host(type.c_str(), load(target))); break;
        default: break;
        }
    }

    // Leaves the guest's memory as the guest expects it; what the callee stored only if it completed.
    void leave(const uint32_t* words, bool completed) const {
        void* target = pointer_of(words[word]);
        switch (kind) {
        case Variant: xpk_variant(target, false); break;
        case ClosureAt: xpk_closure(target, false); break;
        case Variants: if (target) xpk_variant_array(static_cast<void**>(target), words[word - 1], false); break;
        case VariantOut: if (completed) xpk_variant(target, false); break;
        case ClosureOut: if (completed) xpk_closure(target, false); break;
        case ValueOut: if (target && completed) store(target, pointer_of(xpk_to_guest(type.c_str(), pointer_of(load(target))))); break;
        case Instance: if (target && (completed || registers(words))) store(target, pointer_of(xpk_to_guest(type.c_str(), pointer_of(load(target))))); break;
        default: break;
        }
    }

private:
    static uint32_t load(void* target) { return *static_cast<uint32_t*>(target); }
    static void store(void* target, void* value) { *static_cast<uint32_t*>(target) = address_of(value); }
    bool registers(const uint32_t* words) const { return words[word - 2] == TJS_NIS_REGISTER; }
};

// How a call takes its arguments: the width of each ('w' a word, 'l' a 64-bit integer, 'd' a
// double), and which of them cross.
struct Arguments {
    std::string widths;
    std::vector<Crossing> crossings;

    int words() const {
        int n = 0;
        for (char width : widths) n += width == 'w' ? 1 : 2;
        return n;
    }
    void add(const std::string& type, const std::string& width) {
        Spelling spelling(type);
        Crossing::Kind kind = Crossing::of(spelling);
        bool indirect = kind == Crossing::ValueOut || kind == Crossing::Instance;
        if (kind) crossings.push_back({kind, words(), indirect ? spelling.name.substr(0, spelling.name.size() - 1) : spelling.name});
        widths += width;
    }

    // Calls a native function with a guest's stack arguments moved to where it expects them.
    template <class R>
    R call(void* function, const uint32_t* stack) const {
        uint32_t word[CORE_WORDS] = {};
        std::memcpy(word, stack, 4 * words());
        struct Scope {
            const Arguments& arguments;
            uint32_t* word;
            bool completed = false;
            ~Scope() { for (const Crossing& crossing : arguments.crossings) crossing.leave(word, completed); }
        } scope{*this, word};
        for (const Crossing& crossing : crossings) crossing.enter(word);

        uint32_t core[CORE_WORDS] = {};
        double real[8] = {};
        int used = 0, reals = 0;
        const uint32_t* argument = word;
        for (char width : widths) {
            if (width == 'd') {
                std::memcpy(&real[reals++], argument, 8);
                argument += 2;
            } else if (width == 'l') {
                used = (used + 1) & ~1;
                core[used++] = *argument++;
                core[used++] = *argument++;
            } else {
                core[used++] = *argument++;
            }
        }
        R result = call_placed<R>(function, real, core);
        scope.completed = true;
        return result;
    }
};

struct Signature {
    void* function;
    Arguments arguments;
    std::string result;  // a returned object's or callback's type
    bool returns_real = false, returns_object = false;
};

uint64_t call_engine(uint32_t* stack, void* user) {
    const Signature& signature = *static_cast<const Signature*>(user);
    return shielded([&]() -> uint64_t {
        if (signature.returns_real) {
            xp_return_real(signature.arguments.call<double>(signature.function, stack));
            return 0;
        }
        uint64_t result = signature.arguments.call<uint64_t>(signature.function, stack);
        if (signature.returns_object) return stack[0];  // the caller's buffer comes back in EAX
        if (signature.result.empty()) return result;
        return xpk_to_guest(signature.result.c_str(), pointer_of(static_cast<uint32_t>(result)));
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
    Signature signature{function};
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
    if (signature.returns_object) signature.arguments.add(result + "*", "w");
    else if (xpk_converts(Spelling(result).name.c_str())) signature.result = Spelling(result).name;
    if (scope > class_start) {
        // A constructor's object holds nothing yet; any other method reads it.
        std::string owner = text.substr(class_start, scope - class_start);
        bool constructs = text.compare(scope + 2, open - scope - 2, owner) == 0;
        signature.arguments.add(owner + (constructs ? "*" : "&"), "w");
    }
    for (size_t at = open + 1; at < close;) {
        size_t comma = std::min(text.find(',', at), close);
        std::string type = trimmed(text.substr(at, comma - at));
        at = comma + 1;
        if (type.empty() || type == "void") continue;
        signature.arguments.add(type, !is_value(type) ? "w"
            : has_word(type, "tjs_real") || has_word(type, "tTVReal") ? "d"
            : has_word(type, "int64") || has_word(type, "tTVInteger") ? "l"
            : has_word(type, "tTJSVariantClosure") ? "ww" : "w");
    }
    if (signature.arguments.words() + 1 > CORE_WORDS)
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
        address = xp_host(exported->first.c_str(), call_engine, signature, signature->arguments.words(), XP_STDCALL);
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
std::string spelling() {
    using V = std::remove_reference_t<T>;
    std::unique_ptr<char, void (*)(void*)> name(abi::__cxa_demangle(typeid(V).name(), nullptr, nullptr, nullptr), std::free);
    std::string type = name.get();
    if (std::is_reference_v<T>) type += std::is_const_v<V> ? " const&" : "&";
    return type;
}

template <class T>
std::string width() {
    if (std::is_reference_v<T>) return "w";
    if (std::is_floating_point_v<T>) return "d";
    if (alignof(T) == 8) return "l";
    return std::string((sizeof(T) + 3) / 4, 'w');
}

template <class R, class C, class... A>
Arguments method_arguments(R (C::*)(A...)) {
    Arguments arguments;
    arguments.widths = "w";  // this
    (arguments.add(spelling<A>(), width<A>()), ...);
    return arguments;
}

struct Interface {
    const std::type_info* type;
    bool callee_pops;                  // COM methods are __stdcall, the engine's own are __cdecl
    std::vector<Arguments> methods;  // in vtable order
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
    const Arguments* arguments;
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
            const Arguments& arguments = interface.methods[slot];
            return &(known[target] = {&arguments, interface.callee_pops ? arguments.words() : 0});
        }
    }
    return nullptr;
}

int call_engine_method(uint32_t target, uint32_t* stack, uint64_t* result) {
    const Method* method = method_at(target, *reinterpret_cast<void***>(static_cast<uintptr_t>(stack[0])));
    if (!method) return -1;
    *result = shielded([&] {
        return method->arguments->call<uint64_t>(pointer_of(target), stack);
    });
    return method->popped;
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
        xpk_set_rethrow_hook([] { if (parked) std::rethrow_exception(std::exchange(parked, nullptr)); });
    }
    xp_module module;
    if (!xp_load(&module, file.data(), file.size(), 0, xp_win32)) return false;
    enum { DLL_PROCESS_ATTACH = 1 };
    if (!guest(address_of(module.base) + module.entry, address_of(module.base), DLL_PROCESS_ATTACH, 0)) return false;
    if (uint32_t link = xp_export(&module, "V2Link")) guest(link, function_exporter());
    return true;
}

}  // namespace krkrvita
