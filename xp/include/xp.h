// xp: runs 32-bit Windows plugin DLLs through an x86 emulator, so that a Kirikiri game's own plugins and
// decryption modules work unmodified. Guest addresses are host addresses, so the host must be 32-bit.
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { XP_STDCALL = 0, XP_CDECL = 1 };

// A host function callable from guest code. `args` points at the guest stack arguments.
typedef uint64_t (*xp_host_fn)(uint32_t* args, void* user);

typedef struct xp_module {
    uint8_t* base;
    uint32_t size;
    uint32_t entry;
} xp_module;

void xp_init(void);
// Guest address that calls `fn` when executed.
uint32_t xp_host(const char* name, xp_host_fn fn, void* user, int nargs, int convention);
// Imports are looked up by name through `resolve`; returning 0 leaves a trap that fails loudly.
typedef uint32_t (*xp_resolver)(const char* dll, const char* name);
int xp_load(xp_module* module, const uint8_t* image, size_t length, int image_is_mapped, xp_resolver resolve);
// Loads a PE from a host UTF-8 path, resolves imports and runs process attach.
int xp_load_file(xp_module* module, const char* path);
uint32_t xp_export(const xp_module* module, const char* name);
// Calls guest code; returns 0 when the call was aborted by xp_fail().
int xp_call(uint32_t address, uint32_t* result, int nargs, ...);
// Declares guest code, so that it may be translated instead of interpreted.
void xp_code(void* start, size_t size);
void xp_fail(const char* reason);
const char* xp_last_failure(void);

uint32_t xp_win32(const char* dll, const char* name);
void* xp_alloc(uint32_t size);

#ifdef __cplusplus
}
#endif
