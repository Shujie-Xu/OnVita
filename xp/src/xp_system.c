// Small User32, COM/OLE and registry surfaces for headless plugins.
#include "xp_win32.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

FN(CharUpperBuffW) { for (uint32_t i = 0; i < A(1); ++i) ((uint16_t*)P(0))[i] = xp_case(W(0)[i], 1); return A(1); }
FN(CharLowerBuffW) { for (uint32_t i = 0; i < A(1); ++i) ((uint16_t*)P(0))[i] = xp_case(W(0)[i], 0); return A(1); }
FN(CharUpperBuffA) { for (uint32_t i = 0; i < A(1); ++i) ((char*)P(0))[i] = toupper(((uint8_t*)P(0))[i]); return A(1); }
FN(CharLowerBuffA) { for (uint32_t i = 0; i < A(1); ++i) ((char*)P(0))[i] = tolower(((uint8_t*)P(0))[i]); return A(1); }
FN(CharNextW) { return A(0) + (W(0)[0] ? 2 : 0); }
FN(CharNextA) { return A(0) + (*(char*)P(0) ? 1 : 0); }
FN(GetDesktopWindow) { return 0; } // this runtime has no Windows window station
FN(MessageBoxA) {
    if (P(1)) fprintf(stderr, "xp MessageBox: %s\n", (const char*)P(1));
    return xp_error(WIN_NOT_SUPPORTED, 0);
}
FN(MessageBoxW) {
    char* s = P(1) ? xp_utf8(W(1)) : NULL;
    if (s) { fprintf(stderr, "xp MessageBox: %s\n", s); free(s); }
    return xp_error(WIN_NOT_SUPPORTED, 0);
}

xp_win_api xp_user_api[] = {
    API(CharUpperBuffA, 2), API(CharUpperBuffW, 2), API(CharLowerBuffA, 2), API(CharLowerBuffW, 2),
    API(CharNextA, 1), API(CharNextW, 1), API(GetDesktopWindow, 0), API(MessageBoxA, 4), API(MessageBoxW, 4), END
};

enum { E_INVALIDARG = 0x80070057, E_OUTOFMEMORY = 0x8007000e, REGDB_E_CLASSNOTREG = 0x80040154,
       RPC_E_CHANGED_MODE = 0x80010106, DISP_E_BADVARTYPE = 0x80020008 };

FN(CoTaskMemAlloc) { return GUEST(malloc(A(0) ? A(0) : 1)); }
FN(CoTaskMemRealloc) { return GUEST(realloc(P(0), A(1))); }
FN(CoTaskMemFree) { free(P(0)); return 0; }
FN(CoInitializeEx) {
    if (P(0) || A(1) & ~0xeu) return E_INVALIDARG;
    uint32_t* mode = (uint32_t*)(xp_teb() + 0xf30);
    if (mode[0] && mode[1] != (A(1) & 2)) return RPC_E_CHANGED_MODE;
    mode[1] = A(1) & 2;
    return mode[0]++ != 0;
}
FN(CoInitialize) { uint32_t a[] = {A(0), 2}; return CoInitializeEx(a, NULL); }
FN(CoUninitialize) { uint32_t* count = (uint32_t*)(xp_teb() + 0xf30); if (*count) --*count; return 0; }
FN(CoCreateInstance) { if (!P(4)) return E_INVALIDARG; *(uint32_t*)P(4) = 0; return REGDB_E_CLASSNOTREG; }

