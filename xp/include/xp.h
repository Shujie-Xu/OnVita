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

// For a host function standing for one that returns float or double: call this before returning.
void xp_return_real(double value);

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
// Array-form call with explicit thiscall ECX and the full EDX:EAX result.
int xp_call_ex(uint32_t address, uint32_t ecx, uint64_t* result, int nargs, const uint32_t* args);
// Called when guest code jumps to an address that was not declared as code, which is how it calls a
// method of a host object. The handler returns how many stack arguments the callee removes, or -1.
// Used by both the interpreter and dynarec.
typedef int (*xp_foreign_fn)(uint32_t target, uint32_t* args, uint64_t* result);
void xp_foreign(xp_foreign_fn handler);
// Declares guest code. Only declared code is run as x86; under the dynarec it is translated.
void xp_code(void* start, size_t size);
int xp_is_guest_code(uintptr_t address);
void xp_fail(const char* reason);
const char* xp_last_failure(void);

uint32_t xp_win32(const char* dll, const char* name);
void* xp_alloc(uint32_t size);
// Copies host instructions into process-lifetime executable memory; NULL on empty input or failure.
void* xp_host_code(const void* code, size_t size);

typedef struct {
    float units_per_em, ascent, descent, line_spacing;
    float underline_position, underline_thickness, strikeout_position, strikeout_thickness;
    int style;
} xp_font_metrics;
typedef struct {
    void (*move)(void*, float, float);
    void (*line)(void*, float, float);
    void (*quad)(void*, float, float, float, float);
    void (*cubic)(void*, float, float, float, float, float, float);
    void (*close)(void*);
} xp_font_outline;
typedef struct {
    void* (*find)(const uint16_t* family, int style); // NULL family selects the fallback face.
    int (*family)(unsigned index, uint16_t name[32]); // Enumeration; zero ends the list.
    int (*metrics)(void* face, xp_font_metrics* metrics);
    uint32_t (*glyph)(void* face, uint32_t codepoint);
    float (*advance)(void* face, uint32_t glyph);
    int (*outline)(void* face, uint32_t glyph, const xp_font_outline* emit, void* user);
} xp_font_provider;
// Font-unit outlines use y up. Metrics/outline return nonzero; face handles remain host-owned while in use.
void xp_font_set_provider(const xp_font_provider* provider);
// Registers built-in faces; returns the number added, or zero. Unknown installed families use the first face.
int xp_font_add_file(const char* path);

#ifdef __cplusplus
}
#endif
