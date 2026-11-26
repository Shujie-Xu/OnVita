#include "tjs.h"
#include "tjsArray.h"
#include "tjsDictionary.h"
#include "tjsNative.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
#include <malloc.h>

namespace {
struct Heap {
    std::ptrdiff_t bytes = 0;
    std::ptrdiff_t blocks = 0;
    std::size_t allocations = 0;

    void allocated(void* p) {
        if (!p) return;
        bytes += malloc_usable_size(p);
        ++blocks;
        ++allocations;
    }

    void released(void* p) {
        if (!p) return;
        bytes -= malloc_usable_size(p);
        --blocks;
    }
};
Heap heap;
bool count_allocations = false;
} // namespace

extern "C" {
void* __libc_malloc(std::size_t);
void* __libc_calloc(std::size_t, std::size_t);
void* __libc_realloc(void*, std::size_t);
void __libc_free(void*);

void* malloc(std::size_t size) noexcept {
    auto* p = __libc_malloc(size);
    if (count_allocations) heap.allocated(p);
    return p;
}
void* calloc(std::size_t n, std::size_t size) noexcept {
    auto* p = __libc_calloc(n, size);
    if (count_allocations) heap.allocated(p);
    return p;
}
void* realloc(void* p, std::size_t size) noexcept {
    if (!count_allocations) return __libc_realloc(p, size);
    heap.released(p);
    auto* next = __libc_realloc(p, size);
    if (!next && size > 0) {
        heap.allocated(p);
        if (p) --heap.allocations;
    } else {
        heap.allocated(next);
    }
    return next;
}
void free(void* p) noexcept {
    if (count_allocations) heap.released(p);
    __libc_free(p);
}
}
#endif

namespace {

using namespace TJS;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Release {
    template<class T> void operator()(T* ptr) const { ptr->Release(); }
};
using Object = std::unique_ptr<iTJSDispatch2, Release>;

Object create(iTJSDispatch2* klass) {
    iTJSDispatch2* object = nullptr;
    check(klass->CreateNew(0, nullptr, nullptr, &object, 0, nullptr, klass) == TJS_S_OK,
          "instantiate class");
    return Object(object);
}

tTJSVariant get(iTJSDispatch2* object, const tjs_char* name,
              tjs_uint32 flags = TJS_MEMBERMUSTEXIST) {
    tTJSVariant result;
    check(object->PropGet(flags, name, nullptr, &result, object) == TJS_S_OK, "get member");
    return result;
}

void set(iTJSDispatch2* object, const tjs_char* name, const tTJSVariant& value,
         tjs_uint32 flags = TJS_MEMBERENSURE | TJS_IGNOREPROP) {
    check(object->PropSet(flags, name, nullptr, &value, object) == TJS_S_OK, "set member");
}

struct Members final : tTJSDispatch {
    std::map<ttstr, tjs_uint32> names;

    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char*, tjs_uint32*,
        tTJSVariant* result, tjs_int argc, tTJSVariant** argv, iTJSDispatch2*) override {
        check(argc == 2, "TJS_ENUM_NO_VALUE omitted the value");
        check(names.emplace(ttstr(argv[0]->AsStringNoAddRef()),
                            static_cast<tjs_int>(*argv[1])).second, "duplicate member");
        *result = 1;
        return TJS_S_OK;
    }
};

struct NameStorage final : tTJSDispatch {
    const tTJSVariantString* name = nullptr;

    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char*, tjs_uint32*,
        tTJSVariant* result, tjs_int, tTJSVariant** argv, iTJSDispatch2*) override {
        name = argv[0]->AsStringNoAddRef();
        *result = 1;
        return TJS_S_OK;
    }
};

const tTJSVariantString* only_name(iTJSDispatch2* object) {
    NameStorage storage;
    tTJSVariantClosure callback(&storage, nullptr);
    check(object->EnumMembers(TJS_ENUM_NO_VALUE, &callback, object) == TJS_S_OK,
          "enumerate one member");
    return storage.name;
}

void test_shared_names() {
    Object first(TJSCreateDictionaryObject());
    Object second(TJSCreateDictionaryObject());
    set(first.get(), ttstr(TJS_W("repeated key")).c_str(), 1);
    set(second.get(), ttstr(TJS_W("repeated key")).c_str(), 2);
    check(only_name(first.get()) && only_name(first.get()) == only_name(second.get()),
          "equal member names share one string");
    check(static_cast<tjs_int>(get(first.get(), TJS_W("repeated key"))) == 1 &&
          static_cast<tjs_int>(get(second.get(), TJS_W("repeated key"))) == 2,
          "shared names keep separate values");
}

