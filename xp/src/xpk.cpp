#include "xpk.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <cxxabi.h>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>

#ifndef __cdecl
#define __cdecl
#endif
#include "tjsCommHead.h"
#include "tjsNative.h"
#include "tjsUtils.h"
#include "PluginImpl.h"
#include "StorageIntf.h"
#include "XP3Archive.h"
#include "EventIntf.h"
#include "GraphicsLoaderIntf.h"
#include "ClipboardIntf.h"
#include "combase.h"
#include "transhandler.h"
#ifdef XPK_EXPORT_HEADER
#include XPK_EXPORT_HEADER
#endif
#ifndef XPK_INTERFACE_TABLE
#define XPK_INTERFACE_TABLE "xpk_interfaces.inc"
#endif

using namespace TJS;
#ifndef _WIN32
using HWND = void*;
#endif
struct IDirect3D9;
struct IDirectSound;
struct tTVPGLGammaAdjustData;
struct tTVPGLGammaAdjustTempData;
struct tTVPWaveFormat;
class tTJSNI_BaseLayer;
static_assert(sizeof(void*) == 4 && sizeof(tjs_char) == 2);
static_assert(sizeof(tTJSVariant_S) == 12 && alignof(tTJSVariant_S) == 4);
static_assert(offsetof(tTJSVariant_S, Object) == 0 && offsetof(tTJSVariant_S, Integer) == 0);
static_assert(offsetof(tTJSVariant_S, Real) == 0 && offsetof(tTJSVariant_S, vt) == 8);
static_assert(offsetof(tTJSVariant_S, String) == 0 && offsetof(tTJSVariant_S, Octet) == 0);
static_assert(sizeof(tTJSVariantClosure_S) == 8);
static_assert(offsetof(tTJSVariantClosure_S, Object) == 0 && offsetof(tTJSVariantClosure_S, ObjThis) == 4);
static_assert(sizeof(tTJSVariantOctet_S) == 12);
static_assert(offsetof(tTJSVariantOctet_S, Length) == 0 && offsetof(tTJSVariantOctet_S, RefCount) == 4);
static_assert(offsetof(tTJSVariantOctet_S, Data) == 8);
static_assert(sizeof(tTJSVariantString_S) == 64 && sizeof(tTJSVariantString) == 64);
static_assert(offsetof(tTJSVariantString_S, RefCount) == 0 && offsetof(tTJSVariantString_S, LongString) == 4);
static_assert(offsetof(tTJSVariantString_S, ShortString) == 8 && offsetof(tTJSVariantString_S, Length) == 52);
static_assert(offsetof(tTJSVariantString_S, HeapFlag) == 56 && offsetof(tTJSVariantString_S, Hint) == 60);
static_assert(sizeof(tTJSString) == 4 && sizeof(tTJSString_S) == 4 && offsetof(tTJSString_S, Ptr) == 0);
#pragma pack(push, 4)
struct packed_numbers { char tag; int64_t integer; double real; };
#pragma pack(pop)
static_assert(alignof(packed_numbers) == 4 && sizeof(packed_numbers) == 20);
static_assert(offsetof(packed_numbers, integer) == 4 && offsetof(packed_numbers, real) == 12);

