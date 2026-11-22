// COM/OLE and process-local registry surfaces.
#include "xp_win32.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __vita__
#include <psp2/kernel/rng.h>
#endif

enum { E_INVALIDARG = 0x80070057, E_OUTOFMEMORY = 0x8007000e, REGDB_E_CLASSNOTREG = 0x80040154,
       RPC_E_CHANGED_MODE = 0x80010106, DISP_E_BADVARTYPE = 0x80020008, E_NOTIMPL = 0x80004001,
       E_NOINTERFACE = 0x80004002, CO_E_CLASSSTRING = 0x800401f3 };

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
FN(CoGetClassObject) { return CoCreateInstance(args, NULL); }
FN(CoFreeUnusedLibraries) { return 0; }
FN(OleInitialize) { return CoInitialize(args, NULL); }
FN(CoSetProxyBlanket) { return A(0) ? E_NOINTERFACE : E_INVALIDARG; }
FN(OleLockRunning) { return A(0) ? E_NOINTERFACE : E_INVALIDARG; }
static uint32_t unavailable_interface(uint32_t* out) {
    if (!out) return E_INVALIDARG;
    *out = 0;
    return E_NOTIMPL;
}
FN(CreateItemMoniker) { return unavailable_interface(P(2)); }
FN(CreateStreamOnHGlobal) { return unavailable_interface(P(2)); }
FN(GetHGlobalFromStream) { return unavailable_interface(P(1)); }
FN(GetRunningObjectTable) { return A(0) ? E_INVALIDARG : unavailable_interface(P(1)); }
FN(CLSIDFromProgID);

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
    API(CLSIDFromString, 2), ALIAS(IIDFromString, CLSIDFromString, 2), API(StringFromGUID2, 3), API(CLSIDFromProgID, 2),
    API(CoGetClassObject, 5), API(CoFreeUnusedLibraries, 0), API(CoSetProxyBlanket, 8),
    API(OleInitialize, 1), ALIAS(OleUninitialize, CoUninitialize, 0), API(OleLockRunning, 3),
    API(CreateItemMoniker, 3), API(CreateStreamOnHGlobal, 3), API(GetHGlobalFromStream, 2),
    API(GetRunningObjectTable, 2), END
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
    unsigned opens;
    int deleted;
} reg_key;
typedef struct { xp_handle handle; reg_key* key; } reg_handle;
static reg_key roots[6], *keys;
static pthread_mutex_t reg_lock = PTHREAD_MUTEX_INITIALIZER;

static reg_key* reg_lookup(uint32_t id, xp_handle** ref) {
    *ref = NULL;
    uint32_t root = id - 0x80000000u;
    if (root < sizeof roots / sizeof *roots) return &roots[root];
    reg_handle* h = (reg_handle*)xp_handle_get(id, XP_REGKEY);
    if (!h) return NULL;
    *ref = &h->handle;
    return h->key;
}
static void free_reg_key(reg_key* key) {
    while (key->values) {
        reg_value* v = key->values;
        key->values = v->next;
        free(v->name); free(v);
    }
    free(key->name); free(key);
}
static void reg_close(xp_handle* h) {
    reg_key* key = ((reg_handle*)h)->key;
    pthread_mutex_lock(&reg_lock);
    if (!--key->opens && key->deleted) free_reg_key(key);
    pthread_mutex_unlock(&reg_lock);
    free(h);
}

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
    char* sub = reg_name(name, wide);
    if (!sub) return WIN_NOT_ENOUGH_MEMORY;
    reg_handle* h = calloc(1, sizeof *h);
    if (!h) { free(sub); return WIN_NOT_ENOUGH_MEMORY; }
    xp_handle* ref;
    reg_key* key = reg_lookup(root, &ref);
    reg_key* hit = key;
    uint32_t error = 0, disposition = 2;
    char* save = NULL;
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    for (char* part = strtok_r(sub, "\\", &save); part && !error; part = strtok_r(NULL, "\\", &save)) {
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
    if (!error) { h->key = key; ++key->opens; }
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    free(sub);
    if (error) { free(h); return error; }
    if (!(*out = xp_handle_new(&h->handle, XP_REGKEY, reg_close))) { reg_close(&h->handle); return WIN_NOT_ENOUGH_MEMORY; }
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
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) {
        pthread_mutex_unlock(&reg_lock);
        if (ref) xp_handle_put(ref);
        free(value->name); free(value);
        return key ? 1018 : WIN_INVALID_HANDLE;
    }
    reg_value** prev = &key->values;
    while (*prev && strcasecmp((*prev)->name, name)) prev = &(*prev)->next;
    reg_value* old = *prev;
    value->next = old ? old->next : NULL;
    *prev = value;
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    if (old) { free(old->name); free(old); }
    return 0;
}