void test_dictionary() {
    Object dict(TJSCreateDictionaryObject());
    tTJSVariant raw;
    check(dict->PropGet(0, TJS_W("unknown"), nullptr, &raw, dict.get()) == TJS_S_OK &&
          raw.Type() == tvtVoid, "dictionary missing key is void");
    check(dict->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("unknown"), nullptr, &raw, dict.get()) ==
          TJS_E_MEMBERNOTFOUND, "dictionary MUSTEXIST");
    set(dict.get(), TJS_W("clear"), 24);
    check(static_cast<tjs_int>(get(dict.get(), TJS_W("clear"))) == 24,
          "ensure creates a dictionary key");
}

struct NativeState final : tTJSNativeInstance {
    int value = 9;
    bool invalidated = false;
    bool finalized = false;

    void TJS_INTF_METHOD Invalidate() override {
        check(finalized, "script-visible finalize precedes native invalidation");
        invalidated = true;
    }
};

class NativeClass final : public tTJSNativeClass {
public:
    static tjs_int32 id() { return TJSRegisterNativeClass(TJS_W("NativeShape")); }

    static NativeState& state(iTJSDispatch2* object) {
        iTJSNativeInstance* state = nullptr;
        check(object->NativeInstanceSupport(TJS_NIS_GETINSTANCE, id(), &state) == TJS_S_OK,
              "native instance registered");
        return *static_cast<NativeState*>(state);
    }

    NativeClass() : tTJSNativeClass(TJS_W("NativeShape")) {
        SetClassID(id());
        RegisterNCM(TJS_W("shape"), TJSCreateNativeClassProperty(
            [](tTJSVariant* result, iTJSDispatch2* object) -> tjs_error {
                *result = state(object).value;
                return TJS_S_OK;
            },
            [](const tTJSVariant* value, iTJSDispatch2* object) -> tjs_error {
                state(object).value = static_cast<tjs_int>(*value);
                return TJS_S_OK;
            }), TJS_W("NativeShape"), nitProperty);
        RegisterNCM(TJS_W("finalize"), TJSCreateNativeClassMethod(
            [](tTJSVariant*, tjs_int, tTJSVariant**, iTJSDispatch2* object) -> tjs_error {
                state(object).finalized = true;
                return TJS_S_OK;
            }), TJS_W("NativeShape"), nitMethod);
        set(this, TJS_W("fixed"), 17, TJS_MEMBERENSURE | TJS_IGNOREPROP | TJS_HIDDENMEMBER);
        set(this, TJS_W("staticOnly"), 23, TJS_MEMBERENSURE | TJS_IGNOREPROP | TJS_STATICMEMBER);
    }

private:
    tTJSNativeInstance* CreateNativeInstance() override { return new NativeState; }
};

struct ReentrantMember final : tTJSDispatch {
    iTJSDispatch2* klass;
    Object& instance;

    ReentrantMember(iTJSDispatch2* klass, Object& instance)
        : klass(klass), instance(instance) {}

    void BeforeDestruction() override { instance = create(klass); }
};

struct ThrowingMember final : tTJSDispatch {
    void BeforeDestruction() override { TJS_eTJSError(TJS_W("replaced member finalizer")); }
};

void test_replaced_member_error() {
    auto* native = new tTJSNativeClass(TJS_W("Replacement"));
    Object klass(native);
    native->SetClassID(TJSRegisterNativeClass(TJS_W("Replacement")));
    set(klass.get(), TJS_W("fixed"), 42);
    Object instance(TJSCreateCustomObject());
    {
        Object value(new ThrowingMember);
        set(instance.get(), TJS_W("fixed"), tTJSVariant(value.get()));
    }
    bool thrown = false;
    try {
        klass->FuncCall(0, nullptr, nullptr, nullptr, 0, nullptr, instance.get());
    } catch (const eTJSError&) {
        thrown = true;
    }
    check(thrown, "finalizer error from a replaced member reaches the caller");
}

