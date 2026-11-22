#include <windows.h>
#include <objidl.h>
#include "tp_stub.h"
#include "xpk_guest_stream.inc"

void* operator new(unsigned int size) { return HeapAlloc(GetProcessHeap(), 0, size); }
void operator delete(void* value) noexcept { HeapFree(GetProcessHeap(), 0, value); }
extern "C" void* memcpy(void* to, const void* from, unsigned int size) {
    auto out = static_cast<unsigned char*>(to);
    auto in = static_cast<const unsigned char*>(from);
    for (unsigned int i = 0; i < size; ++i) out[i] = in[i];
    return to;
}
extern "C" void* memset(void* to, int value, unsigned int size) {
    auto out = static_cast<unsigned char*>(to);
    for (unsigned int i = 0; i < size; ++i) out[i] = value;
    return to;
}
extern "C" int _fltused = 0;
extern "C" int _purecall() { __builtin_trap(); }

static tjs_int32 class_id;
static int constructed, invalidated, destroyed;

class Instance : public iTJSNativeInstance {
public:
    int value = 0;
    tjs_error TJS_INTF_METHOD Construct(tjs_int count, tTJSVariant** args, iTJSDispatch2* self) override {
        if (!self || count != 1) return TJS_E_BADPARAMCOUNT;
        value = static_cast<tjs_int>(*args[0]);
        ++constructed;
        return TJS_S_OK;
    }
    void TJS_INTF_METHOD Invalidate() override { ++invalidated; }
    void TJS_INTF_METHOD Destruct() override { ++destroyed; delete this; }
};

