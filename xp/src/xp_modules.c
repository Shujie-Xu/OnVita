// PE module registry and the emulated process environment.
#include "xp_win32.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { MAIN_MODULE = 0x90, TLS_DIRECTORY = 9 };
typedef struct loaded {
    struct loaded* next;
    xp_module image;
    char* path;
    uint32_t refs;
    int attached, pin, skip_thread, loading, published, failed, tls;
    const uint8_t* tls_data;
    uint32_t tls_size, tls_zero;
    const uint8_t* tls_callbacks;
} loaded;

static loaded *modules, *last_module;
static pthread_once_t module_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t module_lock;
static uint64_t tls_used;
static xp_image_tls* tls_threads;
static const char command_line[] = "xp.exe";
static const uint16_t command_line_w[] = {'x','p','.','e','x','e',0};

static void init_module_lock(void) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&module_lock, &attr);
    pthread_mutexattr_destroy(&attr);
}
static void lock_modules(void) { pthread_once(&module_once, init_module_lock); pthread_mutex_lock(&module_lock); }
static void unlock_modules(void) { pthread_mutex_unlock(&module_lock); }

static loaded* by_address(uint32_t addr, int exact) {
    for (loaded* l = modules; l; l = l->next)
        if (exact ? addr == GUEST(l->image.base) : addr - GUEST(l->image.base) < l->image.size) return l;
    return NULL;
}
static const char* basename_of(const char* s) {
    const char* b = s;
    for (; *s; ++s) if (*s == '/' || *s == '\\') b = s + 1;
    return b;
}
static size_t without_dll(const char* s) {
    size_t len = strlen(s);
    return len > 4 && !strcasecmp(s + len - 4, ".dll") ? len - 4 : len;
}
static loaded* by_name(const char* name) {
    const char* base = basename_of(name);
    int has_dir = name != base;
    size_t len = without_dll(base);
    for (loaded* l = modules; l; l = l->next) {
        if (!l->path) continue;
        const char* candidate = has_dir ? l->path : basename_of(l->path);
        if (without_dll(candidate) == (has_dir ? without_dll(name) : len) &&
            !strncasecmp(candidate, has_dir ? name : base, has_dir ? without_dll(name) : len)) return l;
    }
    return NULL;
}

static const char* image_name(const xp_module* m) {
    uint32_t size, rva = xp_pe_directory(m, 0, &size);
    return rva && size >= 40 ? xp_pe_string(m, xp_u32(m->base + rva + 12)) : NULL;
}

static int save_tls(loaded* l) {
    uint32_t size, rva = xp_pe_directory(&l->image, TLS_DIRECTORY, &size);
    l->tls = -1;
    if (!rva) return 1;
    if (size < 24 || tls_used == UINT64_MAX) return 0;
    const uint8_t* d = l->image.base + rva;
    uint32_t base = GUEST(l->image.base), begin = xp_u32(d), end = xp_u32(d + 4);
    uint32_t* index = xp_pe_rva(&l->image, xp_u32(d + 8) - base, 4);
    uint32_t callbacks = xp_u32(d + 12);
    l->tls_zero = xp_u32(d + 16);
    if (end < begin || end - begin > UINT32_MAX - l->tls_zero || !index) return 0;
    l->tls_size = end - begin;
    if (l->tls_size) l->tls_data = xp_pe_rva(&l->image, begin - base, l->tls_size);
    if (l->tls_size && !l->tls_data) return 0;
    if (callbacks) {
        l->tls_callbacks = xp_pe_rva(&l->image, callbacks - base, 4);
        if (!l->tls_callbacks) return 0;
    }
    l->tls = __builtin_ctzll(~tls_used);
    tls_used |= UINT64_C(1) << l->tls;
    memcpy(index, &l->tls, 4);
    return 1;
}

static int install_tls(const loaded* l, xp_image_tls* tls) {
    if (l->tls < 0) return 1;
    uint32_t size = l->tls_size + l->tls_zero;
    uint8_t* bytes = calloc(1, size ? size : 1);
    if (!bytes) return 0;
    if (l->tls_size) memcpy(bytes, l->tls_data, l->tls_size);
    __atomic_store_n(&tls->values[l->tls], bytes, __ATOMIC_RELEASE);
    return 1;
}