void test_native() {
    Object klass(new NativeClass);
    {
        auto* subclass = new tTJSNativeClass(TJS_W("NativeOverride"));
        Object owner(subclass);
        subclass->SetClassID(TJSRegisterNativeClass(TJS_W("NativeOverride")));
        subclass->SetSuper(klass.get());
        set(subclass, TJS_W("fixed"), 88);
        const auto instance = create(subclass);
        check(static_cast<tjs_int>(get(instance.get(), TJS_W("fixed"))) == 88 &&
              static_cast<tjs_int>(get(instance.get(), TJS_W("shape"))) == 9 &&
              NativeClass::state(instance.get()).value == 9,
              "native subclass overrides and inherits native state");
    }
    const auto old = create(klass.get());
    set(klass.get(), TJS_W("fixed"), 27);
    set(klass.get(), TJS_W("newMember"), 41);
    const auto next = create(klass.get());
    auto raw = get(old.get(), TJS_W("shape"), TJS_IGNOREPROP);
    set(klass.get(), TJS_W("foreignShape"), raw);
    const auto bound = create(klass.get());
    // The extendable class wrapper assumes it has a superclass when invalidated.
    check(static_cast<NativeClass*>(klass.get())->tTJSCustomObject::Invalidate(
              0, nullptr, nullptr, klass.get()) == TJS_S_TRUE,
          "invalidate native class first");
    check(static_cast<tjs_int>(get(old.get(), TJS_W("fixed"))) == 17 &&
          static_cast<tjs_int>(get(next.get(), TJS_W("fixed"))) == 27 &&
          static_cast<tjs_int>(get(next.get(), TJS_W("newMember"))) == 41,
          "native instances keep their registration versions");
    tTJSVariant value;
    check(old->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("newMember"), nullptr, &value, old.get()) ==
          TJS_E_MEMBERNOTFOUND, "later class addition absent from existing instance");
    check(old->IsInstanceOf(0, nullptr, nullptr, TJS_W("NativeShape"), old.get()) ==
          TJS_S_TRUE, "native instanceof after class invalidation");
    check(static_cast<tjs_int>(get(old.get(), TJS_W("shape"))) == 9, "native getter");
    set(old.get(), TJS_W("shape"), 31, TJS_MEMBERENSURE);
    check(static_cast<tjs_int>(get(old.get(), TJS_W("shape"))) == 31 &&
          static_cast<tjs_int>(get(next.get(), TJS_W("shape"))) == 9, "native setter scope");
    check(raw.AsObjectThisNoAddRef() == old.get(), "raw native property keeps its receiver");
    check(static_cast<tjs_int>(get(bound.get(), TJS_W("foreignShape"))) == 31,
          "registration keeps an explicitly bound native receiver");
    set(old.get(), TJS_W("shape"), 45, TJS_IGNOREPROP);
    check(static_cast<tjs_int>(get(old.get(), TJS_W("shape"))) == 45 &&
          NativeClass::state(old.get()).value == 31, "IGNOREPROP replaces a native property");

    Members members;
    tTJSVariantClosure callback(&members, nullptr);
    check(old->EnumMembers(TJS_ENUM_NO_VALUE, &callback, old.get()) == TJS_S_OK,
          "native enumeration");
    check(members.names.size() == 3 &&
          members.names.at(TJS_W("fixed")) == TJS_HIDDENMEMBER &&
          !members.names.count(TJS_W("staticOnly")), "native enumeration flags and members");
    tjs_int count = 0;
    check(old->GetCount(&count, nullptr, nullptr, old.get()) == TJS_S_OK && count == 3,
          "native member count");
    check(next->DeleteMember(0, TJS_W("fixed"), nullptr, next.get()) == TJS_S_OK &&
          next->DeleteMember(0, TJS_W("fixed"), nullptr, next.get()) == TJS_E_MEMBERNOTFOUND,
          "deleted class member stays absent");
    set(next.get(), TJS_W("fixed"), 64);
    check(static_cast<tjs_int>(get(next.get(), TJS_W("fixed"))) == 64,
          "ensure recreates a deleted class member");
    check(old->Invalidate(0, nullptr, nullptr, old.get()) == TJS_S_TRUE &&
          old->IsValid(0, nullptr, nullptr, old.get()) == TJS_S_FALSE,
          "invalidate native instance");
    check(NativeClass::state(old.get()).invalidated, "native instance was invalidated");
}