namespace {
std::shared_mutex registry_mutex;
template<class T> using bare = std::remove_cv_t<std::remove_reference_t<T>>;
template<class T> constexpr bool callback = std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>;
template<class T> constexpr bool class_value = std::is_class_v<bare<T>> && !std::is_reference_v<T>;
template<class T> constexpr size_t slot_count() {
    if constexpr (std::is_reference_v<T> || std::is_pointer_v<T>) return 1;
    else return (sizeof(T) + 3) / 4;
}
template<class T> constexpr size_t slots = slot_count<T>();
template<class T> constexpr bool scalar = std::is_integral_v<T> || std::is_enum_v<T> || std::is_pointer_v<T>;
template<class R> constexpr bool callback_result() {
    if constexpr (std::is_void_v<R>) return true;
    else return scalar<R> && sizeof(R) <= 4;
}
template<class T> struct callback_supported : std::false_type {};
template<class R, class... A> struct callback_supported<R(*)(A...)> : std::bool_constant<
    callback_result<R>() && ((!class_value<A> && (scalar<bare<A>> || std::is_reference_v<A> || std::is_floating_point_v<A>)) && ...)> {};
template<class T> constexpr size_t callback_words() {
#define XPK_CALLBACK(name, C, words) if constexpr (std::is_same_v<T, C>) return words;
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
    return SIZE_MAX;
}
thread_local std::exception_ptr pending;
void park_exception() noexcept { if (!pending) pending = std::current_exception(); }
std::atomic<void(*)()> rethrow_hook{nullptr};
template<class T> struct interface_type { static constexpr int id = -1; };
template<class T> struct proxy;
#define XPK_INTERFACE_DECLS
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_DECLS
template<class T> constexpr bool native_interface_pointer = false
#define XPK_INTERFACE_BASE(I) || std::is_convertible_v<T, const I*>
#define XPK_INTERFACE_BASES
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_BASES
#undef XPK_INTERFACE_BASE
;
struct proxy_state {
    uint32_t guest;
    int interface;
    void* native;
    void (*dispose)(proxy_state*);
    std::atomic<uint32_t> references{0};
    std::atomic<bool> terminal{false};
    bool retired = false;
    proxy_state(uint32_t g, int i, void* n, void(*d)(proxy_state*)) : guest(g), interface(i), native(n), dispose(d) {}
};
struct proxy_key {
    uint32_t guest; int interface;
    bool operator==(const proxy_key& other) const { return guest == other.guest && interface == other.interface; }
};
struct proxy_hash { size_t operator()(proxy_key key) const { return key.guest ^ (key.interface * 0x9e3779b9u); } };
std::unordered_map<proxy_key, proxy_state*, proxy_hash> proxies;
std::unordered_map<void*, proxy_state*> reverse_proxies;
void detach_proxy(proxy_state* state) {
    proxies.erase({state->guest, state->interface});
    reverse_proxies.erase(state->native);
    state->retired = true;
}
template<class I> I* create_proxy(uint32_t guest) {
    proxy_key key{guest, interface_type<I>::id};
    {
        std::shared_lock lock(registry_mutex);
        auto found = proxies.find(key);
        if (found != proxies.end()) return static_cast<I*>(found->second->native);
    }
    auto object = std::make_unique<proxy<I>>(guest);
    object->retired = true;
    std::unique_lock lock(registry_mutex);
    auto found = proxies.find(key);
    if (found != proxies.end()) return static_cast<I*>(found->second->native);
    I* native = object.get();
    proxies.emplace(key, object.get());
    try { reverse_proxies.emplace(native, object.get()); }
    catch (...) { proxies.erase(key); throw; }
    object->retired = false;
    object.release();
    return native;
}

template<class T> struct callback_bridge;
template<class T> T from_pointer(uint32_t address) {
    if constexpr (callback<T>) {
        if (!xp_is_guest_code(address)) return reinterpret_cast<T>(address);
        if constexpr (callback_words<T>() == SIZE_MAX)
            throw std::runtime_error("xpk: callback declaration absent from SDK");
        else return callback_bridge<T>::wrap(address, callback_words<T>());
    }
    else {
        using I = std::remove_cv_t<std::remove_pointer_t<T>>;
        if constexpr (interface_type<I>::id >= 0) {
            if (address && xp_is_guest_code(**reinterpret_cast<const uint32_t* const*>(address)))
                return create_proxy<I>(address);
        }
        return reinterpret_cast<T>(address);
    }
}
void register_native(void* object);
void forget_native(void* object);
template<class T> uint32_t to_pointer(T value) {
    if (!value) return 0;
    if constexpr (callback<T>) {
        if (auto guest = callback_bridge<T>::unwrap(value)) return guest;
    } else {
        {
            std::shared_lock lock(registry_mutex);
            auto found = reverse_proxies.find(const_cast<void*>(static_cast<const void*>(value)));
            if (found != reverse_proxies.end()) return found->second->guest;
        }
        if constexpr (native_interface_pointer<T>)
            if (value && !xp_is_guest_code(**reinterpret_cast<const uintptr_t* const*>(value)))
                register_native(const_cast<void*>(static_cast<const void*>(value)));
    }
    return reinterpret_cast<uint32_t>(value);
}
void transition_handler(iTVPBaseTransHandler*& output, const tTVPTransUpdateType* type);
struct crossing {
    static void closure(tTJSVariantClosure_S* value, bool into_host) {
        if (!value) return;
        if (into_host) {
            value->Object = from_pointer<iTJSDispatch2*>(reinterpret_cast<uint32_t>(value->Object));
            value->ObjThis = from_pointer<iTJSDispatch2*>(reinterpret_cast<uint32_t>(value->ObjThis));
        } else {
            value->Object = reinterpret_cast<iTJSDispatch2*>(to_pointer(value->Object));
            value->ObjThis = reinterpret_cast<iTJSDispatch2*>(to_pointer(value->ObjThis));
        }
    }
    static void variant(tTJSVariant* value, bool into_host) {
        if (value) {
            auto data = reinterpret_cast<tTJSVariant_S*>(value);
            if (data->vt == tvtObject) closure(&data->Object, into_host);
        }
    }
    template<class T> static void value(T& item, bool into_host, bool output = false) {
        using U = bare<T>;
        if constexpr (std::is_same_v<U, tTJSVariant>) variant(const_cast<tTJSVariant*>(&item), into_host);
        else if constexpr (std::is_same_v<U, tTJSVariantClosure>) closure(reinterpret_cast<tTJSVariantClosure_S*>(const_cast<U*>(&item)), into_host);
        else if constexpr (std::is_pointer_v<U> && !callback<U>) {
            using P = std::remove_cv_t<std::remove_pointer_t<U>>;
            if constexpr (std::is_same_v<P, tTJSVariant>) variant(const_cast<P*>(item), into_host);
            else if constexpr (std::is_same_v<P, tTJSVariantClosure>) closure(reinterpret_cast<tTJSVariantClosure_S*>(const_cast<P*>(item)), into_host);
            else if constexpr (std::is_pointer_v<P>) {
                using I = std::remove_cv_t<std::remove_pointer_t<P>>;
                if constexpr (interface_type<I>::id >= 0) {
                    if (item && output) {
                        if (into_host) *item = from_pointer<P>(reinterpret_cast<uint32_t>(*item));
                        else *item = reinterpret_cast<P>(to_pointer(*item));
                    }
                }
            }
        }
    }
};

template<class Tuple, class Owned = std::tuple<>> struct crossing_scope {
    Tuple& args;
    bool host, constructs;
    size_t entered = 0;
    bool finished = false;
    crossing_scope(Tuple& values, bool into_host, bool constructor = false)
        : args(values), host(into_host), constructs(constructor) {
        try { enter(std::make_index_sequence<std::tuple_size_v<Tuple>>{}); }
        catch (...) { finish(false); throw; }
    }
    bool registration() {
        bool first = true, result = false;
        std::apply([&](auto&... values) {
            auto flag = [&](auto& item) {
                if constexpr (std::is_integral_v<bare<decltype(item)>>)
                    if (first) { result = item == TJS_NIS_REGISTER; first = false; }
            };
            (flag(values), ...);
        }, args);
        return result;
    }
    template<size_t I> void convert(bool leaving, bool success) {
        if constexpr (I < std::tuple_size_v<Owned>)
            if constexpr (class_value<std::tuple_element_t<I, Owned>>) if (leaving) return;
        auto& item = std::get<I>(args);
        using U = bare<decltype(item)>;
        bool direction = leaving ? !host : host;
        if constexpr (std::is_same_v<U, tTJSVariant**> && I > 0) {
            using Previous = bare<decltype(std::get<I - 1>(args))>;
            if constexpr (std::is_integral_v<Previous>) {
                auto count = std::get<I - 1>(args);
                if (item) for (decltype(count) i = 0; i < count; ++i) crossing::variant(item[i], direction);
            }
        } else if constexpr (std::is_same_v<U, iTJSNativeInstance**>) {
            if ((!leaving && registration()) || (leaving && (success || registration())))
                crossing::value(item, direction, true);
        } else if constexpr (std::is_same_v<U, iTVPBaseTransHandler**>) {
            if (leaving && success && item && *item) {
                if (!host) transition_handler(*item, std::get<I - 1>(args));
                else crossing::value(item, direction, true);
            }
        } else if constexpr (std::is_pointer_v<U> && std::is_pointer_v<std::remove_pointer_t<U>>) {
            if (leaving && success) crossing::value(item, direction, true);
        } else {
            bool destination = (I == 0 && constructs) || (!host &&
                (std::is_same_v<U, tTJSVariant*> || std::is_same_v<U, tTJSVariantClosure*>));
            if (!destination || (leaving && success)) crossing::value(item, direction);
        }
    }
    template<size_t... I> void enter(std::index_sequence<I...>) { ((convert<I>(false, false), ++entered), ...); }
    template<size_t... I> void leave(bool success, std::index_sequence<I...>) {
        constexpr size_t count = sizeof...(I);
        ((count - I <= entered ? (convert<count - I - 1>(true, success), void()) : void()), ...);
    }
    void finish(bool success = true) {
        if (!finished) { finished = true; leave(success, std::make_index_sequence<std::tuple_size_v<Tuple>>{}); }
    }
    ~crossing_scope() {
        if (!finished) try { finish(false); }
        catch (...) { park_exception(); xp_fail("xpk: object conversion failed"); }
    }
};
uint64_t guest_frame(uint32_t address, uint32_t ecx, const uint32_t* words, size_t count) {
    uint64_t result = 0;
    int ok = xp_call_ex(address, ecx, &result, count, words);
    if (!ok) {
        xpk_rethrow();
        if (auto hook = rethrow_hook.load()) hook();
        throw std::runtime_error(std::string("xpk: ") + xp_last_failure());
    }
    return result;
}

template<class T> void write(uint32_t*& frame, T& value) {
    if constexpr (std::is_reference_v<T>) *frame = to_pointer(&value);
    else if constexpr (std::is_pointer_v<T>) *frame = to_pointer(value);
    else std::memcpy(frame, &value, sizeof value);
    frame += slots<T>;
}
template<class R, class... A> R proxy_call(proxy_state* state, size_t slot, bool thiscall, A... args) {
    auto values = std::tie(args...);
    crossing_scope converted(values, false);
    constexpr size_t count = (slots<A> + ... + 0);
    std::array<uint32_t, count + 2> words{};
    uint32_t* frame = words.data();
    alignas(16) uint8_t output[256];
    if constexpr (class_value<R>) {
        static_assert(sizeof(R) <= sizeof output);
        *frame++ = reinterpret_cast<uint32_t>(output);
    }
    if (!thiscall) *frame++ = state->guest;
    (write<A>(frame, args), ...);
    auto table = *reinterpret_cast<const uint32_t* const*>(state->guest);
    uint64_t result = guest_frame(table[slot], thiscall ? state->guest : 0, words.data(), frame - words.data());
    bool success = true;
    if constexpr (std::is_same_v<R, tjs_error>) success = !TJS_FAILED(static_cast<tjs_error>(result));
    converted.finish(success);
    if constexpr (std::is_pointer_v<R>) return from_pointer<R>(static_cast<uint32_t>(result));
    else if constexpr (std::is_reference_v<R>) return *reinterpret_cast<std::remove_reference_t<R>*>(static_cast<uint32_t>(result));
    else if constexpr (class_value<R>) {
        auto value = reinterpret_cast<R*>(output);
        crossing::value(*value, true);
        R copy(*value); value->~R(); return copy;
    } else if constexpr (std::is_same_v<R, bool>) return static_cast<uint8_t>(result) != 0;
    else if constexpr (!std::is_void_v<R>) return static_cast<R>(result);
}

void proxy_lifetime(proxy_state* state, bool add, bool destruct, uint32_t result, bool local) {
    if (add) { ++state->references; return; }
    if (!destruct) {
        if (!local && result == 0) state->terminal = true;
        auto count = state->references.load();
        while (count && !state->references.compare_exchange_weak(count, count - 1)) {}
        if (count > 1 || (!local && !state->terminal.load())) return;
    }
    {
        std::unique_lock lock(registry_mutex);
        if (state->retired || (!destruct && state->references.load())) return;
        detach_proxy(state);
    }
    state->dispose(state);
}
void proxy_destruct(proxy_state* state, int destructor) noexcept {
    {
        std::unique_lock lock(registry_mutex);
        if (state->retired) return;
        detach_proxy(state);
    }
    if (destructor < 0) return;
    try {
        auto table = *reinterpret_cast<const uint32_t* const*>(state->guest);
        uint32_t flags = 1;
        guest_frame(table[destructor], state->guest, &flags, 1);
    } catch (...) { park_exception(); xp_fail("xpk: guest deleting destructor failed"); }
}

thread_local void* callback_current;
extern "C" __attribute__((used, visibility("hidden"))) void* xpk_select_callback(void* context) noexcept {
    callback_current = context;
    return *static_cast<void**>(context);
}
extern "C" void xpk_callback_enter();
#if defined(__arm__)
asm(".text\n.arm\n.p2align 2\n.hidden xpk_callback_enter\n.global xpk_callback_enter\n"
    ".type xpk_callback_enter,%function\nxpk_callback_enter:\n"
    "push {r0-r3, ip, lr}\nvpush {d0-d7}\nmov r0, ip\nbl xpk_select_callback\n"
    "mov ip, r0\nvpop {d0-d7}\npop {r0-r3}\nadd sp, sp, #4\npop {lr}\nbx ip\n"
    ".size xpk_callback_enter,.-xpk_callback_enter\n");
#elif defined(__i386__)
asm(".text\n.p2align 2\n.hidden xpk_callback_enter\n.global xpk_callback_enter\n"
    ".type xpk_callback_enter,@function\nxpk_callback_enter:\n"
    "sub $12, %esp\nmov %eax, (%esp)\ncall xpk_select_callback\nadd $12, %esp\njmp *%eax\n"
    ".size xpk_callback_enter,.-xpk_callback_enter\n");
#else
#error Unsupported host callback architecture
#endif

template<class R, class... A> struct callback_bridge<R(*)(A...)> {
    using F = R(*)(A...);
    struct context { void* entry; uint32_t guest; size_t words; F function; };
    inline static std::unordered_map<uint32_t, context> guests;
    inline static std::unordered_map<F, uint32_t> reverse;
    static R call(A... args) {
        auto selected = static_cast<context*>(callback_current);
        auto values = std::tie(args...);
        crossing_scope converted(values, false);
        constexpr size_t count = (slots<A> + ... + 0);
        std::array<uint32_t, count> words{};
        uint32_t* frame = words.data();
        (write<A>(frame, args), ...);
        uint64_t result = guest_frame(selected->guest, 0, words.data(), selected->words);
        bool success = true;
        if constexpr (std::is_same_v<R, tjs_error>) success = !TJS_FAILED(static_cast<tjs_error>(result));
        converted.finish(success);
        if constexpr (std::is_pointer_v<R>) return from_pointer<R>(result);
        else if constexpr (std::is_same_v<R, bool>) return static_cast<uint8_t>(result) != 0;
        else if constexpr (!std::is_void_v<R>) return static_cast<R>(result);
    }
    static F emit(context* value) {
        value->entry = reinterpret_cast<void*>(&call);
        auto target = reinterpret_cast<uint32_t>(&xpk_callback_enter);
#if defined(__arm__)
        const uint32_t code[] = {
            0xe59fc000, 0xe59ff000, reinterpret_cast<uint32_t>(value), target
        };
#elif defined(__i386__)
        uint8_t code[] = {0xb8,0,0,0,0,0xb9,0,0,0,0,0xff,0xe1};
        uint32_t source = reinterpret_cast<uint32_t>(value);
        std::memcpy(code + 1, &source, 4);
        std::memcpy(code + 6, &target, 4);
#endif
        auto function = reinterpret_cast<F>(xp_host_code(code, sizeof code));
        if (!function) throw std::bad_alloc();
        return function;
    }
    static F wrap(uint32_t address, size_t words = (slots<A> + ... + 0)) {
        if (!address) return nullptr;
        {
            std::shared_lock lock(registry_mutex);
            auto found = guests.find(address);
            if (found != guests.end()) return found->second.function;
        }
        std::unique_lock lock(registry_mutex);
        auto [it, inserted] = guests.try_emplace(address, context{nullptr, address, words, nullptr});
        if (inserted) {
            try {
                it->second.function = emit(&it->second);
                reverse.emplace(it->second.function, address);
            } catch (...) { guests.erase(it); throw; }
        }
        return it->second.function;
    }
    static uint32_t unwrap(F function) {
        std::shared_lock lock(registry_mutex);
        auto it = reverse.find(function);
        return it == reverse.end() ? 0 : it->second;
    }
};

#pragma pack(push, 4)
struct guest_statstg {
    LPOLESTR pwcsName;
    DWORD type;
    ULARGE_INTEGER cbSize;
    FILETIME mtime, ctime, atime;
    DWORD grfMode, grfLocksSupported;
    uint8_t clsid[16];
    DWORD grfStateBits, reserved;
};
#pragma pack(pop)
static_assert(sizeof(guest_statstg) == 72 && alignof(guest_statstg) == 4);
static_assert(offsetof(guest_statstg, pwcsName) == 0 && offsetof(guest_statstg, type) == 4);
static_assert(offsetof(guest_statstg, cbSize) == 8 && offsetof(guest_statstg, mtime) == 16);
static_assert(offsetof(guest_statstg, ctime) == 24 && offsetof(guest_statstg, atime) == 32);
static_assert(offsetof(guest_statstg, grfMode) == 40 && offsetof(guest_statstg, grfLocksSupported) == 44);
static_assert(offsetof(guest_statstg, clsid) == 48 && offsetof(guest_statstg, grfStateBits) == 64);
static_assert(offsetof(guest_statstg, reserved) == 68);
template<class To, class From> void copy_stat(To& to, const From& from) {
    to.pwcsName = from.pwcsName;
    to.type = from.type;
    to.cbSize = from.cbSize;
    to.mtime = from.mtime;
    to.ctime = from.ctime;
    to.atime = from.atime;
    to.grfMode = from.grfMode;
    to.grfLocksSupported = from.grfLocksSupported;
    to.grfStateBits = from.grfStateBits;
    to.reserved = from.reserved;
}
HRESULT proxy_stat(proxy_state* state, size_t slot, STATSTG* output, DWORD flags) {
    guest_statstg value{};
    auto result = proxy_call<HRESULT, guest_statstg*, DWORD>(state, slot, false, output ? &value : nullptr, flags);
    if (SUCCEEDED(result) && output) copy_stat(*output, value);
    return result;
}
HRESULT native_stat(IStream* stream, STATSTG* output, DWORD flags) {
    STATSTG value{};
    auto result = stream->Stat(output ? &value : nullptr, flags);
    if (SUCCEEDED(result) && output) {
        guest_statstg converted{};
        copy_stat(converted, value);
        std::memcpy(output, &converted, sizeof converted);
    }
    return result;
}

#define XPK_INTERFACE_PROXIES
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_PROXIES

void transition_handler(iTVPBaseTransHandler*& output, const tTVPTransUpdateType* type) {
    auto raw = std::exchange(output, nullptr);
    auto address = reinterpret_cast<uint32_t>(raw);
    try {
        if (!type) throw std::runtime_error("xpk: missing transition update type");
        switch (*type) {
            case tutDivisibleFade:
            case tutDivisible: output = from_pointer<iTVPDivisibleTransHandler*>(address); break;
            case tutGiveUpdate: output = from_pointer<iTVPGiveUpdateTransHandler*>(address); break;
            default: throw std::runtime_error("xpk: unknown transition update type");
        }
    } catch (...) {
        auto table = *reinterpret_cast<const uint32_t* const*>(raw);
        if (xp_is_guest_code(table[0]))
            guest_frame(table[1], 0, &address, 1);
        else raw->Release();
        throw;
    }
}

template<class T> using argument = std::conditional_t<class_value<T>, bare<T>&, T>;
template<class T> argument<T> read(uint32_t*& frame) {
    uint32_t* at = frame;
    frame += slots<T>;
    if constexpr (std::is_reference_v<T>) return *reinterpret_cast<std::remove_reference_t<T>*>(*at);
    else if constexpr (std::is_pointer_v<T>) return from_pointer<T>(*at);
    else if constexpr (class_value<T>) return *reinterpret_cast<bare<T>*>(at);
    else { T value; std::memcpy(&value, at, sizeof value); return value; }
}
template<class T, bool = class_value<T>> struct native_argument { using type = T; };
template<class T> struct native_argument<T, true> {
    using type = std::conditional_t<std::is_trivially_copyable_v<bare<T>>, T, bare<T>&>;
};
template<class T> using native_arg = typename native_argument<T>::type;
template<class F, bool Constructs = false> struct thunk;
template<class R, class... A, bool Constructs> struct thunk<R(*)(A...), Constructs> {
    static constexpr size_t words = (slots<A> + ... + 0) + (class_value<R> ? 1 : 0);
    template<size_t... I> static uint64_t call(uint32_t* frame, void* function, std::index_sequence<I...>) {
        void* output = nullptr;
        if constexpr (class_value<R>) output = reinterpret_cast<void*>(*frame++);
        std::tuple<argument<A>...> args{read<A>(frame)...};
        struct cleanup {
            std::tuple<argument<A>...>& args;
            ~cleanup() { (destroy<A>(std::get<I>(args)), ...); }
        } guard{args};
        crossing_scope<decltype(args), std::tuple<A...>> converted(args, true, Constructs);
        using F = R(*)(native_arg<A>...);
        F fn = reinterpret_cast<F>(function);
        if constexpr (std::is_void_v<R>) { fn(std::get<I>(args)...); converted.finish(); return 0; }
        else if constexpr (class_value<R>) {
            auto value = ::new (output) R(fn(std::get<I>(args)...));
            converted.finish(); crossing::value(*value, false);
            return reinterpret_cast<uint32_t>(output);
        } else if constexpr (std::is_reference_v<R>) {
            auto& result = fn(std::get<I>(args)...); converted.finish();
            return reinterpret_cast<uint32_t>(&result);
        } else if constexpr (std::is_floating_point_v<R>) {
            auto result = fn(std::get<I>(args)...); converted.finish(); xp_return_real(result); return 0;
        } else {
            auto result = fn(std::get<I>(args)...);
            bool success = true;
            if constexpr (std::is_same_v<R, tjs_error>) success = !TJS_FAILED(result);
            converted.finish(success);
            if constexpr (std::is_pointer_v<R>) return to_pointer(result);
            else return static_cast<uint64_t>(result);
        }
    }
    template<class T, class V> static void destroy(V& value) { if constexpr (class_value<T>) value.~bare<T>(); }
    static uint64_t invoke(uint32_t* frame, void* function) noexcept {
        try { return call(frame, function, std::index_sequence_for<A...>{}); }
        catch (...) { park_exception(); xp_fail("xpk: native call threw"); return 0; }
    }
};

enum class convention { cdecl, stdcall, thiscall };
enum class native_lifetime { none, destroy, release };
struct virtual_slot { xp_host_fn invoke; void* function; convention abi; size_t words; native_lifetime lifetime; };
struct interface_descriptor { const std::type_info* type; const virtual_slot* slots; size_t count, native_count; };
#define XPK_INTERFACE_METHODS
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_METHODS

struct native_method { const virtual_slot* slot = nullptr; bool ambiguous = false; };
struct native_methods { native_method stack, ecx; };
struct native_layout {
    const uintptr_t* vtable;
    const interface_descriptor* interface;
    std::unordered_map<uint32_t, native_methods> targets;
};
struct native_receiver { uint32_t top; const native_layout* layout; int depth; };
std::unordered_map<uint64_t, native_layout> native_layouts;
std::unordered_map<uint32_t, native_receiver> native_receivers;

const native_layout* layout_for(const uintptr_t* table, const interface_descriptor* interface) {
    uint64_t key = (uint64_t(reinterpret_cast<uint32_t>(table)) << 32) | uint32_t(interface - interface_descriptors);
    auto found = native_layouts.find(key);
    if (found != native_layouts.end()) return &found->second;
    native_layout layout{table, interface, {}};
    for (size_t k = 0; k < std::min(interface->count, interface->native_count); ++k) {
        const auto& slot = interface->slots[k];
        auto& target = layout.targets[table[k]];
        auto& method = slot.abi == convention::thiscall ? target.ecx : target.stack;
        if (method.slot) method.ambiguous = true;
        else method.slot = &slot;
    }
    return &native_layouts.emplace(key, std::move(layout)).first->second;
}
void forget_top(uint32_t top) {
    for (auto it = native_receivers.begin(); it != native_receivers.end();)
        if (it->second.top == top) it = native_receivers.erase(it);
        else ++it;
}
void forget_native(void* object) {
    std::unique_lock lock(registry_mutex);
    auto found = native_receivers.find(reinterpret_cast<uint32_t>(object));
    if (found != native_receivers.end()) forget_top(found->second.top);
}
void register_interfaces(const __cxxabiv1::__class_type_info* type, char* object, uint32_t top, int depth) {
    for (const auto& interface : interface_descriptors) if (interface.type == type) {
        uint32_t address = reinterpret_cast<uint32_t>(object);
        auto found = native_receivers.find(address);
        if (found != native_receivers.end() && found->second.top != top) {
            forget_top(found->second.top);
            found = native_receivers.end();
        }
        if (found != native_receivers.end() && found->second.depth == depth && found->second.layout->interface != &interface)
            throw std::runtime_error("xpk: ambiguous native interface provenance");
        if (found == native_receivers.end() || depth < found->second.depth)
            native_receivers.insert_or_assign(address, native_receiver{top, layout_for(*reinterpret_cast<const uintptr_t* const*>(object), &interface), depth});
    }
    if (auto single = dynamic_cast<const __cxxabiv1::__si_class_type_info*>(type))
        register_interfaces(single->__base_type, object, top, depth + 1);
    else if (auto multiple = dynamic_cast<const __cxxabiv1::__vmi_class_type_info*>(type)) {
        for (unsigned i = 0; i < multiple->__base_count; ++i) {
            const auto& base = multiple->__base_info[i];
            if (!base.__is_public_p()) continue;
            ptrdiff_t offset = base.__offset();
            if (base.__is_virtual_p()) offset = *reinterpret_cast<const ptrdiff_t*>(*reinterpret_cast<const char* const*>(object) + offset);
            register_interfaces(base.__base_type, object + offset, top, depth + 1);
        }
    }
}
void register_native(void* object) {
    auto table = *reinterpret_cast<const uintptr_t* const*>(object);
    {
        std::shared_lock lock(registry_mutex);
        auto found = native_receivers.find(reinterpret_cast<uint32_t>(object));
        if (found != native_receivers.end() && found->second.layout->vtable == table) return;
    }
    std::unique_lock lock(registry_mutex);
    auto found = native_receivers.find(reinterpret_cast<uint32_t>(object));
    if (found != native_receivers.end() && found->second.layout->vtable == table) return;
    if (found != native_receivers.end()) forget_top(found->second.top);
    auto top = static_cast<char*>(object) + static_cast<ptrdiff_t>(table[-2]);
    uint32_t address = reinterpret_cast<uint32_t>(top);
    forget_top(address);
    auto type = reinterpret_cast<const __cxxabiv1::__class_type_info*>(table[-1]);
    try {
        register_interfaces(type, top, address, 0);
        if (native_receivers.find(reinterpret_cast<uint32_t>(object)) == native_receivers.end())
            throw std::runtime_error("xpk: typed native pointer has no generated interface provenance");
    } catch (...) { forget_top(address); throw; }
}
native_method native_candidate(uint32_t receiver, uint32_t target, bool ecx) {
    auto found = native_receivers.find(receiver);
    if (found == native_receivers.end()) return {};
    const auto& targets = found->second.layout->targets;
    auto method = targets.find(target);
    if (method == targets.end()) return {};
    return ecx ? method->second.ecx : method->second.stack;
}
int foreign_dispatch(uint32_t target, uint32_t* args, uint64_t* result) noexcept {
    try {
        uint32_t receiver = xp_guest_ecx();
        std::shared_lock lock(registry_mutex);
        auto stack = native_candidate(args[0], target, false);
        auto ecx = native_candidate(receiver, target, true);
        if (stack.ambiguous || ecx.ambiguous || (stack.slot && ecx.slot))
            throw std::runtime_error("xpk: ambiguous native call provenance");
        const auto* selected = ecx.slot ? ecx.slot : stack.slot;
        if (!selected) throw std::runtime_error("xpk: foreign call has no matching typed native provenance");
        const auto method = *selected;
        uint32_t self = ecx.slot ? receiver : args[0];
        lock.unlock();
        if (method.lifetime == native_lifetime::destroy) forget_native(reinterpret_cast<void*>(self));
        if (ecx.slot) {
            std::array<uint32_t, native_frame_words + 1> frame;
            frame[0] = self;
            std::memcpy(frame.data() + 1, args, method.words * 4);
            *result = method.invoke(frame.data(), method.function);
        } else *result = method.invoke(args, method.function);
        if (method.lifetime == native_lifetime::release && !pending && static_cast<uint32_t>(*result) == 0)
            forget_native(reinterpret_cast<void*>(self));
        return method.abi == convention::cdecl ? 0 : method.words + (ecx.slot ? 0 : 1);
    } catch (const std::exception& error) { park_exception(); xp_fail(error.what()); return -1; }
    catch (...) { park_exception(); xp_fail("xpk: native virtual call failed"); return -1; }
}

struct export_descriptor { const char* name; xp_host_fn invoke; size_t words; };
template<class F> struct signature;
template<class R, class... A> struct signature<R(*)(A...)> {
    static constexpr bool supported = ((!callback<bare<A>> || callback_supported<bare<A>>::value) && ...) && (!callback<R> || callback_supported<R>::value);
    template<bool Constructs> static constexpr xp_host_fn get() {
        if constexpr (supported) return &thunk<R(*)(A...), Constructs>::invoke;
        else return nullptr;
    }
};
constexpr bool constructor(const char* name) {
    size_t end = 0; while (name[end] && name[end] != '(') ++end;
    size_t method = end;
    while (method >= 2 && !(name[method - 2] == ':' && name[method - 1] == ':')) --method;
    if (method < 2) return false;
    size_t class_end = method - 2, start = class_end;
    auto identifier = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    while (start && identifier(name[start - 1])) --start;
    if (end - method != class_end - start) return false;
    for (size_t i = 0; i < end - method; ++i) if (name[method + i] != name[start + i]) return false;
    return true;
}
constexpr export_descriptor export_descriptors[] = {
#define XPK_EXPORT(name, R, A) {name, signature<R(*) A>::get<constructor(name)>(), thunk<R(*) A>::words},
#ifdef XPK_EXPORT_HEADER
#define XPK_REJECTED(name, R, A, reason, types) XPK_EXPORT(name, R, A)
#else
#define XPK_REJECTED(name, R, A, reason, types) {name, nullptr, 0},
#endif
#include "xpk_tables.inc"
#undef XPK_EXPORT
#undef XPK_REJECTED
};
std::unordered_map<std::string_view, uint32_t> exports;
constexpr size_t export_name_capacity = [] {
    size_t maximum = 0;
    for (auto& item : export_descriptors) {
        size_t n = 0; while (item.name[n]) ++n;
        if (n > maximum) maximum = n;
    }
    return maximum + 1;
}();
template<class C> uint64_t query_functions(uint32_t* args, void*) noexcept {
    try {
        auto names = reinterpret_cast<const C* const*>(args[1]);
        auto output = reinterpret_cast<uint32_t*>(args[2]);
        uint32_t count = args[3];
        if (count && (!names || !output)) throw std::invalid_argument("xpk: null exporter query arrays");
        bool complete = true;
        for (uint32_t i = 0; i < count; ++i) {
            if (!names[i]) throw std::invalid_argument("xpk: null exporter query name");
            std::array<char, export_name_capacity> name;
            size_t length = 0;
            bool too_long = false;
            for (auto p = names[i]; *p; ++p) {
                if (*p > 127) throw std::invalid_argument("xpk: non-ASCII export signature");
                if (length + 1 == name.size()) too_long = true;
                else name[length++] = static_cast<char>(*p);
            }
            std::shared_lock lock(registry_mutex);
            auto found = too_long ? exports.end() : exports.find(std::string_view(name.data(), length));
            output[i] = found == exports.end() ? 0 : found->second;
            complete = complete && output[i] != 0;
        }
        return complete;
    } catch (...) { park_exception(); xp_fail("xpk: export query failed"); return 0; }
}

std::string type_key(const char* type) {
    if (!type) throw std::invalid_argument("xpk: null type spelling");
    std::string key;
    for (; *type; ++type) if (*type != ' ' && *type != '\t') key += *type;
    return key;
}
template<class T> void* callback_host(uint32_t value, size_t words) {
    if constexpr (callback<T>) return reinterpret_cast<void*>(callback_bridge<T>::wrap(value, words));
    else throw std::runtime_error("xpk: type is not a callback");
}
template<class T> uint32_t callback_guest(void* value) {
    if constexpr (callback<T>) return to_pointer(reinterpret_cast<T>(value));
    else throw std::runtime_error("xpk: type is not a callback");
}
}