static void clear_tls(xp_image_tls* tls) {
    for (unsigned i = 0; i < XP_IMAGE_TLS_SLOTS; ++i) {
        free(tls->values[i]);
        tls->values[i] = NULL;
    }
}

int xp_register_image_tls(xp_image_tls* tls) {
    lock_modules();
    for (loaded* l = modules; l; l = l->next) {
        if (!install_tls(l, tls)) {
            clear_tls(tls);
            unlock_modules();
            return 0;
        }
    }
    tls->next = tls_threads;
    tls_threads = tls;
    unlock_modules();
    return 1;
}

void xp_unregister_image_tls(xp_image_tls* tls) {
    lock_modules();
    xp_image_tls** link = &tls_threads;
    while (*link != tls) link = &(*link)->next;
    *link = tls->next;
    unlock_modules();
    clear_tls(tls);
}

static int call_dll(loaded* l, uint32_t reason) {
    uint32_t args[] = {GUEST(l->image.base), reason, 0}, result = 1;
    if (l->tls_callbacks) {
        const uint8_t* end = l->image.base + l->image.size;
        for (const uint8_t* p = l->tls_callbacks; end - p >= 4; p += 4) {
            uint32_t callback = xp_u32(p);
            if (!callback) break;
            if (callback - GUEST(l->image.base) >= l->image.size || !xp_callv(callback, NULL, 3, args)) return 0;
        }
    }
    if (l->image.entry && !xp_callv(args[0] + l->image.entry, &result, 3, args)) return 0;
    return reason != 1 || result;
}

static void drop_module(loaded* l) {
    if (l->tls >= 0) {
        for (xp_image_tls* t = tls_threads; t; t = t->next) {
            free(t->values[l->tls]);
            t->values[l->tls] = NULL;
        }
        tls_used &= ~(UINT64_C(1) << l->tls);
    }
    loaded** link = &modules;
    while (*link != l) link = &(*link)->next;
    *link = l->next;
    xp_pe_unmap(&l->image);
    free(l->path);
    free(l);
}

static loaded* add_module(const uint8_t* data, size_t size, int mapped, const char* path) {
    loaded* l = calloc(1, sizeof *l);
    if (!l) return NULL;
    if (!xp_pe_map(&l->image, data, size, mapped)) { free(l); return NULL; }
    const char* name = path ? path : image_name(&l->image);
    l->path = name ? strdup(name) : NULL;
    if ((name && !l->path) || !save_tls(l)) {
        xp_pe_unmap(&l->image); free(l->path); free(l); return NULL;
    }
    l->next = modules;
    modules = l;
    if (l->tls >= 0) {
        for (xp_image_tls* t = tls_threads; t; t = t->next) {
            if (!install_tls(l, t)) { drop_module(l); return NULL; }
        }
    }
    return l;
}

int xp_load(xp_module* m, const uint8_t* image, size_t length, int mapped, xp_resolver resolve) {
    *m = (xp_module){0};
    lock_modules();
    loaded* l = add_module(image, length, mapped, NULL);
    if (l) {
        if (!xp_pe_bind(&l->image, resolve, 0)) { drop_module(l); l = NULL; }
        else { l->pin = l->refs = 1; *m = l->image; }
    }
    unlock_modules();
    return l != NULL;
}

static uint32_t load_library(const char* path, int pin);
static uint32_t resolve_proc(uint32_t module, const char* name, unsigned hops) {
    if (hops >= 16) return 0;
    if (xp_system_name(module)) return xp_system_proc(module, name);
    loaded* l = by_address(module, 1);
    const char* forward;
    if (!l) return 0;
    uint32_t address = xp_pe_export(&l->image, name, &forward);
    if (!forward) return address;
    const char* dot = strrchr(forward, '.');
    if (!dot || dot == forward || dot - forward >= 256 || !dot[1]) return 0;
    char dll[256];
    memcpy(dll, forward, dot - forward);
    dll[dot - forward] = 0;
    const char* symbol = dot + 1;
    if (*symbol == '#') {
        char* end;
        unsigned long ordinal = strtoul(symbol + 1, &end, 10);
        if (*end || ordinal > UINT16_MAX) return 0;
        symbol = (const char*)(uintptr_t)ordinal;
    }
    return resolve_proc(load_library(dll, 1), symbol, hops + 1);
}