void test_reentrant_registration() {
    Object klass(new NativeClass);
    ttstr member(TJS_W("item"));
    for (const bool by_variant_string : {false, true}) {
        Object during;
        {
            Object value(new ReentrantMember(klass.get(), during));
            set(klass.get(), member.c_str(), tTJSVariant(value.get()));
        }
        if (by_variant_string) {
            const tTJSVariant replacement(42);
            check(klass->PropSetByVS(TJS_IGNOREPROP, member.AsVariantStringNoAddRef(),
                      &replacement, klass.get()) == TJS_S_OK, "replace member by variant string");
        } else {
            set(klass.get(), member.c_str(), 42);
        }
        const auto after = create(klass.get());
        check(during && static_cast<tjs_int>(get(after.get(), member.c_str())) == 42,
              "finalizer must not cache the intermediate class member value");
    }
}

void test_script(tTJS& engine) {
    engine.ExecScript(ttstr(R"TJS(
class First {
    var state = 41;
    function read() { return this.state; }
    function winner() { return 1; }
    function unseen() { return 4; }
    function checkValid() { return 12; }
    function replaced() { return 5; }
    property number {
        getter() { return this.state; }
        setter(value) { this.state = value; }
    }
}
class Second extends First {
    function winner() { return 2; }
    function erased() { return 6; }
}
class Third extends Second {
    function winner() { return 3; }
    function finalize() { global.finalized += this.state; }
}
var finalized = 0;
var first = new Third();
var second = new Third();
if (!(first instanceof "First") || !(first instanceof "Second") ||
    !(first instanceof "Third")) throw "script inheritance";
if (first.winner() !== 3) throw "override order";
if (!delete first.erased || delete first.erased || second.erased() !== 6)
    throw "delete before first lookup";
first.number += 1;
first.number = 9;
var bound = first.read;
if (bound() !== 9 || second.number !== 41) throw "property and closure binding";
First.replaced = function() { return 15; };
First.added = 7;
delete First.unseen;
var third = new Third();
if (first.replaced() !== 5 || second.unseen() !== 4 ||
    third.replaced() !== 15 || third.added !== 7) throw "class changes";
invalidate First;
invalidate Second;
invalidate Third;
if (second.replaced() !== 5 || third.number !== 41 || second.winner() !== 3)
    throw "instances survive invalidated classes";
if (!isvalid second.checkValid) throw "deferred valid member";
invalidate second.checkValid;
if (isvalid second.checkValid) throw "member invalidation";
invalidate first;
invalidate second;
invalidate third;
if (finalized !== 91 || isvalid second) throw "instance finalize and invalidation";

class Enumeration {
    function untouched() { return 1; }
    property stored { getter() { return 2; } }
}
class Enumerated extends Enumeration {
    var value = 3;
    function untouched() { return 4; }
}
var enumerated = new Enumerated();

class Witness {
    function finalize() { global.released++; }
}
class WithShadowedMethod {
    function shadowed() { return 1; }
}
class WithOverride extends WithShadowedMethod {
    function shadowed() { return 2; }
}
var released = 0;
var shadowed = WithShadowedMethod.shadowed;
shadowed.witness = new Witness();
var overridden = new WithOverride();
shadowed = void;
invalidate WithShadowedMethod;
if (released !== 1 || overridden.shadowed() !== 2)
    throw "derived instance must not keep overridden callable alive";

)TJS"));
    auto owner = get(engine.GetGlobalNoAddRef(), TJS_W("enumerated"));
    auto* object = owner.AsObjectNoAddRef();
    tTJSVariant raw;
    tjs_uint32 hint = 0x12345678;
    check(object->PropGet(0, TJS_W("stored"), &hint, &raw, object) == TJS_S_OK &&
          static_cast<tjs_int>(raw) == 2, "stale hint on first access to inherited property");
    Members members;
    tTJSVariantClosure callback(&members, nullptr);
    check(object->EnumMembers(TJS_ENUM_NO_VALUE, &callback, object) == TJS_S_OK &&
          members.names.size() == 3 && members.names.count(TJS_W("untouched")) &&
          members.names.count(TJS_W("stored")) && members.names.count(TJS_W("value")),
          "enumeration includes untouched inherited properties and overridden methods once");
    check(object->DeleteMember(0, TJS_W("untouched"), nullptr, object) == TJS_S_OK,
          "delete override");
    tjs_int count = 0;
    check(object->GetCount(&count, nullptr, nullptr, object) == TJS_S_OK && count == 2,
          "member count excludes deleted override");
    check(object->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("untouched"), &hint, &raw, object) ==
          TJS_E_MEMBERNOTFOUND, "delete override does not expose superclass member");
    check(object->PropGet(0, TJS_W("stored"), &hint, &raw, object) == TJS_S_OK &&
          static_cast<tjs_int>(raw) == 2, "stale hint works across member names");
}

