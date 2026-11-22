// Test-only guest-to-host marshaller, standing in for the real engine's string marshaller.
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
#include <cxxabi.h>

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
#include "transhandler.h"

using namespace TJS;
#ifndef _WIN32
using HWND = void*;
#endif
struct IDirect3D9;
struct IDirectSound;
struct IStream;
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

void xpk_init();
void xpk_add_export(const char*, void*);
uint32_t xpk_exporter();
int32_t xpk_link(const xp_module*);
namespace {
template<class T> using bare = std::remove_cv_t<std::remove_reference_t<T>>;
template<class T> constexpr bool callback = std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>;
template<class T, class = void> struct polymorphic : std::false_type {};
template<class T> struct polymorphic<T, std::void_t<decltype(sizeof(T))>> : std::is_polymorphic<T> {};
template<> struct polymorphic<IStream> : std::true_type {};
template<> struct polymorphic<IDirectSound> : std::true_type {};
template<> struct polymorphic<IDirect3D9> : std::true_type {};
template<> struct polymorphic<tTJSNI_BaseLayer> : std::true_type {};
template<class T> constexpr bool interface_pointer = std::is_pointer_v<T> && polymorphic<std::remove_cv_t<std::remove_pointer_t<T>>>::value;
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
    callback_result<R>() &&
    ((!class_value<A> && (scalar<bare<A>> || std::is_reference_v<A> || std::is_floating_point_v<A>)) && ...)> {};
template<class T> constexpr bool supported_arg = callback<bare<T>> ? callback_supported<bare<T>>::value :
    (scalar<bare<T>> || std::is_reference_v<T> || std::is_floating_point_v<T> || class_value<T>);

thread_local std::exception_ptr pending;
thread_local uint32_t popped_words;
thread_local bool constructor_destination = false;
void test_return_pop(uint32_t bytes) { popped_words = bytes / 4; }
using handler = uint64_t(*)(void*, uint32_t*);
struct target { void* function; handler invoke; bool constructs = false; };
std::unordered_map<uint32_t, target> targets;
std::unordered_map<std::string, uint32_t> exports;
std::unordered_map<uint32_t, uintptr_t> native_objects;

template<class T> struct interface_type { static constexpr int id = -1; };
template<class T> struct proxy;
#define XPK_INTERFACE_DECLS
#include "xpk_interfaces.inc"
#undef XPK_INTERFACE_DECLS

void remember_native(const void* object) {
    if (object) {
        auto table = *reinterpret_cast<const ptrdiff_t* const*>(object);
        native_objects[reinterpret_cast<uint32_t>(object)] = reinterpret_cast<uintptr_t>(object) + table[-2];
    }
}
void forget_native(const void* object) {
    auto found = native_objects.find(reinterpret_cast<uint32_t>(object));
    if (found == native_objects.end()) return;
    auto top = found->second;
    for (auto it = native_objects.begin(); it != native_objects.end();)
        if (it->second == top) it = native_objects.erase(it); else ++it;
}

template<class T> T interface_argument(T value) {
    using I = std::remove_cv_t<std::remove_pointer_t<T>>;
    if constexpr (interface_type<I>::id >= 0)
        return reinterpret_cast<T>(xpk_to_host(interface_type<I>::name, reinterpret_cast<uint32_t>(value)));
    return value;
}
uint32_t stream_for_guest(tTJSBinaryStream* value);
template<class T> uint32_t interface_result(T value) {
    using I = std::remove_cv_t<std::remove_pointer_t<T>>;
    if constexpr (std::is_same_v<I, tTJSBinaryStream>) {
        if (value && !xp_is_guest_code(**reinterpret_cast<const uint32_t* const*>(value))) return stream_for_guest(const_cast<I*>(value));
    }
    if constexpr (interface_type<I>::id >= 0) {
        auto guest = xpk_to_guest(interface_type<I>::name, const_cast<I*>(value));
        if (value && guest == reinterpret_cast<uint32_t>(value) && !xp_is_guest_code(**reinterpret_cast<const uint32_t* const*>(value))) remember_native(value);
        return guest;
    }
    if constexpr (polymorphic<I>::value) {
#define XPK_INTERFACE_BASES
#define XPK_INTERFACE_BASE(Base) if constexpr (std::is_convertible_v<I*, Base*>) remember_native(static_cast<const Base*>(value));
#include "xpk_interfaces.inc"
#undef XPK_INTERFACE_BASE
#undef XPK_INTERFACE_BASES
    }
    return reinterpret_cast<uint32_t>(value);
}
template<class F, bool Stdcall> struct thunk;
template<class F> struct pool;

template<class F, bool Stdcall> void bind(F function) {
    uint32_t address = reinterpret_cast<uint32_t>(function);
    target value{reinterpret_cast<void*>(function), &thunk<F, Stdcall>::invoke};
    auto inserted = targets.emplace(address, value);
    if (!inserted.second && inserted.first->second.invoke != value.invoke)
        throw std::runtime_error("xpk: one native address has incompatible export signatures");
}

template<class T> T from_pointer(uint32_t address) {
    if constexpr (callback<T>) {
#define XPK_CALLBACK(name, C, words) if constexpr (std::is_same_v<T, C>) return reinterpret_cast<T>(xpk_to_host(name, address));
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
        return reinterpret_cast<T>(address);
    }
    else return interface_argument(reinterpret_cast<T>(address));
}
template<class T> uint32_t to_pointer(T value) {
    if constexpr (callback<T>) {
#define XPK_CALLBACK(name, C, words) if constexpr (std::is_same_v<T, C>) return xpk_to_guest(name, reinterpret_cast<void*>(value));
#include "xpk_callbacks.inc"
#undef XPK_CALLBACK
        return reinterpret_cast<uint32_t>(value);
    } else return interface_result(value);
}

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

template<class T> using argument = std::conditional_t<class_value<T>, bare<T>&, T>;
template<class T> argument<T> read(uint32_t*& frame) {
    uint32_t* at = frame;
    frame += slots<T>;
    if constexpr (std::is_reference_v<T>) return *reinterpret_cast<std::remove_reference_t<T>*>(*at);
    else if constexpr (std::is_pointer_v<T>) return from_pointer<T>(*at);
    else if constexpr (class_value<T>) return *reinterpret_cast<bare<T>*>(at);
    else { T value; std::memcpy(&value, at, sizeof value); return value; }
}

template<size_t... I> uint32_t guest_call(uint32_t address, const uint32_t* words, std::index_sequence<I...>) {
    auto saved = std::exchange(pending, {});
    uint32_t result = 0;
    int ok = xp_call(address, &result, sizeof...(I), words[I]...);
    auto exception = std::exchange(pending, saved);
    if (exception) std::rethrow_exception(exception);
    if (!ok) throw std::runtime_error(std::string("xpk: ") + xp_last_failure());
    return result;
}

template<class T> void write(uint32_t*& frame, T& value) {
    if constexpr (std::is_reference_v<T>) *frame = reinterpret_cast<uint32_t>(&value);
    else if constexpr (std::is_pointer_v<T>) *frame = to_pointer(value);
    else std::memcpy(frame, &value, sizeof value);
    frame += slots<T>;
}

template<class T, bool = class_value<T>> struct native_argument { using type = T; };
template<class T> struct native_argument<T, true> {
    using type = std::conditional_t<std::is_trivially_copyable_v<bare<T>>, T, bare<T>&>;
};
template<class T> using native_arg = typename native_argument<T>::type;
template<class R, class... A, bool Stdcall> struct thunk<R(*)(A...), Stdcall> {
    template<size_t... I> static uint64_t call(void* function, uint32_t* frame, std::index_sequence<I...>) {
        void* output = nullptr;
        if constexpr (class_value<R>) output = reinterpret_cast<void*>(*frame++);
        std::tuple<argument<A>...> args{read<A>(frame)...};
        struct cleanup {
            std::tuple<argument<A>...>& args;
            ~cleanup() { (destroy<A>(std::get<I>(args)), ...); }
        } guard{args};
        crossing converted(true);
        auto convert = [&](auto index) {
            constexpr size_t i = decltype(index)::value;
            using T = std::tuple_element_t<i, std::tuple<A...>>;
            if constexpr (class_value<T>) converted.value(std::get<i>(args), true);
            else {
                if constexpr (i == 0 && std::is_same_v<bare<T>, tTJSVariant*>) converted.argument(std::get<i>(args), !constructor_destination);
                else converted.tuple_argument<i>(args);
            }
        };
        (convert(std::integral_constant<size_t, I>{}), ...);
        using F = R(*)(native_arg<A>...);
        F fn = reinterpret_cast<F>(function);
        if constexpr (std::is_void_v<R>) { fn(std::get<I>(args)...); converted.finish(); return 0; }
        else if constexpr (class_value<R>) {
            auto value = ::new (output) R(fn(std::get<I>(args)...));
            converted.finish();
            converted.value(*value, false);
            return reinterpret_cast<uint32_t>(output);
        }
        else if constexpr (std::is_reference_v<R>) { auto& result = fn(std::get<I>(args)...); converted.finish(); return reinterpret_cast<uint32_t>(&result); }
        else if constexpr (std::is_floating_point_v<R>) { auto result = fn(std::get<I>(args)...); converted.finish(); xp_return_real(result); return 0; }
        else {
            auto result = fn(std::get<I>(args)...);
            bool success = true;
            if constexpr (std::is_same_v<R, tjs_error>) success = !TJS_FAILED(result);
            converted.finish(success);
            if constexpr (std::is_pointer_v<R>) return to_pointer(result);
            else return static_cast<uint64_t>(result);
        }
    }
    template<class T, class V> static void destroy(V& value) { if constexpr (class_value<T>) value.~bare<T>(); }
    static uint64_t invoke(void* function, uint32_t* frame) noexcept {
        try {
            auto result = call(function, frame, std::index_sequence_for<A...>{});
            test_return_pop(Stdcall ? 4 * ((slots<A> + ... + 0) + (class_value<R> ? 1 : 0)) : 0);
            return result;
        } catch (...) { pending = std::current_exception(); xp_fail("xpk: native export threw"); return 0; }
    }
};

template<class F> struct signature;
template<class R, class... A> struct signature<R(*)(A...)> {
    static constexpr bool supported = (supported_arg<A> && ...) && (!callback<R> || callback_supported<R>::value);
    static handler get() {
        if constexpr (supported) return &thunk<R(*)(A...), true>::invoke;
        else return nullptr;
    }
};

uint64_t guest_frame(uint32_t address, uint32_t ecx, const uint32_t* words, size_t count) {
    auto saved = std::exchange(pending, {});
    uint64_t result = 0;
    int ok = xp_call_ex(address, ecx, &result, count, words);
    auto exception = std::exchange(pending, saved);
    if (exception) std::rethrow_exception(exception);
    if (!ok) throw std::runtime_error(std::string("xpk: ") + xp_last_failure());
    return result;
}

struct virtual_slot { handler invoke; void* function; bool thiscall; size_t words; const char* name; bool local_refs; };
struct interface_descriptor {
    const char* name;
    const virtual_slot* slots;
    size_t count, native_count;
};
#define XPK_INTERFACE_METHODS
#include "xpk_interfaces.inc"
#undef XPK_INTERFACE_METHODS

struct stream_bridge { uint32_t* table; tTJSBinaryStream* native; };
struct stream_method { stream_bridge* self; const virtual_slot* slot; };
uint64_t call_stream(uint32_t* args, void* context) {
    auto method = static_cast<stream_method*>(context);
    std::vector<uint32_t> frame{reinterpret_cast<uint32_t>(method->self->native)};
    frame.insert(frame.end(), args + 1, args + 1 + method->slot->words);
    return method->slot->invoke(method->slot->function, frame.data());
}
uint32_t stream_for_guest(tTJSBinaryStream* value) {
    const auto& descriptor = interface_descriptors[interface_type<tTJSBinaryStream>::id];
    auto bridge = new stream_bridge{new uint32_t[descriptor.count], value};
    for (size_t i = 0; i < descriptor.count; ++i) {
        const auto& slot = descriptor.slots[i];
        auto target = xp_host(slot.name, call_stream, new stream_method{bridge, &slot}, slot.words + 1, slot.thiscall ? XP_STDCALL : XP_CDECL);
        if (slot.thiscall) {
            auto code = static_cast<uint8_t*>(xp_alloc(10));
            const uint8_t prefix[] = {0x58, 0x51, 0x50, 0xb8};
            std::memcpy(code, prefix, 4); std::memcpy(code + 4, &target, 4);
            code[8] = 0xff; code[9] = 0xe0;
            xp_code(code, 10); target = reinterpret_cast<uint32_t>(code);
        }
        bridge->table[i] = target;
    }
    return reinterpret_cast<uint32_t>(bridge);
}

void find_interface(const __cxxabiv1::__class_type_info* type, char* object, char* wanted,
                    int depth, int& best_depth, const interface_descriptor*& found) {
    if (object == wanted) for (const auto& item : interface_descriptors) {
        if (!std::strcmp(item.name, type->name()) && depth <= best_depth) {
            if (depth == best_depth && found != &item) throw std::runtime_error("xpk: ambiguous native interface");
            best_depth = depth; found = &item;
        }
    }
    if (auto single = dynamic_cast<const __cxxabiv1::__si_class_type_info*>(type))
        find_interface(single->__base_type, object, wanted, depth + 1, best_depth, found);
    else if (auto multiple = dynamic_cast<const __cxxabiv1::__vmi_class_type_info*>(type)) {
        for (unsigned i = 0; i < multiple->__base_count; ++i) {
            const auto& base = multiple->__base_info[i];
            ptrdiff_t offset = base.__offset();
            if (base.__is_virtual_p()) offset = *reinterpret_cast<const ptrdiff_t*>(*reinterpret_cast<const char* const*>(object) + offset);
            find_interface(base.__base_type, object + offset, wanted, depth + 1, best_depth, found);
        }
    }
}

struct virtual_key {
    uint32_t address; std::string type;
    bool operator==(const virtual_key& other) const { return address == other.address && type == other.type; }
};
struct virtual_hash { size_t operator()(const virtual_key& key) const { return key.address ^ std::hash<std::string>{}(key.type); } };
std::unordered_map<virtual_key, const virtual_slot*, virtual_hash> virtual_cache;

uint64_t dispatch_virtual(uint32_t address, uint32_t* frame) {
    if (!address) throw std::runtime_error("test marshaller: null virtual target");
    const virtual_slot* method = nullptr;
    uint32_t object = 0;
    for (bool thiscall : {false, true}) {
        if (thiscall) continue;
        uint32_t self = frame[0];
        if (!self) continue;
        auto known = native_objects.find(self);
        if (known == native_objects.end()) {
            remember_native(reinterpret_cast<void*>(self));
            known = native_objects.find(self);
        }
        auto table = *reinterpret_cast<const uintptr_t* const*>(self);
        auto type = reinterpret_cast<const __cxxabiv1::__class_type_info*>(table[-1]);
        const interface_descriptor* interface = nullptr;
        int depth = INT32_MAX;
        find_interface(type, reinterpret_cast<char*>(known->second), reinterpret_cast<char*>(self), 0, depth, interface);
        if (!interface) continue;
        const virtual_slot* candidate = nullptr;
        for (size_t slot = 0; slot < interface->count && slot < interface->native_count; ++slot)
            if (table[slot] == address && interface->slots[slot].thiscall == thiscall) {
                if (candidate) throw std::runtime_error("xpk: ambiguous native vtable slot");
                candidate = &interface->slots[slot];
            }
        if (!candidate) continue;
        if (method) throw std::runtime_error("xpk: ambiguous virtual this convention");
        virtual_key key{address, type->name()};
        auto cached = virtual_cache.emplace(std::move(key), candidate);
        if (!cached.second && cached.first->second != candidate) throw std::runtime_error("xpk: ambiguous cached virtual method");
        method = cached.first->second; object = self;
    }
    if (!method) throw std::runtime_error("xpk: unknown native virtual target or unregistered object");
    uint64_t result;
    if (method->thiscall) {
        std::vector<uint32_t> args{object};
        args.insert(args.end(), frame, frame + method->words);
        result = method->invoke(method->function, args.data());
        test_return_pop(method->words * 4);
    } else result = method->invoke(method->function, frame);
    return result;
}

struct descriptor { const char* name; handler invoke; const char* rejection; };
const descriptor table[] = {
#define XPK_EXPORT(name, R, A) {name, signature<R(*) A>::get(), "unsupported callback signature"},
#define XPK_REJECTED(name, R, A, reason, types) {name, nullptr, reason},
#include "xpk_tables.inc"
#undef XPK_EXPORT
#undef XPK_REJECTED
};

int dispatch(uint32_t address, uint32_t* frame, uint64_t* result) noexcept {
    popped_words = 0;
    try {
        auto found = targets.find(address);
        if (found == targets.end()) *result = dispatch_virtual(address, frame);
        else {
            bool saved = std::exchange(constructor_destination, found->second.constructs);
            *result = found->second.invoke(found->second.function, frame);
            constructor_destination = saved;
        }
        return popped_words;
    } catch (...) { pending = std::current_exception(); xp_fail("test marshaller: native call failed"); return -1; }
}

template<class C> bool query(const C** names, void** output, tjs_uint count) {
        bool complete = true;
        if (count && (!names || !output)) throw std::invalid_argument("xpk: null query arrays");
        for (uint32_t i = 0; i < count; ++i) {
            if (!names[i]) throw std::invalid_argument("xpk: null query name");
            std::string name;
            for (auto p = names[i]; *p; ++p) {
                if (*p > 127) throw std::runtime_error("xpk: non-ASCII export signature");
                name.push_back(static_cast<char>(*p));
            }
            auto found = exports.find(name);
            output[i] = found == exports.end() ? nullptr : reinterpret_cast<void*>(found->second);
            complete = complete && output[i] != nullptr;
        }
        return complete;
}
struct exporter_interface {
    virtual bool QueryFunctions(const tjs_char**, void**, tjs_uint) = 0;
    virtual bool QueryFunctionsByNarrowString(const char**, void**, tjs_uint) = 0;
};
struct exporter : exporter_interface {
    bool QueryFunctions(const tjs_char** names, void** output, tjs_uint count) override { return query(names, output, count); }
    bool QueryFunctionsByNarrowString(const char** names, void** output, tjs_uint count) override { return query(names, output, count); }
} exporter_object;
}