uint32_t xp_get_proc(uint32_t module, const char* name) {
    lock_modules();
    unsigned error = xp_system_name(module) || by_address(module, 1) ? WIN_PROC_NOT_FOUND : WIN_INVALID_HANDLE;
    uint32_t address = resolve_proc(module, name, 0);
    unlock_modules();
    return address ? address : xp_error(error, 0);
}

uint32_t xp_export(const xp_module* m, const char* name) { return xp_get_proc(GUEST(m->base), name); }

static char* library_path(const char* name, int add_ext) {
    size_t len = strlen(name);
    char* path = malloc(len + 5);
    if (!path) return NULL;
    memcpy(path, name, len + 1);
    if (add_ext && !strchr(basename_of(name), '.')) memcpy(path + len, ".dll", 5);
    return path;
}

static uint32_t bind_library(const char* dll, const char* name) {
    uint32_t module = load_library(dll, 1);
    return resolve_proc(module, name, 0);
}

static uint8_t* read_image(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t* bytes = NULL;
    if (!fseek(f, 0, SEEK_END)) {
        long n = ftell(f);
        if (n > 0 && n <= 0x10000000 && !fseek(f, 0, SEEK_SET)) {
            bytes = malloc(n);
            if (bytes && fread(bytes, 1, n, f) != (size_t)n) { free(bytes); bytes = NULL; }
            if (bytes) *size = n;
        }
    }
    fclose(f);
    return bytes;
}

static uint32_t load_library(const char* name, int pin) {
    if (!name || !*name) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t system = xp_system_module(name);
    if (system) return system;
    loaded* match = by_name(name);
    if (match) {
        if (match->failed) return xp_error(1114, 0); // ERROR_DLL_INIT_FAILED
        if (match->loading && pin) match->published = 1;
        match->pin |= pin;
        if (!pin) ++match->refs;
        return GUEST(match->image.base);
    }

    char* path = library_path(name, 1);
    if (!path) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    size_t size;
    uint8_t* bytes = NULL;
    if (basename_of(path) == path) {
        loaded* caller = last_module ? last_module : by_address(xp_return_address(), 0);
        if (caller && caller->path) {
            size_t dir = basename_of(caller->path) - caller->path;
            char* sibling = malloc(dir + strlen(path) + 1);
            if (sibling) {
                memcpy(sibling, caller->path, dir); strcpy(sibling + dir, path);
                bytes = read_image(sibling, &size);
                if (bytes) { free(path); path = sibling; }
                else free(sibling);
            }
        }
    }
    if (!bytes) bytes = read_image(path, &size);
    if (!bytes) { free(path); return xp_error(WIN_MOD_NOT_FOUND, 0); }
    loaded* l = add_module(bytes, size, 0, path);
    free(bytes); free(path);
    if (!l) return xp_error(193, 0); // ERROR_BAD_EXE_FORMAT
    l->pin = pin; l->refs = !pin; l->loading = 1;
    loaded* outer = last_module;
    last_module = l;
    int ok = xp_pe_bind(&l->image, bind_library, 1) && call_dll(l, 1);
    last_module = outer;
    l->loading = 0;
    if (!ok) {
        // A cycle can have published a reference to this image in another module's IAT.
        if (l->published) l->failed = 1;
        else drop_module(l);
        return xp_error(1114, 0); // ERROR_DLL_INIT_FAILED
    }
    l->attached = 1;
    return GUEST(l->image.base);
}

int xp_load_file(xp_module* m, const char* path) {
    lock_modules();
    uint32_t base = load_library(path, 1);
    loaded* l = by_address(base, 1);
    if (l) *m = l->image;
    else *m = (xp_module){0};
    unlock_modules();
    return l != NULL;
}

int xp_dll_thread_notify(uint32_t reason) {
    lock_modules();
    int ok = 1;
    for (loaded* l = modules; l && ok; l = l->next) {
        if (!l->attached || l->skip_thread) continue;
        ok = call_dll(l, reason);
    }
    unlock_modules();
    return ok;
}

