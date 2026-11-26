#include "tjsCommHead.h"

#include "Application.h"
#include "CharacterSet.h"
#include "Platform.h"
#include "krkrvita/retail_bootstrap.hpp"

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <vector>

namespace {

constexpr const char* kDataRoot = "ux0:data/krkrvita";

struct SystemLocale {
    const char* name;
    unsigned langid;
};

const SystemLocale& system_locale() {
    static const SystemLocale locale = []() -> SystemLocale {
        SceAppUtilInitParam init{};
        SceAppUtilBootParam boot{};
        int language = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
        int result = sceAppUtilInit(&init, &boot);
        if (result >= 0)
            result = sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &language);
        if (result >= 0) {
            switch (language) {
            case SCE_SYSTEM_PARAM_LANG_JAPANESE: return {"ja_jp", 0x0411};
            case SCE_SYSTEM_PARAM_LANG_ENGLISH_US: return {"en_us", 0x0409};
            case SCE_SYSTEM_PARAM_LANG_FRENCH: return {"fr_fr", 0x040c};
            case SCE_SYSTEM_PARAM_LANG_SPANISH: return {"es_es", 0x0c0a};
            case SCE_SYSTEM_PARAM_LANG_GERMAN: return {"de_de", 0x0407};
            case SCE_SYSTEM_PARAM_LANG_ITALIAN: return {"it_it", 0x0410};
            case SCE_SYSTEM_PARAM_LANG_DUTCH: return {"nl_nl", 0x0413};
            case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT: return {"pt_pt", 0x0816};
            case SCE_SYSTEM_PARAM_LANG_RUSSIAN: return {"ru_ru", 0x0419};
            case SCE_SYSTEM_PARAM_LANG_KOREAN: return {"ko_kr", 0x0412};
            case SCE_SYSTEM_PARAM_LANG_CHINESE_T: return {"zh_tw", 0x0404};
            case SCE_SYSTEM_PARAM_LANG_CHINESE_S: return {"zh_cn", 0x0804};
            case SCE_SYSTEM_PARAM_LANG_FINNISH: return {"fi_fi", 0x040b};
            case SCE_SYSTEM_PARAM_LANG_SWEDISH: return {"sv_se", 0x041d};
            case SCE_SYSTEM_PARAM_LANG_DANISH: return {"da_dk", 0x0406};
            case SCE_SYSTEM_PARAM_LANG_NORWEGIAN: return {"nb_no", 0x0414};
            case SCE_SYSTEM_PARAM_LANG_POLISH: return {"pl_pl", 0x0415};
            case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: return {"pt_br", 0x0416};
            case SCE_SYSTEM_PARAM_LANG_ENGLISH_GB: return {"en_gb", 0x0809};
            case SCE_SYSTEM_PARAM_LANG_TURKISH: return {"tr_tr", 0x041f};
            }
        }
        char message[128];
        std::snprintf(message, sizeof(message),
            "vita-system-locale-fallback locale=en_us langid=0409 result=%d language=%d",
            result, language);
        krkrvita_boot_trace(message);
        return {"en_us", 0x0409};
    }();
    return locale;
}

std::string narrow(const tjs_char* value) {
    return value ? std::string(tTJSNarrowStringHolder(value)) : std::string();
}

bool create_directory_tree(const std::string& path) {
    if (path.empty()) return false;
    std::string current;
    current.reserve(path.size());
    for (std::size_t index = 0; index < path.size(); ++index) {
        current += path[index];
        if (path[index] != '/' || current == "ux0:/") continue;
        if (current.size() > 1) sceIoMkdir(current.c_str(), 0777);
    }
    if (path.back() != '/') sceIoMkdir(path.c_str(), 0777);
    SceIoStat status{};
    return sceIoGetstat(path.c_str(), &status) >= 0 &&
           SCE_S_ISDIR(status.st_mode);
}

time_t to_time_t(const SceDateTime& date) {
    time_t result = 0;
    return sceRtcGetTime_t(&date, &result) >= 0 ? result : 0;
}

// engine.log sink. A line is copied into memory and a background thread
// appends the batch to the card every kLogFlushUs, so logging costs the engine
// thread no storage call and a hang still gets its last lines written. Lines
// marked flush are written before returning. A crash loses at most the last
// kLogFlushUs of ordinary lines.
constexpr SceUInt kLogFlushUs = 200 * 1000;
constexpr std::size_t kLogPendingLimit = 256 * 1024;

struct EngineLog {
    std::mutex mutex, writing;
    std::string pending;
    SceUID file = -1;
    bool threaded = false;

