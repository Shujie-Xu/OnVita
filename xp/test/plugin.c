#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <oleauto.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
#define EXPORT __declspec(dllexport)
static HMODULE self;
static DWORD tls, fls;
static volatile LONG cleaned;
static HANDLE signal_event;
static CRITICAL_SECTION cs;

static void CALLBACK cleanup(void* data) {
    if ((uintptr_t)data == 42) InterlockedIncrement(&cleaned);
}

static DWORD WINAPI worker(void* param) {
    EnterCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    if (TlsGetValue(tls) || GetLastError() || !TlsSetValue(tls, param) ||
        !FlsSetValue(fls, (void*)42) || !SetEvent(signal_event)) return 90;
    SetLastError(101);
    return GetLastError() == 101 && TlsGetValue(tls) == param ? 42 : 91;
}

BOOL WINAPI DllMain(HINSTANCE dll, DWORD reason, void* reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        self = dll;
        tls = TlsAlloc();
        fls = FlsAlloc(cleanup);
        return tls != TLS_OUT_OF_INDEXES && fls != FLS_OUT_OF_INDEXES;
    }
    return TRUE;
}

static int memory(void) {
    HANDLE heap = HeapCreate(0, 0, 1024);
    char* p = HeapAlloc(heap, HEAP_ZERO_MEMORY, 23);
    CHECK(heap && p && !p[22] && HeapSize(heap, 0, p) == 23);
    strcpy(p, "retain");
    p = HeapReAlloc(heap, HEAP_ZERO_MEMORY, p, 400);
    CHECK(p && !strcmp(p, "retain") && !p[399]);
    CHECK(HeapFree(heap, 0, p) && HeapDestroy(heap));

    HGLOBAL move = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 32);
    p = GlobalLock(move);
    CHECK(move && p && !*p && GlobalSize(move) == 32);
    CHECK(!GlobalUnlock(move) && !GetLastError() && !GlobalFree(move));

    char* address = VirtualAlloc(NULL, 8192, MEM_RESERVE, PAGE_READWRITE);
    CHECK(address && !((uintptr_t)address & 65535));
    MEMORY_BASIC_INFORMATION q;
    CHECK(VirtualQuery(address, &q, sizeof q) == sizeof q && q.State == MEM_RESERVE && q.RegionSize == 8192);
    CHECK(VirtualAlloc(address + 4096, 1, MEM_COMMIT, PAGE_READWRITE) == address + 4096);
    CHECK(address[4096] == 0);
    address[4096] = 5;
    DWORD old;
    CHECK(VirtualProtect(address + 4096, 1, PAGE_READONLY, &old) && old == PAGE_READWRITE);
    CHECK(VirtualQuery(address + 4096, &q, sizeof q) && q.Protect == PAGE_READONLY);
    CHECK(VirtualFree(address + 4096, 1, MEM_DECOMMIT));
    CHECK(VirtualAlloc(address + 4096, 4096, MEM_COMMIT, PAGE_READWRITE) == address + 4096 && !address[4096]);
    CHECK(VirtualFree(address, 0, MEM_RELEASE));
    return 0;
}

static int strings(void) {
    const struct { unsigned cp; const char* bytes; wchar_t ch; } cases[] = {
        {932, "\x93\xfa", 0x65e5}, {936, "\xd6\xd0", 0x4e2d}, {65001, "\xe6\x97\xa5", 0x65e5}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        wchar_t w[3];
        char text[5];
        CHECK(MultiByteToWideChar(cases[i].cp, MB_ERR_INVALID_CHARS, cases[i].bytes, -1, NULL, 0) == 2);
        CHECK(MultiByteToWideChar(cases[i].cp, 0, cases[i].bytes, -1, w, 3) == 2 && w[0] == cases[i].ch);
        CHECK(WideCharToMultiByte(cases[i].cp, 0, w, -1, text, 5, NULL, NULL) > 1 && !strcmp(text, cases[i].bytes));
    }
    wchar_t pair[3];
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "\xf0\x9f\x98\x80", -1, pair, 3) == 3);
    CHECK(pair[0] == 0xd83d && pair[1] == 0xde00);
    CHECK(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, "\xc0\xaf", -1, pair, 3));
    CHECK(GetLastError() == ERROR_NO_UNICODE_TRANSLATION);
    CHECK(!MultiByteToWideChar(932, 0, "\x93\xfa", -1, pair, 1) && GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, L"AbC", -1, L"aBc", -1) == CSTR_EQUAL);
    CHECK(LCMapStringW(LOCALE_USER_DEFAULT, LCMAP_UPPERCASE, L"\x00e9", -1, pair, 3) == 2 && pair[0] == 0xc9);
    WORD types[2];
    CHECK(GetStringTypeW(CT_CTYPE1, L"a9", 2, types) && (types[0] & C1_ALPHA) && (types[1] & C1_DIGIT));
    CHECK(GetStringTypeW(CT_CTYPE3, L"\x30ab\x65e5", 2, types) &&
          (types[0] & C3_KATAKANA) && (types[1] & C3_IDEOGRAPH));
    CHECK(GetStringTypeA(0x0411, CT_CTYPE3, "\x83\x4a", 2, types) && (types[0] & C3_KATAKANA));
    CHECK(!GetStringTypeW(3, L"a", 1, types) && GetLastError() == ERROR_INVALID_PARAMETER);
    return 0;
}