static uint32_t handle_by_name(const char* name) {
    if (!name || !strcasecmp(name, command_line)) return MAIN_MODULE;
    uint32_t module = xp_system_module(name);
    if (!module) {
        loaded* l = by_name(name);
        if (l) module = GUEST(l->image.base);
    }
    return module;
}

FN(GetModuleHandleA) {
    lock_modules();
    uint32_t module = handle_by_name(P(0));
    unlock_modules();
    return module ? module : xp_error(WIN_MOD_NOT_FOUND, 0);
}

FN(GetModuleHandleW) {
    if (!P(0)) return MAIN_MODULE;
    char* name = xp_utf8(W(0));
    if (!name) return 0;
    uint32_t a[] = {GUEST(name)}, module = GetModuleHandleA(a, NULL);
    free(name);
    return module;
}

static uint32_t module_handle_ex(uint32_t* args, int wide) {
    if (!P(2) || A(0) & ~7u || (A(0) & 3) == 3) return xp_error(WIN_INVALID_PARAMETER, 0);
    lock_modules();
    loaded* l = A(0) & 4 ? by_address(A(1), 0) : NULL;
    uint32_t a[] = {A(1)};
    uint32_t module = A(0) & 4 ? (l ? GUEST(l->image.base) : 0) :
                                 wide ? GetModuleHandleW(a, NULL) : GetModuleHandleA(a, NULL);
    if (module && !(A(0) & 2)) {
        if (!l) l = by_address(module, 1);
        if (l) { if (A(0) & 1) l->pin = 1; else ++l->refs; }
    }
    unlock_modules();
    *(uint32_t*)P(2) = module;
    return module ? 1 : xp_error(WIN_MOD_NOT_FOUND, 0);
}
FN(GetModuleHandleExA) { return module_handle_ex(args, 0); }
FN(GetModuleHandleExW) { return module_handle_ex(args, 1); }

static uint32_t module_filename(uint32_t* args, int wide) {
    if (!A(2) || !P(1)) return xp_error(WIN_INSUFFICIENT_BUFFER, 0);
    lock_modules();
    loaded* l = by_address(A(0), 1);
    const char* sys = xp_system_name(A(0));
    char system_file[64];
    if (sys) snprintf(system_file, sizeof system_file, "C:\\Windows\\System32\\%s.dll", sys);
    const char* name = l ? l->path : !A(0) || A(0) == MAIN_MODULE ? command_line : sys ? system_file : NULL;
    uint32_t result = 0;
    if (name) {
        if (wide) {
            int len;
            uint16_t* text = xp_widen(65001, name, -1, &len);
            if (text) {
                result = (uint32_t)len > A(2) ? A(2) : (uint32_t)len - 1;
                uint32_t n = result == A(2) ? result - 1 : result;
                memcpy(P(1), text, n * 2);
                ((uint16_t*)P(1))[n] = 0;
                free(text);
            }
        } else {
            int len;
            uint16_t* text = xp_widen(65001, name, -1, &len);
            int bytes = text ? xp_from_wide(0, 0, text, len, NULL, 0, NULL, NULL) : 0;
            char* path = bytes ? malloc(bytes) : NULL;
            if (path) {
                xp_from_wide(0, 0, text, len, path, bytes, NULL, NULL);
                result = (uint32_t)bytes > A(2) ? A(2) : (uint32_t)bytes - 1;
                uint32_t n = result == A(2) ? result - 1 : result;
                memcpy(P(1), path, n);
                ((char*)P(1))[n] = 0;
                free(path);
            }
            free(text);
        }
        if (result == A(2)) xp_set_error(WIN_INSUFFICIENT_BUFFER);
    } else xp_set_error(WIN_INVALID_HANDLE);
    unlock_modules();
    return result;
}

FN(GetModuleFileNameA) { return module_filename(args, 0); }
FN(GetModuleFileNameW) { return module_filename(args, 1); }
FN(GetProcAddress) { return xp_get_proc(A(0), P(1)); }