void test_native_backed_hierarchy(tTJS& engine) {
    Object native(new NativeClass);
    set(engine.GetGlobalNoAddRef(), TJS_W("NativeShape"), tTJSVariant(native.get()));
    engine.ExecScript(ttstr(R"TJS(
class LayerShape extends NativeShape {
    var children = [];
    var attributes = %[];
    class Nested {
        function marker() { return 3; }
    }
    property size {
        getter() { return this.shape + this.children.length; }
    }
    function read() { return this.size; }
    function methodA() { return "A"; }
    function methodB() { return "B"; }
    function methodC() { return "C"; }
    function methodD() { return "D"; }
}
class MessageShape extends LayerShape {
    var nested = new this.Nested();
    function read() { return super.read() + this.nested.marker(); }
}
class MenuShape extends MessageShape {
    function read() { return super.read() + 2; }
}
class EarlyShape extends NativeShape {
    var early = this.pick();
    function pick() { return 1; }
}
class LateShape extends EarlyShape {
    function pick() { return 2; }
}
var late = new LateShape();
if (late.early !== 1 || late.pick() !== 2)
    throw "subclass member replaces a materialized superclass member";

// Values installed on a class itself are copied by VM_REGMEMBER, whereas
// ordinary field initializers above run against each new instance.
LayerShape.prototypeArray = [];
LayerShape.prototypeDictionary = %["marker" => 7];
var foreignSource = new LayerShape();
LayerShape.foreign = foreignSource.read;
MessageShape.prototypeClass = LayerShape;
var shapes = [];
for (var i = 0; i < 1000; ++i) {
    shapes.add(new LayerShape());
    shapes.add(new MessageShape());
    shapes.add(new MenuShape());
}
if (shapes[0].read() !== 9 || shapes[1].read() !== 12 || shapes[2].read() !== 14 ||
    !(shapes[2] instanceof "NativeShape") || !(shapes[2] instanceof "MenuShape"))
    throw "native-backed inheritance";
shapes[0].children.add(10);
shapes[1].attributes.local = 5;
if (shapes[0].foreign() !== 10 || shapes[1].children.length !== 0 ||
    typeof shapes[2].attributes.local !== "undefined")
    throw "per-instance initializers and script receiver rebinding";
var prototypeClass = shapes[2].prototypeClass;
var fromPrototype = new prototypeClass();
if (shapes[2].prototypeDictionary.marker !== 7 || fromPrototype.read() !== 9)
    throw "class-owned object values";
shapes.clear();
// The foreign method's original receiver is retained by the class.
delete LayerShape.foreign;
foreignSource = void;
)TJS"));
}

// What a native or x86 plug-in hands TJS as a function or property: no TJS code
// behind it. Both report the receiver they were reached through.
struct PluginMember final : tTJSDispatch {
    explicit PluginMember(const tjs_char* kind) : kind(kind) {}
    using tTJSDispatch::GetRefCount;
    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char* member, tjs_uint32*,
                                       tTJSVariant* result, tjs_int, tTJSVariant**,
                                       iTJSDispatch2* objthis) override {
        if (member) return TJS_E_MEMBERNOTFOUND;
        if (result) *result = tTJSVariant(objthis, objthis);
        return TJS_S_OK;
    }
    tjs_error TJS_INTF_METHOD PropGet(tjs_uint32 flag, const tjs_char* member, tjs_uint32* hint,
                                      tTJSVariant* result, iTJSDispatch2* objthis) override {
        return FuncCall(flag, member, hint, result, 0, nullptr, objthis);
    }
    tjs_error TJS_INTF_METHOD IsInstanceOf(tjs_uint32, const tjs_char* member, tjs_uint32*,
                                           const tjs_char* name, iTJSDispatch2*) override {
        return !member && ttstr(name) == kind ? TJS_S_TRUE : TJS_S_FALSE;
    }
    const tjs_char* kind;
};

