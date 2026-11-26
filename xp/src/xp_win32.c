// Dispatch for synthetic Windows system DLLs and process-wide Win32 services.
#include "xp_win32.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif

void xp_set_error(uint32_t error) { *(uint32_t*)(xp_teb() + 0x34) = error; }
uint32_t xp_error(uint32_t error, uint32_t result) { xp_set_error(error); return result; }

uint32_t xp_errno(int error) {
    switch (error) {
    case ENOENT: return WIN_FILE_NOT_FOUND;
    case ENOTDIR: return WIN_PATH_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return WIN_ACCESS_DENIED;
    case EBADF: return WIN_INVALID_HANDLE;
    case ENOMEM: return WIN_NOT_ENOUGH_MEMORY;
    case EEXIST: return WIN_ALREADY_EXISTS;
    case ENOSPC: return WIN_DISK_FULL;
    case ENOTEMPTY: return WIN_DIR_NOT_EMPTY;
    default: return WIN_INVALID_PARAMETER;
    }
}

enum { HANDLE_BITS = 9, HANDLE_SLOTS = 1 << HANDLE_BITS };
static struct { xp_handle* object; uint32_t generation; } handles[HANDLE_SLOTS];
static pthread_mutex_t handle_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t handle_insert(xp_handle* h) {
    for (unsigned i = 0; i < HANDLE_SLOTS; ++i) {
        if (handles[i].object) continue;
        handles[i].generation = (handles[i].generation + 1) % (1 << (28 - HANDLE_BITS));
        if (!handles[i].generation) handles[i].generation = 1;
        handles[i].object = h;
        ++h->refs;
        uint32_t id = (handles[i].generation << HANDLE_BITS) | i;
        return id;
    }
    return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
}

uint32_t xp_handle_new(xp_handle* h, unsigned type, void (*destroy)(xp_handle*)) {
    pthread_mutex_lock(&handle_lock);
    if (!h->refs || !h->type) { h->type = type; h->destroy = destroy; }
    uint32_t id = handle_insert(h);
    pthread_mutex_unlock(&handle_lock);
    return id;
}

uint32_t xp_handle_named(const char* name, unsigned type, uint32_t* error) {
    uint32_t id = 0;
    *error = WIN_FILE_NOT_FOUND;
    if (!name || !*name) return 0;
    pthread_mutex_lock(&handle_lock);
    for (unsigned i = 0; i < HANDLE_SLOTS; ++i) {
        xp_handle* h = handles[i].object;
        if (!h || !h->name || strcmp(h->name, name)) continue;
        *error = WIN_INVALID_HANDLE;
        if (h->type == type) {
            id = handle_insert(h);
            *error = id ? WIN_ALREADY_EXISTS : WIN_NOT_ENOUGH_MEMORY;
        }
        break;
    }
    pthread_mutex_unlock(&handle_lock);
    return id;
}

static xp_handle* handle_find(uint32_t id, unsigned type) {
    unsigned slot = id & (HANDLE_SLOTS - 1);
    xp_handle* h = handles[slot].object;
    if (!h || handles[slot].generation != id >> HANDLE_BITS || (type && h->type != type)) return NULL;
    return h;
}

xp_handle* xp_handle_get(uint32_t id, unsigned type) {
    pthread_mutex_lock(&handle_lock);
    xp_handle* h = handle_find(id, type);
    if (h) ++h->refs;
    pthread_mutex_unlock(&handle_lock);
    if (!h) xp_set_error(WIN_INVALID_HANDLE);
    return h;
}

void xp_handle_put(xp_handle* h) {
    pthread_mutex_lock(&handle_lock);
    unsigned refs = --h->refs;
    pthread_mutex_unlock(&handle_lock);
    if (!refs) h->destroy(h);
}

int xp_handle_close(uint32_t id, unsigned type) {
    pthread_mutex_lock(&handle_lock);
    xp_handle* h = handle_find(id, type);
    if (h && (type || (h->type != XP_FIND && h->type < XP_REGKEY))) handles[id & (HANDLE_SLOTS - 1)].object = NULL;
    else h = NULL;
    pthread_mutex_unlock(&handle_lock);
    if (!h) return xp_error(WIN_INVALID_HANDLE, 0);
    xp_handle_put(h);
    return 1;
}