void xpk_init() { xp_foreign(foreign_dispatch); }
void xpk_add_export(const char* name, void* function) {
    if (!name || !function) throw std::invalid_argument("xpk: null export signature or function");
    for (const auto& item : export_descriptors) if (!std::strcmp(item.name, name)) {
        if (!item.invoke) throw std::runtime_error(std::string("xpk: unsupported export: ") + name);
        auto address = xp_host(item.name, item.invoke, function, item.words, XP_STDCALL);
        std::unique_lock lock(registry_mutex);
        exports[item.name] = address;
        return;
    }
    throw std::invalid_argument(std::string("xpk: unknown export signature: ") + name);
}
uint32_t xpk_exporter() {
    xpk_init();
    static uint32_t table[] = {xp_host("QueryFunctions", query_functions<tjs_char>, nullptr, 4, XP_CDECL),
                               xp_host("QueryFunctionsByNarrowString", query_functions<char>, nullptr, 4, XP_CDECL)};
    static uint32_t object = reinterpret_cast<uint32_t>(table);
    return reinterpret_cast<uint32_t>(&object);
}
int32_t xpk_link(const xp_module* module) {
    if (!module) throw std::invalid_argument("xpk: null module");
    uint32_t address = xp_export(module, "V2Link");
    if (!address) throw std::runtime_error("xpk: module has no V2Link");
    uint32_t exporter = xpk_exporter();
    return static_cast<int32_t>(guest_frame(address, 0, &exporter, 1));
}