static iTJSNativeInstance* TJS_INTF_METHOD create_instance() { return new Instance; }
static Instance* instance(iTJSDispatch2* self) {
    iTJSNativeInstance* native = nullptr;
    if (!self || TJS_FAILED(self->NativeInstanceSupport(TJS_NIS_GETINSTANCE, class_id, &native))) return nullptr;
    return static_cast<Instance*>(native);
}
static tjs_error TJS_INTF_METHOD constructor(tTJSVariant*, tjs_int count, tTJSVariant** args, iTJSDispatch2* self) {
    auto native = instance(self);
    return native ? native->Construct(count, args, self) : TJS_E_NATIVECLASSCRASH;
}
static tjs_error TJS_INTF_METHOD get_value(tTJSVariant* result, iTJSDispatch2* self) {
    auto native = instance(self);
    if (!native) return TJS_E_NATIVECLASSCRASH;
    if (result) *result = tTJSVariant(native->value);
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD set_value(const tTJSVariant* value, iTJSDispatch2* self) {
    auto native = instance(self);
    if (!native) return TJS_E_NATIVECLASSCRASH;
    native->value = static_cast<tjs_int>(*value);
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD add(tTJSVariant* result, tjs_int count, tTJSVariant** args, iTJSDispatch2* self) {
    if (count != 1) return TJS_E_BADPARAMCOUNT;
    tTJSVariant current;
    auto error = self->PropGet(0, L"value", nullptr, &current, self);
    if (TJS_FAILED(error)) return error;
    if (result) *result = tTJSVariant(static_cast<tjs_int>(current) + static_cast<tjs_int>(*args[0]));
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD echo(tTJSVariant* result, tjs_int count, tTJSVariant** args, iTJSDispatch2*) {
    if (count != 1) return TJS_E_BADPARAMCOUNT;
    if (result) *result = *args[0];
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD stats(tTJSVariant* result, tjs_int, tTJSVariant**, iTJSDispatch2*) {
    if (result) *result = tTJSVariant(constructed * 100 + invalidated * 10 + destroyed);
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD octets(tTJSVariant* result, tjs_int count, tTJSVariant** args, iTJSDispatch2*) {
    if (count != 1) return TJS_E_BADPARAMCOUNT;
    auto input = args[0]->AsOctetNoAddRef();
    if (!input || input->GetLength() != 3) return TJS_E_INVALIDPARAM;
    tjs_uint8 data[3];
    for (int i = 0; i < 3; ++i) data[i] = input->GetData()[i] + 1;
    if (result) *result = tTJSVariant(data, 3);
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD call_host(tTJSVariant* result, tjs_int count, tTJSVariant** args, iTJSDispatch2*) {
    if (count != 1) return TJS_E_BADPARAMCOUNT;
    auto raw = reinterpret_cast<const tTJSVariant_S*>(args[0]);
    if (raw->vt != tvtObject || !raw->Object.Object) return TJS_E_INVALIDPARAM;
    tTJSVariant number(6);
    tTJSVariant* params[] = {&number};
    auto error = raw->Object.Object->FuncCall(0, nullptr, nullptr, result, 1, params, raw->Object.ObjThis);
    if (args[0]->AsObjectNoAddRef() != raw->Object.Object) return TJS_E_FAIL;
    return error;
}
class Closure : public tTJSDispatch {
public:
    tjs_error TJS_INTF_METHOD FuncCall(tjs_uint32, const tjs_char* name, tjs_uint32*, tTJSVariant* result,
                                     tjs_int count, tTJSVariant** args, iTJSDispatch2*) override {
        if (name) return TJS_E_MEMBERNOTFOUND;
        if (count != 1) return TJS_E_BADPARAMCOUNT;
        if (result) *result = tTJSVariant(static_cast<tjs_int>(*args[0]) * 3);
        return TJS_S_OK;
    }
};
static tjs_error TJS_INTF_METHOD make_closure(tTJSVariant* result, tjs_int, tTJSVariant**, iTJSDispatch2*) {
    auto closure = new Closure;
    if (result) *result = tTJSVariant(closure);
    closure->Release();
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD raise(tTJSVariant*, tjs_int, tTJSVariant**, iTJSDispatch2*) {
    TVPThrowExceptionMessage(L"xpk guest exception");
    return TJS_E_FAIL;
}

class Stream : public tTJSBinaryStream {
    unsigned int position = 0;
public:
    tjs_uint64 TJS_INTF_METHOD Seek(tjs_int64 offset, tjs_int whence) override {
        auto next = offset + (whence == TJS_BS_SEEK_CUR ? position : whence == TJS_BS_SEEK_END ? 5 : 0);
        if (next >= 0 && next <= 5) position = static_cast<unsigned int>(next);
        return position;
    }
    tjs_uint TJS_INTF_METHOD Read(void* buffer, tjs_uint size) override {
        auto count = size < 5 - position ? size : 5 - position;
        memcpy(buffer, &"guest"[position], count);
        position += count;
        return count;
    }
    tjs_uint TJS_INTF_METHOD Write(const void*, tjs_uint) override { return 0; }
    void TJS_INTF_METHOD SetEndOfStorage() override {}
    tjs_uint64 TJS_INTF_METHOD GetSize() override { return 5; }
};
void TJS_INTF_METHOD tTJSBinaryStream::SetEndOfStorage() { TVPThrowExceptionMessage(L"read-only stream"); }

class Media : public iTVPStorageMedia {
    int references = 1;
public:
    void TJS_INTF_METHOD AddRef() override { ++references; }
    void TJS_INTF_METHOD Release() override { if (!--references) delete this; }
    void TJS_INTF_METHOD GetName(ttstr& name) override { name = L"guest"; }
    void TJS_INTF_METHOD NormalizeDomainName(ttstr&) override {}
    void TJS_INTF_METHOD NormalizePathName(ttstr&) override {}
    bool TJS_INTF_METHOD CheckExistentStorage(const ttstr&) override { return true; }
    tTJSBinaryStream* TJS_INTF_METHOD Open(const ttstr&, tjs_uint32) override { return new Stream; }
    void TJS_INTF_METHOD GetListAt(const ttstr&, iTVPStorageLister* lister) override { lister->Add(ttstr(L"data")); }
    void TJS_INTF_METHOD GetLocallyAccessibleName(ttstr& name) override { name = L""; }
};
static Media* media;
class ComStream : public IStream {
    ULONG references = 1;
    unsigned position = 0;
public:
    HRESULT __stdcall QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG __stdcall AddRef() override { return ++references; }
    ULONG __stdcall Release() override { auto count = --references; if (!count) delete this; return count; }
    HRESULT __stdcall Read(void* data, ULONG size, ULONG* read) override {
        auto count = size < 4 - position ? size : 4 - position;
        memcpy(data, "host" + position, count); position += count; if (read) *read = count; return S_OK;
    }
    HRESULT __stdcall Write(const void*, ULONG, ULONG*) override { return E_NOTIMPL; }
    HRESULT __stdcall Seek(LARGE_INTEGER offset, DWORD whence, ULARGE_INTEGER* result) override {
        auto next = offset.QuadPart + (whence == STREAM_SEEK_CUR ? position : whence == STREAM_SEEK_END ? 4 : 0);
        if (next < 0 || next > 4) return E_INVALIDARG;
        position = static_cast<unsigned>(next); if (result) result->QuadPart = position; return S_OK;
    }
    HRESULT __stdcall SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT __stdcall CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT __stdcall Commit(DWORD) override { return E_NOTIMPL; }
    HRESULT __stdcall Revert() override { return E_NOTIMPL; }
    HRESULT __stdcall LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT __stdcall UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT __stdcall Stat(STATSTG* stat, DWORD) override { memset(stat, 0, sizeof *stat); stat->cbSize.QuadPart = 4; return S_OK; }
    HRESULT __stdcall Clone(IStream**) override { return E_NOTIMPL; }
};
static tjs_error TJS_INTF_METHOD read_com(tTJSVariant* result, tjs_int, tTJSVariant**, iTJSDispatch2*) {
    auto com = new ComStream;
    auto stream = TVPCreateBinaryStreamAdapter(com);
    com->Release();
    char data[4]{};
    bool good = stream->GetSize() == 4 && stream->Read(data, 4) == 4 &&
                data[0] == 'h' && data[3] == 't' && stream->Seek(-1, TJS_BS_SEEK_END) == 3 && stream->Read(data, 1) == 1;
    delete stream;
    if (result) *result = tTJSVariant(good ? 1 : 0);
    return TJS_S_OK;
}
static tjs_error TJS_INTF_METHOD read_host(tTJSVariant* result, tjs_int, tTJSVariant**, iTJSDispatch2*) {
    auto stream = TVPCreateBinaryStreamAdapter(nullptr);
    char data[4] = {};
    bool good = stream->GetSize() == 4 && stream->Read(data, 4) == 4 &&
                data[0] == 'h' && data[1] == 'o' && data[2] == 's' && data[3] == 't' &&
                stream->Seek(-1, TJS_BS_SEEK_END) == 3 && stream->Read(data, 4) == 1 && stream->Read(data, 1) == 0;
    delete stream;
    if (result) *result = tTJSVariant(good ? 1 : 0);
    return TJS_S_OK;
}
static void global_function(iTJSDispatch2* global, const tjs_char* name, tTJSNativeClassMethodCallback callback) {
    auto function = TJSCreateNativeClassMethod(callback);
    tTJSVariant value(function);
    global->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, name, nullptr, &value, global);
    function->Release();
}
extern "C" HRESULT __stdcall V2Link(iTVPFunctionExporter* exporter) {
    if (!TVPInitImportStub(exporter)) return E_FAIL;
    auto global = TVPGetScriptDispatch();
    auto cls = TJSCreateNativeClassForPlugin(ttstr(L"XpkClass"), create_instance);
    class_id = TJSRegisterNativeClass(L"XpkClass");
    TJSNativeClassSetClassID(cls, class_id);
    TJSNativeClassRegisterNCM(cls, L"XpkClass", TJSCreateNativeClassConstructor(constructor), L"XpkClass", nitMethod);
    TJSNativeClassRegisterNCM(cls, L"add", TJSCreateNativeClassMethod(add), L"XpkClass", nitMethod);
    TJSNativeClassRegisterNCM(cls, L"value", TJSCreateNativeClassProperty(get_value, set_value), L"XpkClass", nitProperty);
    tTJSVariant value(cls);
    global->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, L"XpkClass", nullptr, &value, global);
    cls->Release();
    global_function(global, L"guestEcho", echo);
    global_function(global, L"guestOctets", octets);
    global_function(global, L"guestCallHost", call_host);
    global_function(global, L"guestClosure", make_closure);
    global_function(global, L"guestRaise", raise);
    global_function(global, L"guestReadHost", read_host);
    global_function(global, L"guestReadCom", read_com);
    global_function(global, L"guestStats", stats);
    media = new Media;
    TVPRegisterStorageMedia(media);
    media->Release();
    TVPAddLog(ttstr(L"xpk plugin linked via exporter"));
    global->Release();
    return S_OK;
}
extern "C" HRESULT __stdcall V2Unlink() {
    TVPUnregisterStorageMedia(media);
    TVPUninitImportStub();
    return S_OK;
}