void test_plugin_members(tTJS& engine) {
    engine.ExecScript(ttstr(TJS_W("class PluginShape { function own() { return this; } }")));
    auto* klass = get(engine.GetGlobalNoAddRef(), TJS_W("PluginShape")).AsObjectNoAddRef();
    auto* function = new PluginMember(TJS_W("Function"));
    auto* property = new PluginMember(TJS_W("Property"));
    Object owned[] = {Object(function), Object(property)};
    set(klass, TJS_W("pluginFunction"), tTJSVariant(function));
    set(klass, TJS_W("pluginProperty"), tTJSVariant(property));
    // The class's shared member table takes one reference with the first instance.
    std::vector<Object> instances;
    instances.push_back(create(klass));
    const auto refs = function->GetRefCount() + property->GetRefCount();
    for (int i = 0; i < 3; ++i) instances.push_back(create(klass));
    check(function->GetRefCount() + property->GetRefCount() == refs,
          "instances share plug-in members without referencing them");
    auto* instance = instances[2].get();
    tTJSVariant result;
    check(instance->FuncCall(0, TJS_W("pluginFunction"), nullptr, &result, 0, nullptr,
                             instance) == TJS_S_OK && result.AsObjectNoAddRef() == instance,
          "a shared plug-in function is called on its instance");
    check(get(instance, TJS_W("pluginProperty")).AsObjectNoAddRef() == instance,
          "a shared plug-in property is read on its instance");
}

Object container_tree(int depth, bool array) {
    Object parent(array ? TJSCreateArrayObject() : TJSCreateDictionaryObject());
    constexpr const tjs_char* keys[] = {
        TJS_W("count"), TJS_W("clear"), TJS_W("assign"), TJS_W("find"),
        TJS_W("add"), TJS_W("length")
    };
    for (int i = 0; i < 6; ++i) {
        tTJSVariant value(i);
        if (depth) {
            auto child = container_tree(depth - 1, !array);
            value = tTJSVariant(child.get(), child.get());
        }
        const auto result = array
            ? parent->PropSetByNum(TJS_MEMBERENSURE, i, &value, parent.get())
            : parent->PropSet(TJS_MEMBERENSURE, keys[i], nullptr, &value, parent.get());
        check(result == TJS_S_OK, "PSB container insertion");
    }
    return parent;
}

