#include "xpk.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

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
#include "transhandler.h"

using namespace TJS;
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
template<class T> using bare = std::remove_cv_t<std::remove_reference_t<T>>;
template<class T> constexpr bool callback = std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>;
template<class T> constexpr bool class_value = std::is_class_v<bare<T>> && !std::is_reference_v<T>;
template<class T> constexpr size_t slot_count() {
    if constexpr (std::is_reference_v<T> || std::is_pointer_v<T>) return 1;
    else return (sizeof(T) + 3) / 4;
}
template<class T> constexpr size_t slots = slot_count<T>();
thread_local std::exception_ptr pending;
void (*rethrow_hook)() = nullptr;
template<class T> struct interface_type { static constexpr int id = -1; };
template<class T> struct proxy;
#define XPK_INTERFACE_DECLS
#include "xpk_interfaces.inc"
#undef XPK_INTERFACE_DECLS
struct proxy_state {
    uint32_t guest;
    int interface;
    void* native;
    void (*dispose)(proxy_state*);
    uint32_t references = 0;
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
void retire_proxy(proxy_state* state) { detach_proxy(state); state->dispose(state); }
template<class I> I* create_proxy(uint32_t guest) {
    proxy_key key{guest, interface_type<I>::id};
    auto found = proxies.find(key);
    if (found != proxies.end()) return static_cast<I*>(found->second->native);
    auto object = std::make_unique<proxy<I>>(guest);
    object->retired = true;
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
    if constexpr (callback<T>) return xp_is_guest_code(address) ? callback_bridge<T>::wrap(address) : reinterpret_cast<T>(address);
    else {
        using I = std::remove_cv_t<std::remove_pointer_t<T>>;
        if constexpr (interface_type<I>::id >= 0) {
            if (address && xp_is_guest_code(**reinterpret_cast<const uint32_t* const*>(address)))
                return create_proxy<I>(address);
        }
        return reinterpret_cast<T>(address);
    }
}
template<class T> uint32_t to_pointer(T value) {
    if constexpr (callback<T>) {
        if (auto guest = callback_bridge<T>::unwrap(value)) return guest;
    } else {
        auto found = reverse_proxies.find(const_cast<void*>(static_cast<const void*>(value)));
        if (found != reverse_proxies.end()) return found->second->guest;
    }
    return reinterpret_cast<uint32_t>(value);
}
void transition_handler(iTVPBaseTransHandler*& output, const tTVPTransUpdateType* type);
struct crossing {
    bool host;
    bool finished = false;
    std::vector<std::function<void()>> undo;
    std::vector<std::function<void()>> outputs;
    explicit crossing(bool into_host) : host(into_host) {}
    void closure(tTJSVariantClosure_S* value, bool into_host) {
        if (!value) return;
        if (into_host) {
            value->Object = from_pointer<iTJSDispatch2*>(reinterpret_cast<uint32_t>(value->Object));
            value->ObjThis = from_pointer<iTJSDispatch2*>(reinterpret_cast<uint32_t>(value->ObjThis));
        } else {
            value->Object = reinterpret_cast<iTJSDispatch2*>(to_pointer(value->Object));
            value->ObjThis = reinterpret_cast<iTJSDispatch2*>(to_pointer(value->ObjThis));
        }
    }
    void variant(tTJSVariant* value, bool into_host) {
        if (value) {
            auto data = reinterpret_cast<tTJSVariant_S*>(value);
            if (data->vt == tvtObject) closure(&data->Object, into_host);
        }
    }
    template<class T> void value(T& item, bool into_host, bool output = false) {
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
    template<class T> void argument(T& item, bool input = false) {
        using U = bare<T>;
        constexpr bool destination = std::is_pointer_v<U> &&
            !std::is_const_v<std::remove_pointer_t<U>> &&
            (std::is_same_v<U, tTJSVariant*> || std::is_same_v<U, tTJSVariantClosure*> ||
             std::is_pointer_v<std::remove_pointer_t<U>>);
        if constexpr (destination) {
            if (!input) { outputs.emplace_back([this, &item] { value(item, !host, true); }); return; }
        }
        value(item, host);
        undo.emplace_back([this, &item] { value(item, !host, true); });
    }
    template<size_t I, class Tuple> void tuple_argument(Tuple& args) {
        auto& item = std::get<I>(args);
        if constexpr (std::is_same_v<bare<decltype(item)>, tTJSVariant**> && I > 0) {
            using Previous = bare<decltype(std::get<I - 1>(args))>;
            if constexpr (std::is_integral_v<Previous>) {
                auto count = std::get<I - 1>(args);
                for (decltype(count) i = 0; i < count; ++i) argument(item[i], true);
            }
        } else {
            if constexpr (std::is_same_v<bare<decltype(item)>, iTVPBaseTransHandler**>) {
                if (!host) {
                    auto update = std::get<tTVPTransUpdateType*&>(args);
                    outputs.emplace_back([item, update] {
                        if (item && *item) transition_handler(*item, update);
                    });
                    return;
                }
            }
            if constexpr (std::is_same_v<bare<decltype(item)>, iTJSNativeInstance**>) {
                bool first = true, registration = false;
                std::apply([&](auto&... values) {
                    auto flag = [&](auto& value) {
                        if constexpr (std::is_integral_v<bare<decltype(value)>>)
                            if (first) { registration = value == TJS_NIS_REGISTER; first = false; }
                    };
                    (flag(values), ...);
                }, args);
                if (registration) { value(item, host, true); argument(item, true); return; }
            }
            argument(item);
        }
    }
    template<class Tuple, size_t... I> void arguments(Tuple& args, std::index_sequence<I...>) { (tuple_argument<I>(args), ...); }
    void finish(bool success = true) { if (!finished) { finished = true; for (auto it = undo.rbegin(); it != undo.rend(); ++it) (*it)(); if (success) for (auto& output : outputs) output(); } }
    ~crossing() { if (!finished) try { finish(false); } catch (...) { pending = std::current_exception(); xp_fail("xpk: object conversion failed"); } }
};

uint64_t guest_frame(uint32_t address, uint32_t ecx, const uint32_t* words, size_t count) {
    uint64_t result = 0;
    int ok = xp_call_ex(address, ecx, &result, count, words);
    if (!ok) {
        if (rethrow_hook) rethrow_hook();
        throw std::runtime_error(std::string("xpk: ") + xp_last_failure());
    }
    return result;
}

template<class T> void write(uint32_t*& frame, T& value) {
    if constexpr (std::is_reference_v<T>) *frame = reinterpret_cast<uint32_t>(&value);
    else if constexpr (std::is_pointer_v<T>) *frame = to_pointer(value);
    else std::memcpy(frame, &value, sizeof value);
    frame += slots<T>;
}
template<class R, class... A> R proxy_call(proxy_state* state, size_t slot, bool thiscall, A... args) {
    auto values = std::tie(args...);
    crossing converted(false);
    converted.arguments(values, std::index_sequence_for<A...>{});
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
        converted.value(*value, true);
        R copy(*value); value->~R(); return copy;
    } else if constexpr (std::is_same_v<R, bool>) return static_cast<uint8_t>(result) != 0;
    else if constexpr (!std::is_void_v<R>) return static_cast<R>(result);
}

void proxy_lifetime(proxy_state* state, const char* method, uint32_t result, bool local) {
    if (!std::strcmp(method, "AddRef")) ++state->references;
    else if (!std::strcmp(method, "Destruct") ||
             (local ? (!state->references || --state->references == 0) : result == 0))
        retire_proxy(state);
}
void proxy_destruct(proxy_state* state, int destructor) noexcept {
    if (state->retired) return;
    detach_proxy(state);
    if (destructor < 0) return;
    try {
        auto table = *reinterpret_cast<const uint32_t* const*>(state->guest);
        uint32_t flags = 1;
        guest_frame(table[destructor], state->guest, &flags, 1);
    } catch (...) { pending = std::current_exception(); xp_fail("xpk: guest deleting destructor failed"); }
}

template<class R, class... A> struct callback_bridge<R(*)(A...)> {
    using F = R(*)(A...);
    struct context { uint32_t guest; size_t words; F function; };
    inline static std::unordered_map<uint32_t, context> guests;
    inline static std::unordered_map<F, uint32_t> reverse;
    // Trampolines share current: xpk assumes single-threaded use, including reentrant callbacks.
    inline static context* volatile current;
    static R call(A... args) {
        context* selected = current;
        auto values = std::tie(args...);
        crossing converted(false);
        converted.arguments(values, std::index_sequence_for<A...>{});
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
    inline static const F entry = &call;
    static F emit(context* value) {
#if defined(__arm__)
        const uint32_t code[] = {
            0xe52d0004, 0xe59f000c, 0xe59fc00c, 0xe580c000, 0xe49d0004, 0xe59ff004,
            reinterpret_cast<uint32_t>(&current), reinterpret_cast<uint32_t>(value),
            reinterpret_cast<uint32_t>(entry)
        };
#elif defined(__i386__)
        uint8_t code[] = {0xc7,0x05,0,0,0,0,0,0,0,0,0xff,0x25,0,0,0,0};
        uint32_t destination = reinterpret_cast<uint32_t>(&current);
        uint32_t source = reinterpret_cast<uint32_t>(value);
        uint32_t target = reinterpret_cast<uint32_t>(&entry);
        std::memcpy(code + 2, &destination, 4);
        std::memcpy(code + 6, &source, 4);
        std::memcpy(code + 12, &target, 4);
#else
#error Unsupported host callback architecture
#endif
        auto function = reinterpret_cast<F>(xp_host_code(code, sizeof code));
        if (!function) throw std::bad_alloc();
        return function;
    }
    static F wrap(uint32_t address, size_t words = (slots<A> + ... + 0)) {
        if (!address) return nullptr;
        auto [it, inserted] = guests.try_emplace(address, context{address, words, nullptr});
        if (inserted) {
            try {
                it->second.function = emit(&it->second);
                reverse.emplace(it->second.function, address);
            } catch (...) { guests.erase(it); throw; }
        }
        return it->second.function;
    }
    static uint32_t unwrap(F function) {
        auto it = reverse.find(function);
        return it == reverse.end() ? 0 : it->second;
    }
};

#define XPK_INTERFACE_PROXIES
#include "xpk_interfaces.inc"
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

void xpk_set_rethrow_hook(void (*hook)()) { rethrow_hook = hook; }
void xpk_rethrow() { if (auto error = std::exchange(pending, {})) std::rethrow_exception(error); }
size_t xpk_proxy_count() { return proxies.size(); }
bool xpk_converts(const char* type) {
    auto key = type_key(type);
#define XPK_INTERFACE_REGISTRY
#define XPK_INTERFACE_ENTRY(name, I) if (key == name "*" || key == "const" name "*") return true;
#include "xpk_interfaces.inc"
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
#include "xpk_interfaces.inc"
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
    auto found = reverse_proxies.find(value);
    if (found != reverse_proxies.end()) return found->second->guest;
    auto key = type_key(type);
#define XPK_CALLBACK(name, T, words) if (key == name) return callback_guest<T>(value);
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
    return reinterpret_cast<uint32_t>(value);
}
void xpk_variant(void* value, bool into_host) {
    crossing conversion(into_host); conversion.variant(static_cast<tTJSVariant*>(value), into_host);
}
void xpk_closure(void* value, bool into_host) {
    crossing conversion(into_host); conversion.closure(static_cast<tTJSVariantClosure_S*>(value), into_host);
}
void xpk_variant_array(void** values, size_t count, bool into_host) {
    for (size_t i = 0; i < count; ++i) xpk_variant(values[i], into_host);
}
