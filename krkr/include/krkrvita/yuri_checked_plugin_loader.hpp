#pragma once

#include "MsgIntf.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"
#include "krkrvita/retail_bootstrap.hpp"
#include "krkrvita/yuri_plugin_capabilities.hpp"

#include <set>

extern bool TVPLoadInternalPlugin(const ttstr& name);
extern std::set<ttstr> TVPRegisteredPlugins;

namespace krkrvita {

// The game's own Windows build of the plugin, run as x86 code. See src/engine/x86/x86_plugin.cpp.
bool load_x86_plugin(const ttstr& name);

// PackinOne bundles wamsoft's scriptsEx as x86 code. The native port runs its
// Scripts members (clone, foreach, equalStruct...) without the dynarec, where
// one clone of a KAG tag took tens of milliseconds. The port's loadDataPack is
// only a stub, so the bundle's own one (from tjsDataPack) stays.
inline void prefer_native_scriptsex() {
    iTJSDispatch2* global = TVPGetScriptDispatch();
    if (!global) return;
    tTJSVariant scripts, data_pack;
    if (TJS_SUCCEEDED(global->PropGet(0, TJS_W("Scripts"), nullptr, &scripts, global)) &&
        scripts.Type() == tvtObject && scripts.AsObjectNoAddRef()) {
        iTJSDispatch2* object = scripts.AsObjectNoAddRef();
        object->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("loadDataPack"), nullptr, &data_pack, object);
        TVPLoadInternalPlugin(TJS_W("scriptsex.dll"));
        if (data_pack.Type() != tvtVoid)
            object->PropSet(TJS_MEMBERENSURE, TJS_W("loadDataPack"), nullptr, &data_pack, object);
    }
    global->Release();
}

// Shared by Vita's Plugins.link implementation and the host execution probe.
// Registration is lazy and a second link must preserve existing instances.
inline bool try_load_yuri_plugin(const ttstr& name) {
    const ttstr module = TVPExtractStorageName(name).AsLowerCase();
    if (TVPRegisteredPlugins.find(module) != TVPRegisteredPlugins.end())
        return true;
    if (TVPLoadInternalPlugin(module)) return true;
    static const tjs_char* const integrated[] = {
#define KRKRVITA_YURI_TJS_PLUGIN(name) TJS_W(name),
        KRKRVITA_YURI_INTEGRATED_PLUGIN_MODULES(KRKRVITA_YURI_TJS_PLUGIN)
#undef KRKRVITA_YURI_TJS_PLUGIN
    };
    for (const auto* candidate : integrated) {
        if (module != candidate) continue;
        TVPRegisteredPlugins.insert(module);
        if (module == TJS_W("krmovie.dll"))
            krkrvita_boot_trace("retail-krmovie-core-alias-ready");
        return true;
    }
    if (load_x86_plugin(name)) {
        TVPRegisteredPlugins.insert(module);
        if (module == TJS_W("packinone.dll")) prefer_native_scriptsex();
        return true;
    }
    return false;
}

inline void load_yuri_plugin(const ttstr& name) {
    if (!try_load_yuri_plugin(name))
        TVPThrowExceptionMessage(TVPCannotLoadPlugin, name);
}

} // namespace krkrvita