void xpk_init() {
    xp_foreign(dispatch);
    xpk_set_rethrow_hook([] { if (auto error = std::exchange(pending, {})) std::rethrow_exception(error); });
    remember_native(&exporter_object);
    auto table = *reinterpret_cast<void***>(&exporter_object);
    bind<bool(*)(exporter_interface*, const tjs_char**, void**, tjs_uint), false>(reinterpret_cast<bool(*)(exporter_interface*, const tjs_char**, void**, tjs_uint)>(table[0]));
    bind<bool(*)(exporter_interface*, const char**, void**, tjs_uint), false>(reinterpret_cast<bool(*)(exporter_interface*, const char**, void**, tjs_uint)>(table[1]));
}

void xpk_add_export(const char* name, void* function) {
    if (!name || !function) throw std::invalid_argument("xpk: null export signature or function");
    for (const auto& item : table) if (!std::strcmp(item.name, name)) {
        if (!item.invoke) throw std::runtime_error(std::string("xpk: ") + item.rejection + ": " + name);
        uint32_t address = reinterpret_cast<uint32_t>(function);
        auto inserted = targets.emplace(address, target{function, item.invoke, std::string(name).find("tTJSVariant::tTJSVariant(") == 0});
        if (!inserted.second && inserted.first->second.invoke != item.invoke)
            throw std::runtime_error("xpk: one native address has incompatible export signatures");
        exports[name] = address;
        return;
    }
    throw std::invalid_argument(std::string("xpk: unknown export signature: ") + name);
}

uint32_t xpk_exporter() { xpk_init(); return reinterpret_cast<uint32_t>(&exporter_object); }


int32_t xpk_link(const xp_module* module) {
    if (!module) throw std::invalid_argument("xpk: null module");
    uint32_t address = xp_export(module, "V2Link");
    if (!address) throw std::runtime_error("xpk: module has no V2Link");
    uint32_t exporter = xpk_exporter();
    return static_cast<int32_t>(guest_call(address, &exporter, std::make_index_sequence<1>{}));
}
