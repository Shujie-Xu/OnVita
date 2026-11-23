// Loads a game's own x86 plugin DLL and joins it to the native engine.
//
// The engine supplies its export registry, Windows-only stubs and plugin path lookup.
// xpk owns typed exports, exporter/V2Link, native virtual dispatch and guest proxies.
// Shared 32-bit SDK values keep their layout and native objects keep their identity.
// Exceptions raised under guest code are parked by xpk and rethrown at the native caller.
#include "tjsCommHead.h"
#include "MsgIntf.h"
#include "PluginImpl.h"
#include "StorageImpl.h"
#include "combase.h"
#include "SysInitImpl.h"
#include "WaveImpl.h"
#include "xp.h"
#include "xpk.h"

#include <memory>
#include <utility>
#include <vector>

#include "FuncStubs.h"
#include "krkrvita/plugin_exports.hpp"
#include "krkrvita/psd_stream_adapter.hpp"

#ifdef __vita__
extern unsigned TVPGetCurrentLanguageID();
#endif

namespace {

[[noreturn]] void windows_only(const char* function) {
    TVPThrowExceptionMessage(TJS_W("x86 plugin: %1 exists only on Windows"), ttstr(function));
}

void require(int completed) {
    if (completed) return;
    xpk_rethrow();
    TVPThrowExceptionMessage(TJS_W("x86 plugin: %1"), ttstr(xp_last_failure()));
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

void TVPAddExportFunction(const char* name, void* function) { xpk_add_export(name, function); }
void TVPAddExportFunction(const tjs_char* name, void* function) {
    xpk_add_export(ttstr(name).AsStdString().c_str(), function);
}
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
    return krkrvita_psd_create_binary_stream(stream);
}

// The PSV has no modifier keys and no message queue.
tjs_uint32 TVPGetCurrentShiftKeyState() { return 0; }
void TVPProcessApplicationMessages() {}
void TVPHandleApplicationMessage() {}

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
#ifdef __vita__
        xp_set_default_langid(TVPGetCurrentLanguageID());
#endif
        xpk_init();
        TVPExportFunctions();
    }
    xp_module module;
    if (!xp_load(&module, file.data(), file.size(), 0, xp_win32)) return false;
    enum { DLL_PROCESS_ATTACH = 1 };
    uint32_t result = 0;
    auto base = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(module.base));
    require(xp_call(base + module.entry, &result, 3, base, DLL_PROCESS_ATTACH, 0));
    if (!result) return false;
    if (xp_export(&module, "V2Link") && xpk_link(&module) < 0) return false;
    return true;
}

}  // namespace krkrvita
