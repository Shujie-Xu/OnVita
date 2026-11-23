#include "tjsCommHead.h"

#include "StorageIntf.h"
#include "StorageImpl.h"
#include "ScriptMgnIntf.h"
#include "SysInitImpl.h"
#include "MsgIntf.h"
#include "krkrvita/evb_storage.hpp"
#include "krkrvita/retail_bootstrap.hpp"
#include "krkrvita/system_app_id_compat.hpp"
#include "krkrvita/vita_executable_name.hpp"
#include "krkrvita/vita_storage_path.hpp"
#include "krkrvita/yuri_plugin_capabilities.hpp"
#include "krkrvita/yuri_storage_preflight.hpp"
#include "UtilStreams.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

// Yuri implements this media-dispatch helper but omits it from StorageIntf.h.
void TVPGetListAt(const ttstr& name, iTVPStorageLister* lister);

namespace {

class ProjectStorageLister final : public iTVPStorageLister {
public:
    void TJS_INTF_METHOD Add(const ttstr& file) override {
        files.push_back(file);
    }

    std::vector<ttstr> files;
};

void require_openable(const ttstr& path, const char* marker) {
    std::unique_ptr<tTJSBinaryStream> stream(TVPCreateStream(path, TJS_BS_READ));
    if (!stream) TVPThrowExceptionMessage(TJS_W("Cannot open Vita storage"), path);
    krkrvita_boot_trace(marker);
}

bool has_suffix(const ttstr& value, const tjs_char* suffix) {
    const tjs_int value_length = value.GetLen();
    const tjs_int suffix_length = TJS_strlen(suffix);
    return value_length >= suffix_length &&
        !TJS_strcmp(value.c_str() + value_length - suffix_length, suffix);
}

} // namespace

ttstr krkrvita_yuri_select_project(const ttstr& native_project_root) {
    const std::u16string directory = krkrvita::vita_directory_path(
        std::u16string_view(native_project_root.c_str(), native_project_root.GetLen()));
    const ttstr root(directory);

    const ttstr content_data = root + TJS_W("content-data");
    if (TVPCheckExistentLocalFolder(content_data)) {
        krkrvita_boot_trace("retail-project-content-data-selected");
        return content_data + TJS_W("/");
    }

    const ttstr data_xp3 = root + TJS_W("data.xp3");
    if (TVPCheckExistentLocalFile(data_xp3)) {
        krkrvita_boot_trace("retail-project-data-xp3-selected");
        return data_xp3;
    }

    const ttstr data_exe = root + TJS_W("data.exe");
    if (TVPCheckExistentLocalFile(data_exe)) {
        krkrvita_boot_trace("retail-project-data-exe-selected");
        return data_exe;
    }

    const ttstr data_directory = root + TJS_W("data");
    if (TVPCheckExistentLocalFolder(data_directory)) {
        krkrvita_boot_trace("retail-project-data-directory-selected");
        return data_directory + TJS_W("/");
    }

    krkrvita_boot_trace("retail-project-root-selected");
    return root;
}

ttstr krkrvita_yuri_project_executable_path(const ttstr& native_project_root) {
    if (native_project_root.IsEmpty()) return ttstr();
    const std::u16string directory = krkrvita::vita_directory_path(
        std::u16string_view(native_project_root.c_str(),
                            native_project_root.GetLen()));
    const ttstr root(directory);

    ProjectStorageLister lister;
    try {
        TVPGetListAt(TVPNormalizeStorageName(root), &lister);
    } catch (...) {
        return ttstr();
    }

    std::vector<std::u16string> names;
    names.reserve(lister.files.size());
    for (const auto& file : lister.files)
        names.emplace_back(file.c_str(), file.GetLen());

    const std::u16string executable =
        krkrvita::vita_select_executable_name(names);
    if (executable.empty()) {
        krkrvita_boot_trace("retail-project-executable-not-identified");
        return ttstr();
    }
    krkrvita_boot_trace("retail-project-executable-identified");
    return root + ttstr(executable);
}