typedef struct {
    HANDLE ready, exit;
    DWORD slot;
} fls_worker_args;

static DWORD WINAPI fls_worker(void* input) {
    fls_worker_args* params = input;
    if (!FlsSetValue(params->slot, (void*)42) || !SetEvent(params->ready)) return 1;
    return WaitForSingleObject(params->exit, 2000);
}

static int threading(void) {
    SLIST_HEADER list;
    SLIST_ENTRY one, two;
    InitializeSListHead(&list);
    CHECK(!QueryDepthSList(&list) && !InterlockedPushEntrySList(&list, &one));
    CHECK(InterlockedPushEntrySList(&list, &two) == &one && QueryDepthSList(&list) == 2);
    CHECK(InterlockedFlushSList(&list) == &two && two.Next == &one && !QueryDepthSList(&list));
    CHECK(TlsSetValue(tls, (void*)18));
    signal_event = CreateEventW(NULL, FALSE, FALSE, L"xp-test");
    HANDLE second = OpenEventA(EVENT_MODIFY_STATE, FALSE, "xp-test");
    CHECK(signal_event && second && WaitForSingleObject(signal_event, 1) == WAIT_TIMEOUT);
    InitializeCriticalSection(&cs);
    EnterCriticalSection(&cs);
    CHECK(TryEnterCriticalSection(&cs));
    DWORD thread_id;
    HANDLE thread = CreateThread(NULL, 0, worker, (void*)23, CREATE_SUSPENDED, &thread_id);
    CHECK(thread && thread_id != GetCurrentThreadId() && ResumeThread(thread) == 1);
    LeaveCriticalSection(&cs);
    LeaveCriticalSection(&cs);
    CHECK(WaitForSingleObject(signal_event, 2000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(second, 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0);
    DWORD code;
    CHECK(GetExitCodeThread(thread, &code) && code == 42 && cleaned == 1);
    CHECK(TlsGetValue(tls) == (void*)18 && CloseHandle(thread) && CloseHandle(second) && CloseHandle(signal_event));
    DeleteCriticalSection(&cs);
    fls_worker_args params = {CreateEventA(NULL, TRUE, FALSE, NULL), CreateEventA(NULL, TRUE, FALSE, NULL),
                             FlsAlloc(cleanup)};
    CHECK(params.ready && params.exit && params.slot != FLS_OUT_OF_INDEXES);
    CHECK(FlsSetValue(params.slot, (void*)42));
    thread = CreateThread(NULL, 0, fls_worker, &params, 0, NULL);
    CHECK(thread && WaitForSingleObject(params.ready, 2000) == WAIT_OBJECT_0);
    CHECK(FlsFree(params.slot) && cleaned == 3);
    CHECK(SetEvent(params.exit) && WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0 && cleaned == 3);
    CHECK(GetExitCodeThread(thread, &code) && code == WAIT_OBJECT_0);
    CHECK(CloseHandle(thread) && CloseHandle(params.ready) && CloseHandle(params.exit));
    HANDLE locks[] = {CreateMutexA(NULL, TRUE, NULL), CreateSemaphoreA(NULL, 0, 1, NULL)};
    CHECK(locks[0] && locks[1] && ReleaseSemaphore(locks[1], 1, NULL));
    CHECK(WaitForMultipleObjects(2, locks, TRUE, 50) == WAIT_OBJECT_0);
    CHECK(ReleaseMutex(locks[0]) && ReleaseMutex(locks[0]) && CloseHandle(locks[0]) && CloseHandle(locks[1]));
    return 0;
}

static int files(void) {
    const wchar_t path[] = L"xp-fixture-\x65e5.txt";
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_SHARING_VIOLATION);
    CHECK(!DeleteFileW(path) && GetLastError() == ERROR_SHARING_VIOLATION);
    DWORD n;
    LARGE_INTEGER at;
    at.QuadPart = 0;
    char data[7] = "";
    CHECK(WriteFile(f, "verify", 6, &n, NULL) && n == 6 && GetFileSize(f, NULL) == 6);
    CHECK(SetFilePointerEx(f, at, &at, FILE_BEGIN) && !at.QuadPart);
    CHECK(ReadFile(f, data, 6, &n, NULL) && n == 6 && !strcmp(data, "verify"));
    CHECK(CloseHandle(f));
    WIN32_FIND_DATAW found;
    f = FindFirstFileW(L"xp-fixture-?.txt", &found);
    CHECK(f != INVALID_HANDLE_VALUE && found.nFileSizeLow == 6 && found.cFileName[11] == 0x65e5 && FindClose(f));
    CHECK(DeleteFileW(path));

    wchar_t cwd[1024];
    CHECK(GetCurrentDirectoryW(1024, cwd) < 1024 && *cwd);
    CHECK(CreateDirectoryW(L"xp-fixture-dir", NULL) && SetCurrentDirectoryW(L"xp-fixture-dir"));
    FILE* out = fopen("relative.txt", "w");
    CHECK(out && fputs("guest", out) >= 0 && !fclose(out));
    FILE* in = _wfopen(L"relative.txt", L"r");
    CHECK(in && fgetc(in) == 'g' && !fclose(in));
    CHECK(SetCurrentDirectoryW(cwd));
    CHECK(GetFileAttributesW(L"relative.txt") == INVALID_FILE_ATTRIBUTES);
    CHECK(DeleteFileW(L"xp-fixture-dir/relative.txt") && RemoveDirectoryW(L"xp-fixture-dir"));
    return 0;
}

typedef struct {
    HANDLE ready, run;
    FARPROC proc;
} module_worker_args;

static DWORD WINAPI module_worker(void* input) {
    module_worker_args* params = input;
    if (!SetEvent(params->ready) || WaitForSingleObject(params->run, 2000) != WAIT_OBJECT_0) return 1;
    return params->proc() == 21 && params->proc() == 22 ? 0 : 2;
}

static int modules(void) {
    HMODULE module;
    wchar_t filename[260];
    MEMORY_BASIC_INFORMATION page;
    DWORD old;
    CHECK(VirtualQuery((void*)modules, &page, sizeof page) == sizeof page &&
          page.Type == MEM_IMAGE && page.State == MEM_COMMIT && page.AllocationBase == self &&
          page.Protect == PAGE_EXECUTE_READ);
    CHECK(VirtualProtect((void*)modules, 1, PAGE_EXECUTE_READWRITE, &old) && old == PAGE_EXECUTE_READ);
    CHECK(VirtualProtect((void*)modules, 1, PAGE_EXECUTE_READ, &old) && old == PAGE_EXECUTE_READWRITE);
    CHECK(GetModuleHandleA("xp_c.dll") == self && GetModuleFileNameW(self, filename, 260));
    CHECK(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             (const wchar_t*)modules, &module) && module == self);
    HMODULE kernel = GetModuleHandleW(L"KeRnEl32.DLL");
    CHECK(kernel && GetProcAddress(kernel, "VirtualAlloc"));
    CHECK(!GetProcAddress(kernel, "UnknownProcedureForFixture") && GetLastError() == ERROR_PROC_NOT_FOUND);
    module_worker_args params = {CreateEventA(NULL, TRUE, FALSE, NULL), CreateEventA(NULL, TRUE, FALSE, NULL), NULL};
    CHECK(params.ready && params.run);
    HANDLE thread = CreateThread(NULL, 0, module_worker, &params, 0, NULL);
    CHECK(thread && WaitForSingleObject(params.ready, 2000) == WAIT_OBJECT_0);
    HMODULE dependency = LoadLibraryW(L"xp_dep.dll");
    CHECK(dependency);
    params.proc = GetProcAddress(dependency, (const char*)1);
    CHECK(params.proc && params.proc() == 21 && params.proc() == 22);
    CHECK(SetEvent(params.run) && WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0);
    DWORD code;
    CHECK(GetExitCodeThread(thread, &code) && code == 0);
    CHECK(CloseHandle(thread) && CloseHandle(params.ready) && CloseHandle(params.run) && FreeLibrary(dependency));
    for (int i = 0; i < 65; ++i) {
        dependency = LoadLibraryA("xp_dep.dll");
        CHECK(dependency);
        FARPROC proc = GetProcAddress(dependency, (const char*)1);
        CHECK(proc && proc() == 21 && FreeLibrary(dependency));
    }
    return 0;
}

