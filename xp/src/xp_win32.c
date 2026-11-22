// The slice of kernel32 that plugin DLLs and their C runtime start-up need.
#include "xp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define A(i) (args[i])
#define P(i) ((void*)(uintptr_t)args[i])
#define FN(name) static uint64_t name(uint32_t* args, void* user)
#define UNUSED (void)args; (void)user

// ---- heap: every block carries its size so HeapSize and HeapReAlloc work ----
typedef struct { uint32_t size, pad; } block;
void* xp_alloc(uint32_t size) {
    block* b = calloc(1, sizeof(block) + size);
    if (!b) return NULL;
    b->size = size;
    return b + 1;
}
static void xp_free(void* p) { if (p) free((block*)p - 1); }
FN(HeapAlloc) { UNUSED; return (uintptr_t)xp_alloc(A(2)); }
FN(HeapFree) { UNUSED; xp_free(P(2)); return 1; }
FN(HeapSize) { UNUSED; return ((block*)P(2) - 1)->size; }
FN(HeapReAlloc) {
    UNUSED;
    void* q = xp_alloc(A(3));
    uint32_t old = ((block*)P(2) - 1)->size;
    if (q) { memcpy(q, P(2), old < A(3) ? old : A(3)); xp_free(P(2)); }
    return (uintptr_t)q;
}
FN(VirtualAlloc) {
    UNUSED;
    void* p = xp_alloc((A(1) + 0xfff) & ~0xfffu);
    if (p && A(3) & 0xf0) xp_code(p, A(1));  // PAGE_EXECUTE*: the guest may generate code here
    return (uintptr_t)p;
}
FN(VirtualFree) { UNUSED; if (A(2) & 0x8000) xp_free(P(0)); return 1; }

// ---- thread local storage, single thread ----
static uint32_t tls[64], tls_used = 1, last_error;
FN(TlsAlloc) { UNUSED; return tls_used < 64 ? tls_used++ : 0xffffffff; }
FN(TlsGetValue) { UNUSED; return A(0) < 64 ? tls[A(0)] : 0; }
FN(TlsSetValue) { UNUSED; if (A(0) < 64) tls[A(0)] = A(1); return 1; }
FN(GetLastError) { UNUSED; return last_error; }
FN(SetLastError) { UNUSED; last_error = A(0); return 0; }
FN(InterlockedIncrement) { UNUSED; return ++*(int32_t*)P(0); }
FN(InterlockedDecrement) { UNUSED; return --*(int32_t*)P(0); }
FN(InterlockedExchange) { UNUSED; uint32_t* p = P(0); uint32_t old = *p; *p = A(1); return old; }

// ---- constants and no-ops ----
FN(zero) { UNUSED; return 0; }
FN(one) { UNUSED; return 1; }
FN(identity) { UNUSED; return A(0); }
FN(invalid_handle) { UNUSED; return 0xffffffff; }
FN(fake_module) { UNUSED; return 0x7c800000; }
FN(fake_heap) { UNUSED; return 0x1234; }
FN(GetACP) { UNUSED; return 1252; }
FN(GetOEMCP) { UNUSED; return 437; }
FN(GetTickCount) { UNUSED; return (uint32_t)(clock() * 1000ull / CLOCKS_PER_SEC); }
FN(QueryPerformanceCounter) { UNUSED; uint64_t v = (uint64_t)clock(); memcpy(P(0), &v, 8); return 1; }
FN(GetSystemTimeAsFileTime) { UNUSED; uint64_t v = 0x01d6d5a000000000ull; memcpy(P(0), &v, 8); return 0; }
FN(GetStartupInfo) { UNUSED; memset(P(0), 0, 68); *(uint32_t*)P(0) = 68; return 0; }
FN(GetCPInfo) { UNUSED; uint8_t* p = P(1); memset(p, 0, 20); p[0] = 1; p[4] = '?'; return 1; }
FN(GetCommandLineA) { UNUSED; return (uintptr_t)"game.exe"; }
FN(GetModuleFileNameA) { UNUSED; strcpy(P(1), "C:\\game\\game.exe"); return 16; }
FN(GetModuleFileNameW) {
    UNUSED;
    const char* s = "C:\\game\\game.exe"; uint16_t* out = P(1); uint32_t n = 0;
    for (; s[n]; ++n) out[n] = (uint8_t)s[n];
    out[n] = 0;
    return n;
}
FN(GetEnvironmentStringsW) { UNUSED; return (uintptr_t)xp_alloc(8); }
FN(FreeEnvironmentStringsW) { UNUSED; xp_free(P(0)); return 1; }
FN(ExitProcess) { UNUSED; xp_fail("plugin called ExitProcess"); return 0; }
FN(RaiseException) { UNUSED; xp_fail("plugin raised an exception"); return 0; }

// ---- text: ASCII is enough for C runtime start-up ----
static uint32_t wide_length(const uint16_t* s) { uint32_t n = 0; while (s[n]) ++n; return n; }
FN(WideCharToMultiByte) {
    UNUSED;
    const uint16_t* src = P(2); uint32_t n = A(3) == 0xffffffff ? wide_length(src) + 1 : A(3);
    if (!A(5)) return n;
    char* dst = P(4);
    for (uint32_t i = 0; i < n && i < A(5); ++i) dst[i] = src[i] < 0x80 ? (char)src[i] : '?';
    return n < A(5) ? n : A(5);
}
FN(MultiByteToWideChar) {
    UNUSED;
    const uint8_t* src = P(2); uint32_t n = A(3) == 0xffffffff ? strlen((const char*)src) + 1 : A(3);
    if (!A(5)) return n;
    uint16_t* dst = P(4);
    for (uint32_t i = 0; i < n && i < A(5); ++i) dst[i] = src[i];
    return n < A(5) ? n : A(5);
}
FN(GetStringTypeW) { UNUSED; memset(P(3), 0, 2 * A(2)); return 1; }
FN(LCMapStringW) {
    UNUSED;
    if (A(5)) memcpy(P(4), P(2), 2 * (A(3) < A(5) ? A(3) : A(5)));
    return A(3);
}