FN(CloseHandle) { return xp_handle_close(A(0), 0); }
FN(DuplicateHandle) {
    if (A(0) != UINT32_MAX || A(2) != UINT32_MAX || !P(3)) return xp_error(WIN_INVALID_PARAMETER, 0);
    xp_handle* h = xp_handle_get(A(1), 0);
    if (!h) return 0;
    uint32_t duplicate = (h->type == XP_FIND || h->type >= XP_REGKEY) ? xp_error(WIN_INVALID_HANDLE, 0) : xp_handle_new(h, h->type, h->destroy);
    if (A(6) & 1) xp_handle_close(A(1), 0);
    xp_handle_put(h);
    if (!duplicate) return 0;
    *(uint32_t*)P(3) = duplicate;
    return 1;
}

uint64_t xp_ticks(void) {
#ifdef __vita__
    // newlib's clock_gettime costs about 6 us a call here, sceKernelGetProcessTimeWide 0.7 us.
    return sceKernelGetProcessTimeWide() * 1000;
#else
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
#endif
}

FN(GetLastError) { return *(uint32_t*)(xp_teb() + 0x34); }
FN(SetLastError) { xp_set_error(A(0)); return 0; }
FN(GetCurrentThreadId) { return xp_thread_id(); }
FN(GetCurrentProcessId) { return 1; }
FN(GetCurrentProcess) { return UINT32_MAX; }
FN(GetCurrentThread) { return UINT32_MAX - 1; }
FN(GetTickCount) { return (uint32_t)(xp_ticks() / 1000000); }
FN(GetTickCount64) { return xp_ticks() / 1000000; }
FN(QueryPerformanceCounter) { uint64_t count = xp_ticks(); memcpy(P(0), &count, 8); return 1; }
FN(QueryPerformanceFrequency) { uint64_t rate = 1000000000; memcpy(P(0), &rate, 8); return 1; }
FN(GetSystemTimeAsFileTime) {
    struct timespec t = {0};
    clock_gettime(CLOCK_REALTIME, &t);
    uint64_t ticks = (t.tv_sec + INT64_C(11644473600)) * 10000000 + t.tv_nsec / 100;
    memcpy(P(0), &ticks, 8);
    return 0;
}

FN(GetSystemTime) {
    time_t t = time(NULL);
    struct tm tm;
    if (!gmtime_r(&t, &tm)) return 0;
    uint16_t system_time[] = {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_wday, tm.tm_mday,
                              tm.tm_hour, tm.tm_min, tm.tm_sec, 0};
    memcpy(P(0), system_time, sizeof system_time);
    return 0;
}
FN(GetLocalTime) {
    time_t t = time(NULL);
    struct tm tm;
    if (!localtime_r(&t, &tm)) return 0;
    uint16_t system_time[] = {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_wday, tm.tm_mday,
                              tm.tm_hour, tm.tm_min, tm.tm_sec, 0};
    memcpy(P(0), system_time, sizeof system_time);
    return 0;
}
FN(GetSystemInfo) {
    uint32_t info[] = {0, 4096, 0x10000, 0x7ffeffff, 1, 1, 586, 0x10000, 6};
    memcpy(P(0), info, sizeof info);
    return 0;
}