static uint32_t load_path(const void* input, int wide, uint32_t flags) {
    if (!input || flags) return xp_error(flags ? WIN_NOT_SUPPORTED : WIN_INVALID_PARAMETER, 0);
    char* utf8 = wide ? xp_utf8(input) : NULL;
    char* path = wide && !utf8 ? NULL : xp_path(wide ? utf8 : input, wide ? 65001 : 0);
    free(utf8);
    if (!path) return 0;
    lock_modules();
    uint32_t result = load_library(path, 0);
    unlock_modules();
    free(path);
    return result;
}
FN(LoadLibraryA) { return load_path(P(0), 0, 0); }
FN(LoadLibraryW) { return load_path(P(0), 1, 0); }
FN(LoadLibraryExA) { return load_path(P(0), 0, A(2)); }
FN(LoadLibraryExW) { return load_path(P(0), 1, A(2)); }
FN(FreeLibrary) {
    if (xp_system_name(A(0))) return 1;
    lock_modules();
    loaded* l = by_address(A(0), 1);
    if (!l) { unlock_modules(); return xp_error(WIN_INVALID_HANDLE, 0); }
    if (l->refs) --l->refs;
    if (!l->pin && !l->loading && !l->refs) {
        l->loading = 1;
        if (l->attached) call_dll(l, 0);
        drop_module(l);
    }
    unlock_modules();
    return 1;
}
FN(DisableThreadLibraryCalls) {
    lock_modules();
    loaded* l = by_address(A(0), 1);
    int ok = l && l->tls < 0;
    if (ok) l->skip_thread = 1;
    unlock_modules();
    return ok ? 1 : xp_error(WIN_INVALID_PARAMETER, 0);
}

typedef struct environment { struct environment* next; char* name; char* value; } environment;
static environment* env;
static pthread_mutex_t env_lock = PTHREAD_MUTEX_INITIALIZER;
FN(GetCommandLineA) { return GUEST(command_line); }
FN(GetCommandLineW) { return GUEST(command_line_w); }

static char* ansi_to_utf8(const char* src) {
    uint16_t* wide = xp_widen(0, src, -1, NULL);
    char* out = wide ? xp_utf8(wide) : NULL;
    free(wide);
    return out;
}
static char* env_string(const void* ptr, int wide) { return wide ? xp_utf8(ptr) : ansi_to_utf8(ptr); }

static uint32_t env_var(uint32_t* args, int wide) {
    if (!P(0) || (A(2) && !P(1))) return xp_error(WIN_INVALID_PARAMETER, 0);
    char* key = env_string(P(0), wide);
    if (!key) return 0;
    pthread_mutex_lock(&env_lock);
    environment* e = env;
    while (e && strcasecmp(e->name, key)) e = e->next;
    int len = 0;
    if (e) {
        int n;
        uint16_t* v = xp_widen(65001, e->value, -1, &n);
        if (v) {
            if (wide) {
                len = n;
                if (A(2) >= (uint32_t)n) memcpy(P(1), v, n * 2);
            } else {
                len = xp_from_wide(0, 0, v, n, NULL, 0, NULL, NULL);
                if (A(2) >= (uint32_t)len) xp_from_wide(0, 0, v, n, P(1), A(2), NULL, NULL);
            }
            free(v);
        }
    } else xp_set_error(WIN_ENVVAR_NOT_FOUND);
    pthread_mutex_unlock(&env_lock);
    free(key);
    return len && A(2) >= (uint32_t)len ? len - 1 : len;
}
FN(GetEnvironmentVariableA) { return env_var(args, 0); }
FN(GetEnvironmentVariableW) { return env_var(args, 1); }

static uint32_t set_env(uint32_t* args, int wide) {
    if (!P(0)) return xp_error(WIN_INVALID_PARAMETER, 0);
    char* name = env_string(P(0), wide), *value = P(1) ? env_string(P(1), wide) : NULL;
    if (!name || !*name || strchr(name, '=') || (P(1) && !value)) {
        free(name); free(value);
        return xp_error(WIN_INVALID_PARAMETER, 0);
    }
    pthread_mutex_lock(&env_lock);
    environment** ptr = &env;
    while (*ptr && strcasecmp((*ptr)->name, name) < 0) ptr = &(*ptr)->next;
    environment* e = *ptr;
    uint32_t ok = 1;
    if (e && !strcasecmp(e->name, name)) {
        free(e->value);
        if (!value) { *ptr = e->next; free(e->name); free(e); }
        else e->value = value;
        free(name);
    } else if (value && (e = malloc(sizeof *e))) {
        *e = (environment){*ptr, name, value}; *ptr = e;
    } else {
        free(name); free(value);
        ok = xp_error(value ? WIN_NOT_ENOUGH_MEMORY : WIN_ENVVAR_NOT_FOUND, 0);
    }
    pthread_mutex_unlock(&env_lock);
    return ok;
}
FN(SetEnvironmentVariableA) { return set_env(args, 0); }
FN(SetEnvironmentVariableW) { return set_env(args, 1); }