static int process(void) {
    LARGE_INTEGER counter, freq;
    FILETIME now;
    CHECK(QueryPerformanceCounter(&counter) && QueryPerformanceFrequency(&freq) && counter.QuadPart > 0 && freq.QuadPart > 0);
    GetSystemTimeAsFileTime(&now);
    CHECK(now.dwHighDateTime > 0x01d00000);
    CHECK(GetCommandLineA() && GetCommandLineW());
    CHECK(SetEnvironmentVariableW(L"XP_FIXTURE", L"\x65e5"));
    wchar_t text[8];
    CHECK(GetEnvironmentVariableW(L"xp_fixture", text, 8) == 1 && text[0] == 0x65e5);
    wchar_t* env = GetEnvironmentStringsW();
    CHECK(env && *env && FreeEnvironmentStringsW(env) && SetEnvironmentVariableW(L"XP_FIXTURE", NULL));

    HKEY key;
    DWORD disposition, value = 43, size = sizeof value, type;
    CHECK(!RegCreateKeyExW(HKEY_CURRENT_USER, L"xp\\fixture", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &key, &disposition));
    CHECK(!RegSetValueExA(key, "answer", 0, REG_DWORD, (const BYTE*)&value, size));
    value = 0;
    CHECK(!RegQueryValueExW(key, L"ANSWER", NULL, &type, (BYTE*)&value, &size) && value == 43 && type == REG_DWORD);
    CHECK(!RegCloseKey(key));

    CHECK(CoInitializeEx(NULL, COINIT_MULTITHREADED) == S_OK);
    GUID guid;
    CHECK(CLSIDFromString(L"{01234567-89AB-CDEF-0123-456789ABCDEF}", &guid) == S_OK && guid.Data1 == 0x01234567);
    CoUninitialize();
    VARIANT a, b;
    VariantInit(&a); VariantInit(&b);
    a.vt = VT_BSTR;
    a.bstrVal = SysAllocStringLen(L"a\0b", 3);
    CHECK(a.bstrVal && VariantCopy(&b, &a) == S_OK && a.bstrVal != b.bstrVal && SysStringLen(b.bstrVal) == 3);
    CHECK(VariantClear(&a) == S_OK && VariantClear(&b) == S_OK);

    char formatted[32];
    void* p = malloc(16);
    CHECK(p && _snprintf(formatted, sizeof formatted, "%s %04d %.1f", "crt", 8, 2.5) == 12);
    CHECK(!strcmp(formatted, "crt 0008 2.5"));
    free(p);
    return 0;
}