static unsigned hex_digit(uint16_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 32;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
}
FN(CLSIDFromString) {
    if (!P(1)) return E_INVALIDARG;
    if (!P(0)) { memset(P(1), 0, 16); return 0; }
    if (xp_wlen(W(0)) != 38 || W(0)[0] != '{' || W(0)[37] != '}') return 0x800401f3;
    uint8_t bytes[16];
    unsigned count = 0;
    for (unsigned at = 1; at < 37;) {
        if (at == 9 || at == 14 || at == 19 || at == 24) {
            if (W(0)[at++] != '-') return 0x800401f3;
        } else {
            unsigned hi = hex_digit(W(0)[at++]), lo = hex_digit(W(0)[at++]);
            if (hi > 15 || lo > 15) return 0x800401f3;
            bytes[count++] = hi * 16 + lo;
        }
    }
    uint8_t order[] = {3,2,1,0,5,4,7,6,8,9,10,11,12,13,14,15};
    for (unsigned i = 0; i < 16; ++i) ((uint8_t*)P(1))[i] = bytes[order[i]];
    return 0;
}
FN(StringFromGUID2) {
    if (!P(0) || !P(1) || A(2) < 39) return 0;
    const uint8_t* g = P(0);
    char s[39];
    snprintf(s, sizeof s, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
             xp_u32(g), xp_u16(g + 4), xp_u16(g + 6), g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return xp_to_wide(0, 0, s, -1, P(1), A(2));
}

xp_win_api xp_com_api[] = {
    API(CoTaskMemAlloc, 1), API(CoTaskMemRealloc, 2), API(CoTaskMemFree, 1),
    API(CoInitialize, 1), API(CoInitializeEx, 2), API(CoUninitialize, 0), API(CoCreateInstance, 5),
    API(CLSIDFromString, 2), ALIAS(IIDFromString, CLSIDFromString, 2), API(StringFromGUID2, 3), END
};

static void* bstr_new(const void* src, uint32_t bytes) {
    if (bytes > SIZE_MAX - 6) return NULL;
    uint32_t* block = malloc(bytes + 6);
    if (!block) return NULL;
    *block = bytes;
    if (src) memcpy(block + 1, src, bytes);
    else memset(block + 1, 0, bytes);
    memset((uint8_t*)(block + 1) + bytes, 0, 2);
    return block + 1;
}
static uint32_t bstr_len(const void* p) { return p ? *((const uint32_t*)p - 1) : 0; }
static void bstr_free(void* p) { if (p) free((uint32_t*)p - 1); }
FN(SysAllocString) { return W(0) ? GUEST(bstr_new(P(0), xp_wlen(W(0)) * 2)) : 0; }
FN(SysAllocStringLen) { return A(1) <= UINT32_MAX / 2 ? GUEST(bstr_new(P(0), A(1) * 2)) : 0; }
FN(SysAllocStringByteLen) { return GUEST(bstr_new(P(0), A(1))); }
FN(SysStringLen) { return bstr_len(P(0)) / 2; }
FN(SysStringByteLen) { return bstr_len(P(0)); }
FN(SysFreeString) { bstr_free(P(0)); return 0; }

FN(VariantInit) { memset(P(0), 0, 16); return 0; }
static int variant_supported(uint16_t type) {
    if (type & 0x4000) return 1; // BYREF does not own its pointee.
    return type <= 23 && type != 15;
}
static int interface_call(uint32_t ptr, unsigned method) {
    uint32_t* vtable = *(uint32_t**)(uintptr_t)ptr;
    return xp_callv(vtable[method], NULL, 1, &ptr);
}
FN(VariantClear) {
    if (!P(0)) return E_INVALIDARG;
    uint16_t type = xp_u16(P(0));
    uint32_t value = ((uint32_t*)P(0))[2];
    if (!variant_supported(type)) return DISP_E_BADVARTYPE;
    if (type == 8) bstr_free((void*)(uintptr_t)value);
    if ((type == 9 || type == 13) && value && !interface_call(value, 2)) return 0x80004005;
    return VariantInit(args, NULL);
}
FN(VariantCopy) {
    if (!P(0) || !P(1)) return E_INVALIDARG;
    if (P(0) == P(1)) return 0;
    uint16_t type = xp_u16(P(1));
    if (!variant_supported(type)) return DISP_E_BADVARTYPE;
    uint32_t status = VariantClear(args, NULL);
    if (status) return status;
    uint32_t value = ((uint32_t*)P(1))[2];
    if (type == 8 && value) {
        const void* src = (const void*)(uintptr_t)value;
        value = GUEST(bstr_new(src, bstr_len(src)));
        if (!value) return E_OUTOFMEMORY;
    }
    if ((type == 9 || type == 13) && value && !interface_call(value, 1)) return 0x80004005;
    memcpy(P(0), P(1), 16);
    ((uint32_t*)P(0))[2] = value;
    return 0;
}
xp_win_api xp_automation_api[] = {
    API(SysAllocString, 1), API(SysAllocStringLen, 2), API(SysAllocStringByteLen, 2), API(SysStringLen, 1),
    API(SysStringByteLen, 1), API(SysFreeString, 1), API(VariantInit, 1), API(VariantClear, 1), API(VariantCopy, 2), END
};

typedef struct reg_value {
    struct reg_value* next;
    char* name;
    uint32_t type, size;
    uint8_t data[];
} reg_value;
typedef struct reg_key {
    struct reg_key *next, *parent;
    char* name;
    reg_value* values;
} reg_key;
typedef struct { xp_handle handle; reg_key* key; } reg_handle;
static reg_key roots[6], *keys;
static pthread_mutex_t reg_lock = PTHREAD_MUTEX_INITIALIZER;

static reg_key* reg_lookup(uint32_t id) {
    uint32_t root = id - 0x80000000u;
    if (root < sizeof roots / sizeof *roots) return &roots[root];
    reg_handle* h = (reg_handle*)xp_handle_get(id, XP_REGKEY);
    if (!h) return NULL;
    reg_key* key = h->key;
    xp_handle_put(&h->handle);
    return key;
}
static void reg_close(xp_handle* h) { free(h); }

static char* reg_name(const void* in, int wide) {
    if (!in) return strdup("");
    uint16_t* text = wide ? NULL : xp_widen(0, in, -1, NULL);
    char* name = wide ? xp_utf8(in) : text ? xp_utf8(text) : NULL;
    free(text);
    return name;
}

static uint32_t reg_open(uint32_t root, const void* name, uint32_t* out, int wide, int create, uint32_t* disp) {
    if (!out) return WIN_INVALID_PARAMETER;
    *out = 0;
    reg_key* key = reg_lookup(root);
    if (!key) return WIN_INVALID_HANDLE;
    char* sub = reg_name(name, wide);
    if (!sub) return WIN_NOT_ENOUGH_MEMORY;
    reg_key* hit = key;
    uint32_t error = 0, disposition = 2;
    char* save = NULL;
    pthread_mutex_lock(&reg_lock);
    for (char* part = strtok_r(sub, "\\", &save); part; part = strtok_r(NULL, "\\", &save)) {
        for (hit = keys; hit; hit = hit->next) if (hit->parent == key && !strcasecmp(hit->name, part)) break;
        if (!hit) {
            if (!create) { error = WIN_FILE_NOT_FOUND; break; }
            hit = calloc(1, sizeof *hit);
            if (!hit || !(hit->name = strdup(part))) { free(hit); error = WIN_NOT_ENOUGH_MEMORY; break; }
            hit->parent = key;
            hit->next = keys;
            keys = hit;
            disposition = 1;
        }
        key = hit;
    }
    pthread_mutex_unlock(&reg_lock);
    free(sub);
    if (error) return error;
    reg_handle* h = calloc(1, sizeof *h);
    if (!h) return WIN_NOT_ENOUGH_MEMORY;
    h->key = key;
    if (!(*out = xp_handle_new(&h->handle, XP_REGKEY, reg_close))) { free(h); return WIN_NOT_ENOUGH_MEMORY; }
    if (disp) *disp = disposition;
    return 0;
}
FN(RegOpenKeyExA) { return reg_open(A(0), P(1), P(4), 0, 0, NULL); }
FN(RegOpenKeyExW) { return reg_open(A(0), P(1), P(4), 1, 0, NULL); }
FN(RegCreateKeyExA) { return reg_open(A(0), P(1), P(7), 0, 1, P(8)); }
FN(RegCreateKeyExW) { return reg_open(A(0), P(1), P(7), 1, 1, P(8)); }
FN(RegCloseKey) { return A(0) - 0x80000000u < 6 || xp_handle_close(A(0), XP_REGKEY) ? 0 : WIN_INVALID_HANDLE; }

static uint32_t reg_set(uint32_t* args, int wide) {
    if (A(2) || (A(5) && !P(4))) return WIN_INVALID_PARAMETER;
    reg_key* key = reg_lookup(A(0));
    if (!key) return WIN_INVALID_HANDLE;
    char* name = reg_name(P(1), wide);
    if (!name) return WIN_NOT_ENOUGH_MEMORY;
    uint32_t bytes = A(5);
    void* src = P(4), *converted = NULL;
    if (!wide && bytes && (A(3) == 1 || A(3) == 2 || A(3) == 7)) {
        int n;
        converted = xp_widen(0, src, A(5), &n);
        if (!converted) { free(name); return WIN_INVALID_PARAMETER; }
        src = converted; bytes = n * 2u;
    }
    reg_value* value = bytes > SIZE_MAX - sizeof *value ? NULL : malloc(sizeof *value + bytes);
    if (!value) { free(name); free(converted); return WIN_NOT_ENOUGH_MEMORY; }
    value->name = name; value->type = A(3); value->size = bytes;
    if (bytes) memcpy(value->data, src, bytes);
    free(converted);
    pthread_mutex_lock(&reg_lock);
    reg_value** prev = &key->values;
    while (*prev && strcasecmp((*prev)->name, name)) prev = &(*prev)->next;
    reg_value* old = *prev;
    value->next = old ? old->next : NULL;
    *prev = value;
    pthread_mutex_unlock(&reg_lock);
    if (old) { free(old->name); free(old); }
    return 0;
}

static uint32_t reg_query(uint32_t* args, int wide) {
    if (P(2) || (P(4) && !P(5))) return WIN_INVALID_PARAMETER;
    reg_key* key = reg_lookup(A(0));
    if (!key) return WIN_INVALID_HANDLE;
    char* name = reg_name(P(1), wide);
    if (!name) return WIN_NOT_ENOUGH_MEMORY;
    uint32_t error = WIN_FILE_NOT_FOUND;
    pthread_mutex_lock(&reg_lock);
    for (reg_value* v = key->values; v; v = v->next) {
        if (strcasecmp(v->name, name)) continue;
        error = 0;
        int convert = !wide && v->size && (v->type == 1 || v->type == 2 || v->type == 7);
        uint32_t bytes = convert ? (uint32_t)xp_from_wide(0, 0, (const uint16_t*)v->data, v->size / 2, NULL, 0, NULL, NULL) : v->size;
        if (P(3)) *(uint32_t*)P(3) = v->type;
        if (P(5)) {
            uint32_t cap = *(uint32_t*)P(5); *(uint32_t*)P(5) = bytes;
            if (P(4)) {
                if (cap < bytes) error = WIN_MORE_DATA;
                else if (convert) xp_from_wide(0, 0, (const uint16_t*)v->data, v->size / 2, P(4), cap, NULL, NULL);
                else if (bytes) memcpy(P(4), v->data, bytes);
            }
        }
        break;
    }
    pthread_mutex_unlock(&reg_lock);
    free(name);
    return error;
}
FN(RegSetValueExA) { return reg_set(args, 0); }
FN(RegSetValueExW) { return reg_set(args, 1); }
FN(RegQueryValueExA) { return reg_query(args, 0); }
FN(RegQueryValueExW) { return reg_query(args, 1); }

xp_win_api xp_registry_api[] = {
    API(RegOpenKeyExA, 5), API(RegOpenKeyExW, 5), API(RegCreateKeyExA, 9), API(RegCreateKeyExW, 9),
    API(RegCloseKey, 1), API(RegSetValueExA, 6), API(RegSetValueExW, 6), API(RegQueryValueExA, 6),
    API(RegQueryValueExW, 6), END
};