void krkrvita_yuri_storage_preflight(const ttstr& native_project_path) {
    krkrvita_boot_trace("yuri-storage-preflight-entered");

    const std::u16string native = krkrvita::vita_directory_path(
        std::u16string_view(native_project_path.c_str(), native_project_path.GetLen()));
    const ttstr project(native);
    ProjectStorageLister lister;
    TVPGetListAt(TVPNormalizeStorageName(project), &lister);
    if (lister.files.empty())
        TVPThrowExceptionMessage(TJS_W("Vita game directory is not enumerable"), project);
    krkrvita_boot_trace("yuri-project-directory-enumerated");
    krkrvita::mount_evb_storage(project);

    auto archive = std::find(lister.files.begin(), lister.files.end(), TJS_W("data.xp3"));
    if (archive == lister.files.end()) {
        archive = std::find_if(lister.files.begin(), lister.files.end(),
            [](const ttstr& file) { return has_suffix(file, TJS_W(".xp3")); });
    }
    if (archive != lister.files.end())
        require_openable(project + *archive, "yuri-project-xp3-opened");

    tTJSVariant option;
    if (TVPGetCommandLine(TJS_W("-xp3filter"), &option))
        require_openable(ttstr(option), "yuri-xp3filter-opened");
    if (TVPGetCommandLine(TJS_W("-krkrpatch"), &option))
        require_openable(ttstr(option), "yuri-patch-opened");

    krkrvita_boot_trace("yuri-storage-preflight-complete");
}

namespace {

// Retail scripts probe for a plug-in file (Storages.getPlacedPath,
// isExistentStorage) before linking it.  The modules compiled into this build
// have no file, so list them under an auto path as empty storages.
class BuiltinPluginMedia final : public iTVPStorageMedia {
public:
    void TJS_INTF_METHOD AddRef() override {}
    void TJS_INTF_METHOD Release() override {}
    void TJS_INTF_METHOD GetName(ttstr& name) override {
        name = TJS_W("vitaplugin");
    }
    void TJS_INTF_METHOD NormalizeDomainName(ttstr& name) override {
        name.ToLowerCase();
    }
    void TJS_INTF_METHOD NormalizePathName(ttstr& name) override {
        name.ToLowerCase();
    }
    bool TJS_INTF_METHOD CheckExistentStorage(const ttstr& name) override {
        return provided(TVPExtractStorageName(name).AsNarrowStdString());
    }
    tTJSBinaryStream* TJS_INTF_METHOD Open(const ttstr&, tjs_uint32) override {
        return new tTVPMemoryStream();
    }
    void TJS_INTF_METHOD GetListAt(const ttstr&,
                                   iTVPStorageLister* lister) override {
        for (const auto module : krkrvita::yuri_integrated_plugin_modules)
            if (provided(module)) lister->Add(ttstr(std::string(module).c_str()));
        for (const auto module : krkrvita::yuri_internal_plugin_modules)
            if (provided(module)) lister->Add(ttstr(std::string(module).c_str()));
    }
    void TJS_INTF_METHOD GetLocallyAccessibleName(ttstr& name) override {
        name.Clear();
    }

private:
    // A link-only module would enable a feature it cannot perform.
    static bool provided(std::string_view module) {
        return krkrvita::yuri_plugin_fidelity(module) >
               krkrvita::YuriPluginFidelity::link_only &&
               !krkrvita::yuri_plugin_is_link_only(module);
    }
};

void mount_builtin_plugins() {
    static BuiltinPluginMedia media;
    TVPRegisterStorageMedia(&media);
    TVPAddAutoPath(TJS_W("vitaplugin://./"));
}

} // namespace

void krkrvita_yuri_startup_storage_preflight() {
    krkrvita_boot_trace("yuri-startup-storage-preflight-entered");
    tTJS* engine = TVPGetScriptEngine();
    if (!engine || !krkrvita::install_system_app_id_compat(*engine)) {
        TVPThrowExceptionMessage(
            TJS_W("Cannot install System.checkAppId compatibility"));
    }
    krkrvita_boot_trace("yuri-system-app-id-compat-ready");
    mount_builtin_plugins();
    require_openable(TJS_W("startup.tjs"), "yuri-startup-storage-opened");
    krkrvita_boot_trace("yuri-startup-storage-preflight-complete");
}