static uint32_t reg_query(uint32_t* args, int wide) {
    if (P(2) || (P(4) && !P(5))) return WIN_INVALID_PARAMETER;
    char* name = reg_name(P(1), wide);
    if (!name) return WIN_NOT_ENOUGH_MEMORY;
    uint32_t error = WIN_FILE_NOT_FOUND;
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    for (reg_value* v = error == WIN_FILE_NOT_FOUND ? key->values : NULL; v; v = v->next) {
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
    if (ref) xp_handle_put(ref);
    free(name);
    return error;
}
FN(RegSetValueExA) { return reg_set(args, 0); }
FN(RegSetValueExW) { return reg_set(args, 1); }
FN(RegQueryValueExA) { return reg_query(args, 0); }
FN(RegQueryValueExW) { return reg_query(args, 1); }


static reg_key** reg_subkey_link(reg_key* parent, const char* name) {
    reg_key** link = &keys;
    while (*link && ((*link)->parent != parent || strcasecmp((*link)->name, name))) link = &(*link)->next;
    return link;
}

FN(RegDeleteKeyW) {
    if (!W(1) || !*W(1)) return WIN_INVALID_PARAMETER;
    char* path = reg_name(P(1), 1);
    if (!path) return WIN_NOT_ENOUGH_MEMORY;
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    uint32_t error = 0;
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    char* save = NULL;
    reg_key** link = NULL;
    for (char* part = strtok_r(path, "\\", &save); part && !error; part = strtok_r(NULL, "\\", &save)) {
        link = reg_subkey_link(key, part);
        key = *link;
        if (!key) error = WIN_FILE_NOT_FOUND;
    }
    if (!error && !link) error = WIN_INVALID_PARAMETER;
    if (!error) {
        for (reg_key* k = keys; k; k = k->next)
            if (k->parent == key) { error = WIN_ACCESS_DENIED; break; }
        if (!error) {
            *link = key->next;
            key->deleted = 1;
            if (!key->opens) free_reg_key(key);
        }
    }
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    free(path);
    return error;
}

FN(RegDeleteValueW) {
    char* name = reg_name(P(1), 1);
    if (!name) return WIN_NOT_ENOUGH_MEMORY;
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    uint32_t error = WIN_FILE_NOT_FOUND;
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    else {
        reg_value** link = &key->values;
        while (*link && strcasecmp((*link)->name, name)) link = &(*link)->next;
        if (*link) {
            reg_value* v = *link;
            *link = v->next;
            free(v->name); free(v);
            error = 0;
        }
    }
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    free(name);
    return error;
}

FN(RegEnumKeyExW) {
    if (!P(2) || !P(3) || P(4) || (P(5) && !P(6))) return WIN_INVALID_PARAMETER;
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    uint32_t error = 259; // ERROR_NO_MORE_ITEMS
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    else {
        uint32_t n = A(1);
        for (reg_key* k = keys; k; k = k->next) {
            if (k->parent != key || n--) continue;
            int len;
            uint16_t* name = xp_widen(65001, k->name, -1, &len);
            if (!name) error = WIN_NOT_ENOUGH_MEMORY;
            else if ((uint32_t)len > *(uint32_t*)P(3) || (P(5) && !*(uint32_t*)P(6))) error = WIN_MORE_DATA;
            else {
                memcpy(P(2), name, len * 2);
                *(uint32_t*)P(3) = len - 1;
                if (P(5)) *(uint16_t*)P(5) = 0;
                if (P(6)) *(uint32_t*)P(6) = 0;
                if (P(7)) memset(P(7), 0, 8);
                error = 0;
            }
            free(name);
            break;
        }
    }
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    return error;
}

static uint32_t wide_length(const char* utf8) {
    int len = xp_to_wide(65001, 0, utf8, -1, NULL, 0);
    return len > 0 ? len - 1 : 0;
}

FN(RegQueryInfoKeyW) {
    if (P(3) || (P(1) && !P(2))) return WIN_INVALID_PARAMETER;
    xp_handle* ref;
    reg_key* key = reg_lookup(A(0), &ref);
    uint32_t error = 0, stat[7] = {0};
    pthread_mutex_lock(&reg_lock);
    if (!key || key->deleted) error = key ? 1018 : WIN_INVALID_HANDLE;
    else {
        for (reg_key* k = keys; k; k = k->next) {
            if (k->parent != key) continue;
            ++stat[0];
            uint32_t len = wide_length(k->name);
            if (len > stat[1]) stat[1] = len;
        }
        for (reg_value* v = key->values; v; v = v->next) {
            ++stat[3];
            uint32_t len = wide_length(v->name);
            if (len > stat[4]) stat[4] = len;
            if (v->size > stat[5]) stat[5] = v->size;
        }
        if (P(1)) {
            if (*(uint32_t*)P(2)) *(uint16_t*)P(1) = 0;
            else error = WIN_MORE_DATA;
        }
        if (P(2)) *(uint32_t*)P(2) = 0;
        for (unsigned i = 0; i < 7; ++i) if (P(i + 4)) *(uint32_t*)P(i + 4) = stat[i];
        if (P(11)) memset(P(11), 0, 8);
    }
    pthread_mutex_unlock(&reg_lock);
    if (ref) xp_handle_put(ref);
    return error;
}

FN(InitializeSecurityDescriptor) {
    if (!P(0) || A(1) != 1) return xp_error(WIN_INVALID_PARAMETER, 0);
    memset(P(0), 0, 20);
    *(uint8_t*)P(0) = 1;
    return 1;
}
FN(SetSecurityDescriptorDacl) {
    uint8_t* sd = P(0);
    if (!sd || sd[0] != 1 || (xp_u16(sd + 2) & 0x8000)) return xp_error(1338, 0);
    uint16_t control = xp_u16(sd + 2) & ~12;
    if (A(1)) control |= 4 | (A(3) ? 8 : 0);
    memcpy(sd + 2, &control, 2);
    if (A(1)) memcpy(sd + 16, args + 2, 4);
    return 1;
}
FN(SystemFunction036) {
    if (!A(1)) return 1;
    if (!P(0)) return 0;
#ifdef __vita__
    uint8_t* out = P(0);
    uint32_t remaining = A(1);
    while (remaining) {
        unsigned n = remaining > 64 ? 64 : remaining;
        if (sceKernelGetRandomNumber(out, n) < 0) return 0;
        out += n;
        remaining -= n;
    }
    return 1;
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return 0;
    size_t size = fread(P(0), 1, A(1), f);
    fclose(f);
    return size == A(1);
#endif
}

FN(CLSIDFromProgID) {
    if (!W(0) || !P(1)) return E_INVALIDARG;
    static const uint16_t suffix[] = {'\\','C','L','S','I','D',0};
    size_t len = xp_wlen(W(0));
    uint16_t* name = malloc(len * 2 + sizeof suffix);
    if (!name) return E_OUTOFMEMORY;
    memcpy(name, W(0), len * 2);
    memcpy(name + len, suffix, sizeof suffix);
    uint32_t key;
    uint32_t status = reg_open(0x80000000, name, &key, 1, 0, NULL);
    free(name);
    if (status) return CO_E_CLASSSTRING;
    uint16_t guid[40] = {0};
    uint32_t type, size = sizeof guid - 2;
    uint32_t query[] = {key, 0, 0, GUEST(&type), GUEST(guid), GUEST(&size)};
    status = reg_query(query, 1);
    xp_handle_close(key, XP_REGKEY);
    uint32_t parse[] = {GUEST(guid), A(1)};
    return status || type != 1 ? CO_E_CLASSSTRING : CLSIDFromString(parse, NULL);
}

xp_win_api xp_registry_api[] = {
    API(RegOpenKeyExA, 5), API(RegOpenKeyExW, 5), API(RegCreateKeyExA, 9), API(RegCreateKeyExW, 9),
    API(RegCloseKey, 1), API(RegSetValueExA, 6), API(RegSetValueExW, 6), API(RegQueryValueExA, 6),
    API(RegQueryValueExW, 6), API(RegDeleteKeyW, 2), API(RegDeleteValueW, 2),
    API(RegEnumKeyExW, 8), API(RegQueryInfoKeyW, 12), API(InitializeSecurityDescriptor, 2),
    API(SetSecurityDescriptorDacl, 4), API(SystemFunction036, 2), END
};