FN(GetStartupInfo) { memset(P(0), 0, 68); *(uint32_t*)P(0) = 68; return 0; }
FN(IsDebuggerPresent) { return 0; }
FN(IsProcessorFeaturePresent) {
    return A(0) == 2 || A(0) == 8; // CMPXCHG8B, RDTSC (see my_cpuid)
}
FN(GetVersion) { return 0x00000106; } // NT 6.1
FN(GetVersionEx) {
    uint32_t* v = P(0);
    unsigned basic = !user ? 148 : 276, extended = basic + 8;
    if (!v || (v[0] != basic && v[0] != extended)) return xp_error(WIN_INVALID_PARAMETER, 0);
    memset(v + 1, 0, v[0] - 4);
    v[1] = 6; v[2] = 1; v[3] = 7601; v[4] = 2;
    return 1;
}
FN(GetVersionExA) { return GetVersionEx(args, NULL); }
FN(GetVersionExW) { return GetVersionEx(args, (void*)1); }
FN(EncodePointer) { return A(0) ^ 0xa5b35719; }
FN(OutputDebugStringA) { if (P(0)) fputs(P(0), stderr); return 0; }
FN(OutputDebugStringW) {
    char* s = xp_utf8(W(0));
    if (s) { fputs(s, stderr); free(s); }
    return 0;
}
FN(ExitProcess) { xp_failf("plugin called ExitProcess(%lu)", (unsigned long)A(0)); return 0; }
FN(TerminateProcess) {
    if (A(0) != UINT32_MAX) return xp_error(WIN_INVALID_HANDLE, 0);
    return ExitProcess(args + 1, NULL);
}
FN(SetHandleCount) { return A(0); }
FN(RtlUnwind) { xp_unwind(args); return A(3); }

static uint32_t exception_filter;
FN(SetUnhandledExceptionFilter) {
    return __atomic_exchange_n(&exception_filter, A(0), __ATOMIC_SEQ_CST);
}
FN(UnhandledExceptionFilter) {
    uint32_t filter = __atomic_load_n(&exception_filter, __ATOMIC_SEQ_CST), result = 0;
    if (filter) xp_callv(filter, &result, 1, args);
    return result;
}
FN(RaiseException) {
    xp_raise_exception(args, __atomic_load_n(&exception_filter, __ATOMIC_SEQ_CST));
    return 0;
}

static xp_win_api process_api[] = {
    API(CloseHandle, 1), API(DuplicateHandle, 7),
    API(GetLastError, 0), API(SetLastError, 1), API(GetCurrentThreadId, 0), API(GetCurrentThread, 0),
    API(GetCurrentProcessId, 0), API(GetCurrentProcess, 0), API(GetTickCount, 0), API(GetTickCount64, 0),
    API(QueryPerformanceCounter, 1), API(QueryPerformanceFrequency, 1), API(GetSystemTimeAsFileTime, 1),
    ALIAS(GetSystemTimePreciseAsFileTime, GetSystemTimeAsFileTime, 1), API(GetSystemTime, 1), API(GetLocalTime, 1),
    API(GetSystemInfo, 1), ALIAS(GetNativeSystemInfo, GetSystemInfo, 1),
    ALIAS(GetStartupInfoA, GetStartupInfo, 1), ALIAS(GetStartupInfoW, GetStartupInfo, 1),
    API(GetVersion, 0), API(GetVersionExA, 1), API(GetVersionExW, 1), API(IsDebuggerPresent, 0),
    API(IsProcessorFeaturePresent, 1), API(EncodePointer, 1), ALIAS(DecodePointer, EncodePointer, 1),
    API(OutputDebugStringA, 1), API(OutputDebugStringW, 1), API(ExitProcess, 1), API(TerminateProcess, 2),
    API(SetHandleCount, 1), API(SetUnhandledExceptionFilter, 1), API(UnhandledExceptionFilter, 1),
    API(RaiseException, 4), API(RtlUnwind, 4), END
};

enum { KERNEL = 1, CRT_DLL, USER, REGISTRY, COM, AUTOMATION, GDI, SHELL, DIALOG, WINMM,
       XINPUT_11, XINPUT_13, XINPUT_14, XINPUT_910, DINPUT, GDIPLUS };
static const struct { const char* name; unsigned group; } systems[] = {
    {"kernel32", KERNEL}, {"kernelbase", KERNEL}, {"ntdll", KERNEL},
    {"msvcrt", CRT_DLL}, {"msvcr70", CRT_DLL}, {"msvcr71", CRT_DLL}, {"msvcr80", CRT_DLL},
    {"msvcr90", CRT_DLL}, {"msvcr100", CRT_DLL}, {"msvcr110", CRT_DLL}, {"msvcr120", CRT_DLL},
    {"ucrtbase", CRT_DLL}, {"vcruntime140", CRT_DLL}, {"vcruntime140_1", CRT_DLL},
    {"user32", USER}, {"advapi32", REGISTRY}, {"ole32", COM}, {"combase", COM}, {"oleaut32", AUTOMATION},
    {"gdi32", GDI}, {"shell32", SHELL}, {"comdlg32", DIALOG}, {"winmm", WINMM},
    {"xinput1_1", XINPUT_11}, {"xinput1_2", XINPUT_11}, {"xinput1_3", XINPUT_13},
    {"xinput1_4", XINPUT_14}, {"xinput9_1_0", XINPUT_910}, {"dinput8", DINPUT}, {"gdiplus", GDIPLUS}
};