static uint32_t env_block(int wide) {
    pthread_mutex_lock(&env_lock);
    size_t size = env ? 1 : 2;
    for (environment* e = env; e; e = e->next) size += strlen(e->name) + strlen(e->value) + 2;
    char* utf8 = malloc(size);
    if (!utf8) { pthread_mutex_unlock(&env_lock); return xp_error(WIN_NOT_ENOUGH_MEMORY, 0); }
    char* p = utf8;
    for (environment* e = env; e; e = e->next) p += sprintf(p, "%s=%s", e->name, e->value) + 1;
    memset(p, 0, utf8 + size - p);
    pthread_mutex_unlock(&env_lock);
    int len;
    uint16_t* text = xp_widen(65001, utf8, size, &len);
    free(utf8);
    if (wide || !text) return GUEST(text);
    int n = xp_from_wide(1, 0, text, len, NULL, 0, NULL, NULL);
    char* a = n ? malloc(n) : NULL;
    if (a) xp_from_wide(1, 0, text, len, a, n, NULL, NULL);
    else xp_set_error(WIN_NOT_ENOUGH_MEMORY);
    free(text);
    return GUEST(a);
}
FN(GetEnvironmentStrings) { return env_block(0); }
FN(GetEnvironmentStringsW) { return env_block(1); }
FN(FreeEnvironmentStrings) { free(P(0)); return 1; }


enum { RES_DIRECTORY = 2, RES_TYPE_MISSING = 1813, RES_NAME_MISSING = 1814 };

static const uint8_t* resource_part(const uint8_t* root, uint32_t size, uint32_t off, uint32_t bytes) {
    off &= 0x7fffffffu;
    return off <= size && bytes <= size - off ? root + off : NULL;
}

static const uint8_t* resource_entry(const uint8_t* root, uint32_t size, uint32_t off, uint32_t name, int first) {
    const uint8_t* dir = resource_part(root, size, off, 16);
    if (!dir) return NULL;
    uint32_t n = xp_u16(dir + 12) + xp_u16(dir + 14);
    const uint8_t* entry = resource_part(root, size, (off & 0x7fffffffu) + 16, n * 8);
    if (!entry) return NULL;
    for (uint32_t i = 0; i < n; ++i, entry += 8) {
        uint32_t key = xp_u32(entry);
        if (first || (name <= UINT16_MAX && name == key)) return entry;
        if (name <= UINT16_MAX || !(key & 0x80000000u)) continue;
        const uint8_t* text = resource_part(root, size, key, 2);
        if (!text) continue;
        uint32_t len = xp_u16(text);
        if (!resource_part(root, size, (key & 0x7fffffffu) + 2, len * 2)) continue;
        const uint16_t* value = (const void*)(uintptr_t)name;
        uint32_t j = 0;
        while (j < len && value[j] && xp_case(value[j], 1) == xp_case(xp_u16(text + 2 + j * 2), 1)) ++j;
        if (j == len && !value[j]) return entry;
    }
    return NULL;
}

static loaded* resource_module(uint32_t module) {
    return module && module != MAIN_MODULE ? by_address(module, 1) : by_address(xp_return_address(), 0);
}