    void flush() {
        std::lock_guard<std::mutex> order(writing);
        std::string batch;
        {
            std::lock_guard<std::mutex> lock(mutex);
            batch.swap(pending);
        }
        if (batch.empty()) return;
        if (file < 0) {
            create_directory_tree(kDataRoot);
            file = sceIoOpen("ux0:data/krkrvita/engine.log",
                             SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
        }
        if (file >= 0) sceIoWrite(file, batch.data(), batch.size());
    }
};

EngineLog& engine_log() {
    // Never destroyed: the flush thread and the exit handler outlive statics.
    static EngineLog* const log = [] {
        auto* created = new EngineLog;
        std::atexit([] { engine_log().flush(); });
        try {
            std::thread([created] {
                for (;;) {
                    sceKernelDelayThread(kLogFlushUs);
                    created->flush();
                }
            }).detach();
            created->threaded = true;
        } catch (const std::system_error&) {
        }
        return created;
    }();
    return *log;
}

void append_log(const std::string& text, bool flush = false) {
    EngineLog& log = engine_log();
    std::size_t pending;
    {
        std::lock_guard<std::mutex> lock(log.mutex);
        log.pending += text;
        pending = log.pending.size();
    }
    if (flush || !log.threaded || pending >= kLogPendingLimit) log.flush();
}

} // namespace

void TVPGetMemoryInfo(TVPMemoryInfo& memory) {
    std::memset(&memory, 0, sizeof(memory));
    SceKernelFreeMemorySizeInfo free_memory{};
    free_memory.size = sizeof(free_memory);
    if (sceKernelGetFreeMemorySize(&free_memory) < 0) return;
    memory.MemFree = static_cast<unsigned long>(free_memory.size_user / 1024);
    memory.MemTotal = 256u * 1024u;
}

tjs_int TVPGetSystemFreeMemory() {
    TVPMemoryInfo memory{};
    TVPGetMemoryInfo(memory);
    return static_cast<tjs_int>(memory.MemFree / 1024);
}

tjs_int TVPGetSelfUsedMemory() { return 0; }

// The main loop waits out its 60 Hz frame deadline here; another thread's
// PostUserMessage ends the wait at once. KAG re-arms one-shot timers from
// their handlers, so a fixed sleep added up to one engine tick to every
// script timer period. A binary semaphore: posts during a long frame cost one
// early wake, not one empty loop each.
static const SceUID krkrvita_event_loop_wake =
    sceKernelCreateSema("krkrvita_event_loop", 0, 0, 1, nullptr);

extern "C" void krkrvita_yuri_wake_event_loop() {
    sceKernelSignalSema(krkrvita_event_loop_wake, 1);
}

extern "C" void krkrvita_yuri_wait_event_loop(std::uint32_t timeout_us) {
    SceUInt timeout = timeout_us;
    if (krkrvita_event_loop_wake < 0) sceKernelDelayThread(timeout_us);
    else sceKernelWaitSema(krkrvita_event_loop_wake, 1, &timeout);
}

extern "C" int TVPShowSimpleMessageBox(const char* text, const char* caption,
                                         unsigned int, const char**) {
    append_log(std::string(caption ? caption : "Kirikiri Vita") + ": " +
               (text ? text : "") + "\n", true);
    krkrvita_write_error(text ? text : "Kirikiri Vita error");
    return 0;
}

int TVPShowSimpleMessageBox(const ttstr& text, const ttstr& caption,
                            const std::vector<ttstr>& buttons) {
    std::vector<std::string> storage;
    std::vector<const char*> pointers;
    storage.reserve(buttons.size());
    pointers.reserve(buttons.size());
    for (const ttstr& button : buttons) storage.emplace_back(button.AsStdString());
    for (const std::string& button : storage) pointers.push_back(button.c_str());
    const std::string narrow_text = text.AsStdString();
    const std::string narrow_caption = caption.AsStdString();
    return TVPShowSimpleMessageBox(narrow_text.c_str(), narrow_caption.c_str(),
                                   pointers.size(), pointers.data());
}

int TVPShowSimpleInputBox(ttstr&, const ttstr&, const ttstr&,
                          const std::vector<ttstr>&) {
    return mrCancel;
}

std::vector<std::string> TVPGetDriverPath() {
    return {"ux0:data/krkrvita/games"};
}

std::vector<std::string> TVPGetAppStoragePath() { return {kDataRoot}; }

bool TVPCheckStartupPath(const std::string& path) {
    SceIoStat status{};
    return sceIoGetstat(path.c_str(), &status) >= 0;
}

std::string TVPGetPackageVersionString() { return "Kirikiri Vita 0.1"; }

void TVPExitApplication(int code) {
    if (Application) Application->Terminate();
    // Back to the OnVita game list rather than out of the application.
    sceAppMgrLoadExec("app0:eboot.bin", nullptr, nullptr);
    sceKernelExitProcess(code);
}