void test_container_ownership(tTJS& engine) {
    for (int i = 0; i < 24; ++i) {
        auto tree = container_tree(4, i % 2);
        set(engine.GetGlobalNoAddRef(), TJS_W("tree"), tTJSVariant(tree.get(), tree.get()));
        tree.reset();
        engine.ExecScript(ttstr(R"TJS(
var saved = [];
var invalidatedArray = [];
saved.add(invalidatedArray.add);
invalidate invalidatedArray;
saved.clear();
(function() {
    var dict = %[];
    var clear = dict.clear;
    dict.clear = clear;
    saved.add(clear);
    invalidate dict;
    saved.clear();
})();
class TreeNode {
    var value = 8;
    function method() { return this.value; }
    function other() { return 9; }
}
for (var n = 0; n < 50; ++n) {
    var node = new TreeNode();
    saved.add(node.method);
    if (n % 2) invalidate node;
    node = void;
}
var a = [];
a.assign(tree);
var b = [];
b.assign(a);
a.clear();
var d = %[];
(Dictionary.assign incontextof d)(%["count" => tree, "clear" => b,
                                  "assign" => saved, "length" => a]);
delete d.count;
(Dictionary.clear incontextof d)();
var e = %[];
if (tree instanceof "Dictionary") (Dictionary.assign incontextof e)(tree);
else (Dictionary.assign incontextof e)(%["root" => tree]);
(Dictionary.clear incontextof e)();
b.clear();
saved.clear();
tree = void;
)TJS"));
    }
}

void test_array_ownership(tTJS& engine) {
    engine.ExecScript(ttstr(R"TJS(
(function() {
    var array = [];
    array.add(array.add);
    array.add(array.clear);
    array.count = 1;
    array[0](10);
    if (array.length !== 2 || array[1] !== 10)
        throw "shrinking preserves the remaining bound method";
    array.length = 0;

    array.add(array.add);
    array.split(",", "a,b");
    if (array.length !== 2 || array[0] !== "a")
        throw "split replaces self-bound elements";

    var source = [array.clear, 1];
    array.assign(source);
    array.assignStruct(source);
    array.assign(%["key" => array.add]);
    source.clear();
    array[1](10);
    if (array.length !== 3 || array[2] !== 10)
        throw "assignment preserves the method and its receiver";
})();
)TJS"));
}

using Clock = std::chrono::steady_clock;

template<class Run>
double ns_per(std::size_t count, Run run) {
    const auto start = Clock::now();
    for (std::size_t i = 0; i < count; ++i) run(i);
    return std::chrono::duration<double, std::nano>(Clock::now() - start).count() / count;
}

template<class Create>
void measure_create(const char* label, std::size_t count, Create build) {
    auto warm = build();
    std::vector<Object> objects(count);
    const auto elapsed = ns_per(count, [&](auto i) { objects[i] = build(); });
    std::cout << label << " " << elapsed << " ns/create";
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
    objects.clear();
    objects.resize(count);
    heap = {};
    count_allocations = true;
    for (auto& object : objects) object = build();
    count_allocations = false;
    std::cout << ", " << double(heap.bytes) / count << " bytes, "
              << double(heap.blocks) / count << " live allocations, "
              << double(heap.allocations) / count << " allocation calls";
#endif
    std::cout << '\n';
}

#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
void measure_container_payload() {
    constexpr int array_count = 51096;
    constexpr int dictionary_count = 33851;
    constexpr int value_count = 269143;
    constexpr int string_count = 102529;
    constexpr int container_count = array_count + dictionary_count;
    constexpr const tjs_char* keys[] = {
        TJS_W("one"), TJS_W("two"), TJS_W("three"), TJS_W("four")
    };
    std::vector<Object> objects(container_count);
    heap = {};
    count_allocations = true;
    int values = 0;
    int strings = 0;
    for (int i = 0; i < container_count; ++i) {
        const bool is_array = i < array_count;
        auto& object = objects[i];
        object.reset(is_array ? TJSCreateArrayObject() : TJSCreateDictionaryObject());
        const int items = value_count / container_count + (i < value_count % container_count);
        for (int j = 0; j < items; ++j) {
            tTJSVariant value(values);
            // Spread short strings across both container types.
            if (strings < (values + 1) * static_cast<long long>(string_count) / value_count) {
                value = TJS_W("123456789");
                ++strings;
            }
            ++values;
            const auto hr = is_array
                ? object->PropSetByNum(TJS_MEMBERENSURE, j, &value, object.get())
                : object->PropSet(TJS_MEMBERENSURE, keys[j], nullptr, &value, object.get());
            check(hr == TJS_S_OK, "populate synthetic containers");
        }
    }
    count_allocations = false;
    check(values == value_count && strings == string_count, "synthetic workload totals");
    std::cout << "Synthetic populated containers " << heap.bytes << " bytes, " << heap.blocks
              << " live allocations, " << heap.allocations << " allocation calls\n";
}
#endif

void benchmark(tTJS& engine) {
    std::string script = R"TJS(
class Benchmark {
    var slot = 5;
    function call() { return this.slot; }
    property prop {
        getter() { return this.slot; }
        setter(value) { this.slot = value; }
    }
)TJS";
    for (int i = 0; i < 300; ++i)
        script += "function method" + std::to_string(i) + "() { return 0; }\n";
    script += R"TJS(
}
class BenchmarkMiddle extends Benchmark {
    function middle() { return 1; }
}
class BenchmarkLeaf extends BenchmarkMiddle {
    function leaf() { return 2; }
}
)TJS";
    engine.ExecScript(ttstr(script.c_str()));
    auto owner = get(engine.GetGlobalNoAddRef(), TJS_W("Benchmark"));
    auto* klass = owner.AsObjectNoAddRef();

    measure_create("Array", 50000, [] { return Object(TJSCreateArrayObject()); });
    measure_create("Dictionary", 35000, [] { return Object(TJSCreateDictionaryObject()); });
    measure_create("Script class (301 methods, 1 property, 1 field)", 10000,
                   [&] { return create(klass); });
    auto leaf = get(engine.GetGlobalNoAddRef(), TJS_W("BenchmarkLeaf"));
    measure_create("Script leaf class (three levels, 303 methods)", 10000,
                   [&] { return create(leaf.AsObjectNoAddRef()); });

    auto script_object = create(klass);
    Object array(TJSCreateArrayObject());
    constexpr std::size_t iterations = 4000000;
    tTJSVariant result;
    tTJSVariant value(5);
    tjs_uint32 call_hint = 0, prop_hint = 0, slot_hint = 0, length_hint = 0;
    auto call = [&](auto) {
        script_object->FuncCall(0, TJS_W("call"), &call_hint, &result, 0, nullptr,
                                script_object.get());
    };
    auto prop = [&](auto) {
        script_object->PropGet(0, TJS_W("prop"), &prop_hint, &result, script_object.get());
    };
    auto put = [&](auto) {
        script_object->PropSet(0, TJS_W("prop"), &prop_hint, &value, script_object.get());
    };
    auto slot = [&](auto) {
        script_object->PropGet(0, TJS_W("slot"), &slot_hint, &result, script_object.get());
    };
    auto length = [&](auto) {
        array->PropGet(0, TJS_W("length"), &length_hint, &result, array.get());
    };
    call(0);
    check(static_cast<tjs_int>(result) == 5, "benchmark script method");
    prop(0);
    check(static_cast<tjs_int>(result) == 5, "benchmark script getter");
    put(0);
    slot(0);
    result = -1;
    length(0);
    check(static_cast<tjs_int>(result) == 0, "benchmark native getter");
    std::cout << "script method " << ns_per(iterations, call) << " ns/call\n"
              << "script getter " << ns_per(iterations, prop) << " ns/get\n"
              << "script setter " << ns_per(iterations, put) << " ns/set\n"
              << "plain member " << ns_per(iterations, slot) << " ns/get\n"
              << "native Array.length " << ns_per(iterations, length) << " ns/get\n";
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
    measure_container_payload();
#endif
}

} // namespace