static const uint8_t* find_resource(loaded* l, uint32_t type, uint32_t name) {
    uint32_t size, rva = l ? xp_pe_directory(&l->image, RES_DIRECTORY, &size) : 0;
    if (!rva) { xp_set_error(RES_TYPE_MISSING); return NULL; }
    const uint8_t* root = l->image.base + rva;
    const uint8_t* entry = resource_entry(root, size, 0, type, 0);
    if (!entry || !(xp_u32(entry + 4) & 0x80000000u)) { xp_set_error(RES_TYPE_MISSING); return NULL; }
    entry = resource_entry(root, size, xp_u32(entry + 4), name, 0);
    if (entry && (xp_u32(entry + 4) & 0x80000000u)) entry = resource_entry(root, size, xp_u32(entry + 4), 0, 1);
    else entry = NULL;
    if (entry && !(xp_u32(entry + 4) & 0x80000000u)) {
        const uint8_t* data = resource_part(root, size, xp_u32(entry + 4), 16);
        if (data && xp_pe_rva(&l->image, xp_u32(data), xp_u32(data + 4))) return data;
    }
    xp_set_error(RES_NAME_MISSING);
    return NULL;
}

const void* xp_resource(uint32_t module, uint32_t type, uint32_t name, uint32_t* size) {
    lock_modules();
    loaded* l = resource_module(module);
    const uint8_t* data = find_resource(l, type, name);
    const void* result = NULL;
    if (data) {
        *size = xp_u32(data + 4);
        result = xp_pe_rva(&l->image, xp_u32(data), *size);
    } else *size = 0;
    unlock_modules();
    return result;
}

FN(FindResourceW) {
    lock_modules();
    uint32_t result = GUEST(find_resource(resource_module(A(0)), A(2), A(1)));
    unlock_modules();
    return result;
}
FN(FindResourceA) {
    uint16_t* name = A(1) > UINT16_MAX ? xp_widen(0, P(1), -1, NULL) : NULL;
    uint16_t* type = A(2) > UINT16_MAX ? xp_widen(0, P(2), -1, NULL) : NULL;
    uint32_t a[] = {A(0), A(1) <= UINT16_MAX ? A(1) : GUEST(name), A(2) <= UINT16_MAX ? A(2) : GUEST(type)};
    uint32_t result = FindResourceW(a, NULL);
    free(name); free(type);
    return result;
}

static uint32_t resource_handle(uint32_t module, uint32_t handle, int get_size) {
    lock_modules();
    loaded* l = resource_module(module);
    uint32_t size, dir = l ? xp_pe_directory(&l->image, RES_DIRECTORY, &size) : 0;
    uint32_t result = 0;
    if (dir && size >= 16 && handle - GUEST(l->image.base + dir) <= size - 16) {
        const uint8_t* data = (const void*)(uintptr_t)handle;
        uint32_t bytes = xp_u32(data + 4);
        const void* ptr = xp_pe_rva(&l->image, xp_u32(data), bytes);
        if (ptr) result = get_size ? bytes : GUEST(ptr);
        else xp_set_error(WIN_INVALID_HANDLE);
    } else xp_set_error(WIN_INVALID_HANDLE);
    unlock_modules();
    return result;
}
FN(SizeofResource) { return resource_handle(A(0), A(1), 1); }
FN(LoadResource) { return resource_handle(A(0), A(1), 0); }
FN(LockResource) { return A(0); }

xp_win_api xp_module_api[] = {
    API(FindResourceA, 3), API(FindResourceW, 3), API(SizeofResource, 2), API(LoadResource, 2), API(LockResource, 1),
    API(GetModuleHandleA, 1), API(GetModuleHandleW, 1), API(GetModuleHandleExA, 3), API(GetModuleHandleExW, 3),
    API(GetModuleFileNameA, 3), API(GetModuleFileNameW, 3), API(GetProcAddress, 2), API(DisableThreadLibraryCalls, 1),
    API(LoadLibraryA, 1), API(LoadLibraryW, 1), API(LoadLibraryExA, 3), API(LoadLibraryExW, 3), API(FreeLibrary, 1),
    API(GetCommandLineA, 0), API(GetCommandLineW, 0), API(GetEnvironmentStrings, 0),
    ALIAS(GetEnvironmentStringsA, GetEnvironmentStrings, 0), API(GetEnvironmentStringsW, 0),
    ALIAS(FreeEnvironmentStringsA, FreeEnvironmentStrings, 1), ALIAS(FreeEnvironmentStringsW, FreeEnvironmentStrings, 1),
    API(GetEnvironmentVariableA, 3), API(GetEnvironmentVariableW, 3), API(SetEnvironmentVariableA, 2),
    API(SetEnvironmentVariableW, 2), END
};