typedef struct seh_frame { struct seh_frame* prior; void* handler; } seh_frame;
static int continued;
static EXCEPTION_DISPOSITION __cdecl seh_handler(EXCEPTION_RECORD* r, void* frame, CONTEXT* c, void* dispatcher) {
    (void)frame;
    (void)dispatcher;
    if (r->ExceptionCode != 0x2468ace1 || r->NumberParameters != 1 || r->ExceptionInformation[0] != 23)
        return ExceptionContinueSearch;
    continued = c->Eip != 0 && c->Esp != 0;
    return ExceptionContinueExecution;
}

static int exceptions(void) {
    seh_frame frame;
    __asm__ volatile("movl %%fs:0, %0" : "=r"(frame.prior));
    frame.handler = seh_handler;
    __asm__ volatile("movl %0, %%fs:0" :: "r"(&frame) : "memory");
    ULONG_PTR value = 23;
    RaiseException(0x2468ace1, 0, 1, &value);
    __asm__ volatile("movl %0, %%fs:0" :: "r"(frame.prior) : "memory");
    CHECK(continued);
    return 0;
}

__declspec(dllimport) int MissingForTest(void);

EXPORT int xp_test(void) {
    int code;
    if ((code = memory()) || (code = strings()) || (code = threading()) || (code = files()) ||
        (code = modules()) || (code = process()) || (code = exceptions())) return code;
    return 0;
}
EXPORT int xp_missing(void) { return MissingForTest(); }