const std::string& TVPGetInternalPreferencePath() {
    static const std::string path = "ux0:data/krkrvita/";
    create_directory_tree(kDataRoot);
    return path;
}

bool TVPDeleteFile(const std::string& filename) {
    return sceIoRemove(filename.c_str()) >= 0;
}

bool TVPRenameFile(const std::string& from, const std::string& to) {
    return sceIoRename(from.c_str(), to.c_str()) >= 0;
}

bool TVPCopyFile(const std::string& from, const std::string& to) {
    const SceUID input = sceIoOpen(from.c_str(), SCE_O_RDONLY, 0);
    if (input < 0) return false;
    const SceUID output = sceIoOpen(to.c_str(),
                                    SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC,
                                    0666);
    if (output < 0) {
        sceIoClose(input);
        return false;
    }
    char buffer[64 * 1024];
    bool success = true;
    for (;;) {
        const SceSSize read_size = sceIoRead(input, buffer, sizeof(buffer));
        if (read_size < 0) {
            success = false;
            break;
        }
        if (read_size == 0) break;
        SceSSize offset = 0;
        while (offset < read_size) {
            const SceSSize written =
                sceIoWrite(output, buffer + offset, read_size - offset);
            if (written <= 0) {
                success = false;
                break;
            }
            offset += written;
        }
        if (!success) break;
    }
    sceIoClose(output);
    sceIoClose(input);
    return success;
}

void TVPShowIME(int, int, int, int) {}
void TVPHideIME() {}
void TVPFetchSDCardPermission() {}

void TVPRelinquishCPU() { sceKernelDelayThread(1000); }

void TVPPrintLog(const char* text) { if (text) append_log(text); }

void TVPConsoleLog(const ttstr& message, bool important) {
    append_log((important ? "[important] " : "") + message.AsStdString() + "\n",
               important);
}

void TVPOpenPatchLibUrl() {
    append_log("Patch repository URL requested; no Vita browser handoff is "
               "available in the backend runtime.\n");
}

bool TVP_stat(const char* name, tTVP_stat& result) {
    SceIoStat status{};
    if (!name || sceIoGetstat(name, &status) < 0) return false;
    result.st_mode = SCE_S_ISDIR(status.st_mode) ? S_IFDIR : S_IFREG;
    result.st_size = static_cast<uint64_t>(status.st_size);
    result.st_atime = static_cast<uint64_t>(to_time_t(status.st_atime));
    result.st_mtime = static_cast<uint64_t>(to_time_t(status.st_mtime));
    result.st_ctime = static_cast<uint64_t>(to_time_t(status.st_ctime));
    return true;
}

bool TVP_stat(const tjs_char* name, tTVP_stat& result) {
    const std::string path = narrow(name);
    return TVP_stat(path.c_str(), result);
}

void TVP_utime(const char* name, time_t modification_time) {
    if (!name) return;
    SceIoStat status{};
    sceRtcSetTime_t(&status.st_atime, modification_time);
    sceRtcSetTime_t(&status.st_mtime, modification_time);
    sceIoChstat(name, &status, SCE_CST_AT | SCE_CST_MT);
}

void TVPSendToOtherApp(const std::string&) {}
std::string TVPGetCurrentLanguage() { return system_locale().name; }
unsigned TVPGetCurrentLanguageID() { return system_locale().langid; }

tjs_uint32 TVPGetRoughTickCount32() {
    return static_cast<tjs_uint32>(sceKernelGetProcessTimeWide() / 1000u);
}

ttstr TVPGetPlatformName() { return TJS_W("PlayStation Vita"); }
ttstr TVPGetOSName() { return TJS_W("PlayStation Vita System Software"); }

bool TVPCreateFolders(const ttstr& folder) {
    return create_directory_tree(folder.AsStdString());
}

bool TVPWriteDataToFile(const ttstr& filepath, const void* data,
                        unsigned int length) {
    const std::string path = filepath.AsStdString();
    const std::string::size_type separator = path.find_last_of('/');
    if (separator != std::string::npos)
        create_directory_tree(path.substr(0, separator));
    const SceUID file = sceIoOpen(path.c_str(),
                                  SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC,
                                  0666);
    if (file < 0) return false;
    const auto* bytes = static_cast<const unsigned char*>(data);
    unsigned int offset = 0;
    while (offset < length) {
        const SceSSize written = sceIoWrite(file, bytes + offset, length - offset);
        if (written <= 0) {
            sceIoClose(file);
            return false;
        }
        offset += static_cast<unsigned int>(written);
    }
    sceIoSyncByFd(file, 0);
    sceIoClose(file);
    return true;
}

std::string TVPShowFileSelector(const std::string&, const std::string&,
                                std::string, bool) {
    return {};
}

void TVPProcessInputEvents() {}