static const char* dll_basename(const char* dll) {
    const char* name = dll;
    for (const char* p = dll; *p; ++p) if (*p == '/' || *p == '\\') name = p + 1;
    return name;
}

uint32_t xp_system_module(const char* dll) {
    if (!dll) return 0;
    const char* name = dll_basename(dll);
    size_t len = strlen(name);
    if (len > 4 && !strcasecmp(name + len - 4, ".dll")) len -= 4;
    for (unsigned i = 0; i < sizeof systems / sizeof *systems; ++i)
        if (strlen(systems[i].name) == len && !strncasecmp(name, systems[i].name, len)) return 0x100 + i;
    if (!strncasecmp(name, "api-ms-win-crt-", 15)) return xp_system_module("ucrtbase");
    if (!strncasecmp(name, "api-ms-win-core-", 16)) return xp_system_module("kernelbase");
    return 0;
}

const char* xp_system_name(uint32_t module) {
    unsigned i = module - 0x100;
    return i < sizeof systems / sizeof *systems ? systems[i].name : NULL;
}

uint32_t xp_system_proc(uint32_t module, const char* name) {
    unsigned i = module - 0x100;
    if (i >= sizeof systems / sizeof *systems || GUEST(name) <= UINT16_MAX) return 0;
    xp_win_api* kernel[] = {process_api, xp_memory_api, xp_sync_api, xp_files_api, xp_text_api, xp_module_api, NULL};
    xp_win_api* other[6] = {0};
    unsigned group = systems[i].group;
    switch (group) {
    case CRT_DLL: other[0] = xp_crt_api; break;
    case USER: other[0] = xp_user_api; other[1] = xp_user_desktop_api; break;
    case REGISTRY: other[0] = xp_registry_api; break;
    case COM: other[0] = xp_com_api; break;
    case AUTOMATION: other[0] = xp_automation_api; break;
    case GDI: other[0] = xp_gdi_api; break;
    case SHELL: other[0] = xp_shell_api; break;
    case DIALOG: other[0] = xp_dialog_api; break;
    case WINMM: other[0] = xp_winmm_api; break;
    case DINPUT: other[0] = xp_dinput_api; break;
    case GDIPLUS:
        other[0] = gp_geom_api;
        other[1] = gp_paint_api;
        other[2] = gp_image_api;
        other[3] = gp_graphics_api;
        other[4] = gp_text_api;
        break;
    case XINPUT_11: case XINPUT_13: case XINPUT_14: case XINPUT_910: {
        unsigned n = 0;
        other[n++] = xp_xinput_api;
        other[n++] = group == XINPUT_14 ? xp_xinput_audio_api : xp_xinput_dsound_api;
        if (group != XINPUT_910) other[n++] = xp_xinput_enable_api;
        if (group == XINPUT_13 || group == XINPUT_14) other[n++] = xp_xinput_extended_api;
        break;
    }
    }
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    xp_win_api** tables = group == KERNEL ? kernel : other;
    for (; *tables; ++tables) {
        for (xp_win_api* api = *tables; api->name; ++api) {
            if (strcmp(name, api->name)) continue;
            pthread_mutex_lock(&lock);
            if (!api->address) api->address = xp_host(name, api->fn, NULL, api->nargs, api->convention);
            uint32_t address = api->address;
            pthread_mutex_unlock(&lock);
            return address;
        }
    }
    return 0;
}

uint32_t xp_win32(const char* dll, const char* name) {
    return xp_system_proc(xp_system_module(dll), name);
}