void test_string_accessors() {
    using namespace TJS;
    unsigned cases = 0;
    for (const auto& value : std::vector<std::u16string>{
             u"", u"a", std::u16string(21, u'a'), std::u16string(22, u'b'),
             std::u16string(1024, u'c'), u"日本語\U0001f600"}) {
        ttstr text(value.c_str());
        check(text.GetLen() == static_cast<tjs_int>(value.size()), "string code-unit length");
        check(!TJS_strcmp(text.c_str(), value.c_str()), "string buffer contents");
        if (auto* string = text.AsVariantStringNoAddRef()) {
            check(string->GetLength() == static_cast<tjs_int>(value.size()), "variant string length");
            check(!TJS_strcmp(static_cast<const tjs_char*>(*string), value.c_str()), "variant string buffer");
        }
        ttstr copy(text);
        copy += TJS_W("x");
        check(copy.GetLen() == static_cast<tjs_int>(value.size() + 1), "appended length");
        check(!TJS_strcmp(text.c_str(), value.c_str()), "copy-on-write contents");
        ++cases;
    }
    bool rejected = false;
    try { (void)tTJSVariant(42).AsStringNoAddRef(); }
    catch (const eTJS&) { rejected = true; }
    check(rejected, "non-string accessor error");
    std::cout << "TJS_STRING_ACCESSORS_PASS cases=" << cases
              << " empty/short/long/UTF16/COW/type-error\n";
}

int main(int argc, char** argv) try {
    std::unique_ptr<tTJS, Release> engine(new tTJS);
    if (argc == 2 && std::string_view(argv[1]) == "--benchmark") {
        benchmark(*engine);
    } else {
        test_string_accessors();
        test_dictionary();
        test_shared_names();
        test_native();
        test_reentrant_registration();
        test_replaced_member_error();
        test_script(*engine);
        test_native_backed_hierarchy(*engine);
        test_plugin_members(*engine);
        test_container_ownership(*engine);
        test_array_ownership(*engine);
    }
    return 0;
} catch (const TJS::eTJSScriptError& error) {
    std::cerr << "script line " << error.GetSourceLine() << ": "
              << error.GetMessage().AsStdString() << '\n'
              << error.GetTrace().AsStdString() << '\n';
    return 1;
} catch (const TJS::eTJSError& error) {
    std::cerr << error.GetMessage().AsStdString() << '\n';
    return 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