static const struct { const char* name; xp_host_fn fn; int nargs; } table[] = {
    {"HeapAlloc", HeapAlloc, 3}, {"HeapFree", HeapFree, 3}, {"HeapSize", HeapSize, 3}, {"HeapReAlloc", HeapReAlloc, 4},
    {"HeapCreate", fake_heap, 3}, {"HeapDestroy", one, 1}, {"GetProcessHeap", fake_heap, 0},
    {"VirtualAlloc", VirtualAlloc, 4}, {"VirtualFree", VirtualFree, 3},
    {"TlsAlloc", TlsAlloc, 0}, {"TlsFree", one, 1}, {"TlsGetValue", TlsGetValue, 1}, {"TlsSetValue", TlsSetValue, 2},
    {"GetLastError", GetLastError, 0}, {"SetLastError", SetLastError, 1},
    {"InterlockedIncrement", InterlockedIncrement, 1}, {"InterlockedDecrement", InterlockedDecrement, 1},
    {"InterlockedExchange", InterlockedExchange, 2},
    {"GetCurrentThreadId", one, 0}, {"GetCurrentProcessId", one, 0}, {"GetCurrentProcess", invalid_handle, 0},
    {"GetCommandLineA", GetCommandLineA, 0}, {"GetModuleFileNameA", GetModuleFileNameA, 3},
    {"GetModuleFileNameW", GetModuleFileNameW, 3}, {"GetModuleHandleW", fake_module, 1}, {"GetModuleHandleA", fake_module, 1},
    {"GetModuleHandleExW", zero, 3}, {"GetProcAddress", zero, 2}, {"LoadLibraryA", zero, 1}, {"LoadLibraryW", zero, 1},
    {"LoadLibraryExW", zero, 3}, {"SetHandleCount", identity, 1}, {"GetStdHandle", zero, 1}, {"GetFileType", zero, 1},
    {"GetStartupInfoA", GetStartupInfo, 1}, {"GetStartupInfoW", GetStartupInfo, 1},
    {"GetEnvironmentStringsW", GetEnvironmentStringsW, 0}, {"FreeEnvironmentStringsW", FreeEnvironmentStringsW, 1},
    {"GetEnvironmentStrings", zero, 0}, {"FreeEnvironmentStringsA", one, 1},
    {"WideCharToMultiByte", WideCharToMultiByte, 8}, {"MultiByteToWideChar", MultiByteToWideChar, 6},
    {"GetACP", GetACP, 0}, {"GetOEMCP", GetOEMCP, 0}, {"IsValidCodePage", one, 1}, {"GetCPInfo", GetCPInfo, 2},
    {"GetLocaleInfoA", zero, 4}, {"GetStringTypeW", GetStringTypeW, 4}, {"GetStringTypeA", zero, 5},
    {"LCMapStringW", LCMapStringW, 6}, {"LCMapStringA", zero, 6},
    {"InitializeCriticalSectionAndSpinCount", one, 2}, {"InitializeCriticalSection", zero, 1},
    {"EnterCriticalSection", zero, 1}, {"LeaveCriticalSection", zero, 1}, {"DeleteCriticalSection", zero, 1},
    {"QueryPerformanceCounter", QueryPerformanceCounter, 1}, {"GetTickCount", GetTickCount, 0},
    {"GetSystemTimeAsFileTime", GetSystemTimeAsFileTime, 1}, {"IsDebuggerPresent", zero, 0},
    {"SetUnhandledExceptionFilter", zero, 1}, {"UnhandledExceptionFilter", zero, 1}, {"Sleep", zero, 1},
    {"ExitProcess", ExitProcess, 1}, {"TerminateProcess", ExitProcess, 2}, {"RaiseException", RaiseException, 4},
    {"RtlUnwind", zero, 4}, {"WriteFile", one, 5}, {"EncodePointer", identity, 1}, {"DecodePointer", identity, 1},
    {"IsProcessorFeaturePresent", zero, 1}, {"OutputDebugStringW", zero, 1}, {"FlushFileBuffers", one, 1},
    {"GetConsoleCP", zero, 0}, {"GetConsoleMode", zero, 2}, {"SetStdHandle", one, 2}, {"SetFilePointerEx", zero, 5},
    {"WriteConsoleW", zero, 5}, {"CloseHandle", one, 1}, {"CreateFileW", invalid_handle, 7},
};

uint32_t xp_win32(const char* dll, const char* name) {
    (void)dll;
    static uint32_t address[sizeof table / sizeof *table];
    for (size_t i = 0; i < sizeof table / sizeof *table; ++i)
        if (!strcmp(table[i].name, name)) {
            if (!address[i]) address[i] = xp_host(name, table[i].fn, NULL, table[i].nargs, XP_STDCALL);
            return address[i];
        }
    return 0;
}