void xpk_set_rethrow_hook(void (*hook)()) { rethrow_hook = hook; }
void xpk_rethrow() {
    auto error = pending;
    if (!xp_call_depth()) pending = {};
    if (error) std::rethrow_exception(error);
}
size_t xpk_proxy_count() { std::shared_lock lock(registry_mutex); return proxies.size(); }
bool xpk_converts(const char* type) {
    auto key = type_key(type);
#define XPK_INTERFACE_REGISTRY
#define XPK_INTERFACE_ENTRY(name, I) if (key == name "*" || key == "const" name "*") return true;
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_ENTRY
#undef XPK_INTERFACE_REGISTRY
#define XPK_CALLBACK(name, T, words) if (key == name) return true;
#define XPK_CALLBACK_MISSING(name, reason) if (key == name) return true;
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
#undef XPK_CALLBACK_MISSING
    return false;
}
void* xpk_to_host(const char* type, uint32_t value) {
    if (!value) return nullptr;
    auto key = type_key(type);
#define XPK_INTERFACE_REGISTRY
#define XPK_INTERFACE_ENTRY(name, I) if (key == name "*" || key == "const" name "*") return from_pointer<I*>(value);
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_ENTRY
#undef XPK_INTERFACE_REGISTRY
#define XPK_CALLBACK(name, T, words) if (key == name) return xp_is_guest_code(value) ? callback_host<T>(value, words) : reinterpret_cast<void*>(value);
#define XPK_CALLBACK_MISSING(name, reason) if (key == name && xp_is_guest_code(value)) throw std::runtime_error("xpk: " name ": " reason);
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
#undef XPK_CALLBACK_MISSING
    return reinterpret_cast<void*>(value);
}
uint32_t xpk_to_guest(const char* type, void* value) {
    if (!value) return 0;
    {
        std::shared_lock lock(registry_mutex);
        auto found = reverse_proxies.find(value);
        if (found != reverse_proxies.end()) return found->second->guest;
    }
    auto key = type_key(type);
#define XPK_INTERFACE_REGISTRY
#define XPK_INTERFACE_ENTRY(name, I) if (key == name "*" || key == "const" name "*") return to_pointer(reinterpret_cast<I*>(value));
#include XPK_INTERFACE_TABLE
#undef XPK_INTERFACE_ENTRY
#undef XPK_INTERFACE_REGISTRY
#define XPK_CALLBACK(name, T, words) if (key == name) return callback_guest<T>(value);
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
    return reinterpret_cast<uint32_t>(value);
}
void xpk_variant(void* value, bool into_host) {
    crossing::variant(static_cast<tTJSVariant*>(value), into_host);
}
void xpk_closure(void* value, bool into_host) {
    crossing::closure(static_cast<tTJSVariantClosure_S*>(value), into_host);
}
void xpk_variant_array(void** values, size_t count, bool into_host) {
    for (size_t i = 0; i < count; ++i) xpk_variant(values[i], into_host);
}
