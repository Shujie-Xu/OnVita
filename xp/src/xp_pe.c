// Maps, relocates and binds 32-bit PE images.
#include "xp_win32.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/mman.h>
#endif

uint16_t xp_u16(const void* p) { uint16_t v; memcpy(&v, p, 2); return v; }
uint32_t xp_u32(const void* p) { uint32_t v; memcpy(&v, p, 4); return v; }
#define U16(p) xp_u16(p)
#define U32(p) xp_u32(p)

static int span(size_t size, uint32_t at, size_t bytes) { return at <= size && bytes <= size - at; }

static uint64_t missing_import(uint32_t* args, void* user) {
    (void)args;
    xp_failf("unimplemented import %s", (const char*)user);
    return 0;
}

static uint32_t missing(const char* dll, const char* name) {
    char symbol[256];
    if (GUEST(name) <= UINT16_MAX) snprintf(symbol, sizeof symbol, "%s!#%u", dll, GUEST(name));
    else snprintf(symbol, sizeof symbol, "%s!%s", dll, name);
    char* label = strdup(symbol);
    if (!label) return 0;
    return xp_host(label, missing_import, label, 0, XP_CDECL);
}

void* xp_pe_rva(const xp_module* m, uint32_t rva, uint32_t size) {
    return span(m->size, rva, size) ? m->base + rva : NULL;
}

const char* xp_pe_string(const xp_module* m, uint32_t rva) {
    const char* s = xp_pe_rva(m, rva, 1);
    return s && memchr(s, 0, m->size - rva) ? s : NULL;
}

uint32_t xp_pe_directory(const xp_module* m, unsigned index, uint32_t* size) {
    const uint8_t* nt = m->base + U32(m->base + 0x3c), *opt = nt + 24;
    uint32_t offset = 96 + index * 8;
    *size = 0;
    if (index >= U32(opt + 92) || offset + 8 > U16(nt + 20)) return 0;
    uint32_t rva = U32(opt + offset), n = U32(opt + offset + 4);
    if (!rva || !n || !xp_pe_rva(m, rva, n)) return 0;
    *size = n;
    return rva;
}

static int relocate(xp_module* m, uint32_t delta) {
    if (!delta) return 1;
    uint32_t size, rva = xp_pe_directory(m, 5, &size);
    if (!rva) return 0;
    for (uint32_t at = 0; at < size;) {
        if (size - at < 8) return 0;
        const uint8_t* block = m->base + rva + at;
        uint32_t page = U32(block), n = U32(block + 4);
        if (n < 8 || n > size - at || n % 2 || !span(m->size, page, 1)) return 0;
        for (uint32_t i = 8; i < n; i += 2) {
            uint16_t entry = U16(block + i);
            if (!entry || !(entry >> 12)) continue;
            if ((entry >> 12) != 3 || (entry & 0xfff) > UINT32_MAX - page) return 0;
            uint8_t* target = xp_pe_rva(m, page + (entry & 0xfff), 4);
            if (!target) return 0;
            uint32_t value = U32(target) + delta;
            memcpy(target, &value, 4);
        }
        at += n;
    }
    return 1;
}

void xp_pe_unmap(xp_module* m) {
    if (!m->base) return;
    xp_forget_image(m);
    xp_invalidate_code(m->base, (m->size + XP_PAGE_SIZE - 1) & ~(XP_PAGE_SIZE - 1));
#ifdef __linux__
    munmap(m->base, m->size);
#else
    free(m->base);
#endif
    *m = (xp_module){0};
}

static int record_pages(const xp_module* m, uint32_t headers, const uint8_t* section, uint32_t nsect) {
    uint32_t pages = (m->size + XP_PAGE_SIZE - 1) / XP_PAGE_SIZE;
    uint8_t* protection = calloc(pages, 1);
    if (!protection) return 0;
    memset(protection, 2, (headers + XP_PAGE_SIZE - 1) / XP_PAGE_SIZE); // readable headers
    for (uint32_t i = 0; i < nsect; ++i, section += 40) {
        uint32_t rva = U32(section + 12), bytes = U32(section + 8);
        if (!bytes) bytes = U32(section + 16);
        if (!bytes) continue;
        if (!span(m->size, rva, bytes)) { free(protection); return 0; }
        unsigned permissions = U32(section + 36) >> 29; // execute, read, write
        uint32_t end = (rva + bytes + XP_PAGE_SIZE - 1) / XP_PAGE_SIZE;
        for (uint32_t page = rva / XP_PAGE_SIZE; page < end; ++page) protection[page] |= permissions;
        if (permissions & 1) xp_code(m->base + rva, bytes);
    }
    static const uint8_t page_flags[] = {1, 0x10, 2, 0x20, 4, 0x40, 4, 0x40};
    for (uint32_t i = 0; i < pages; ++i) protection[i] = page_flags[protection[i]];
    int ok = xp_record_image(m, protection, pages);
    free(protection);
    return ok;
}

int xp_pe_map(xp_module* m, const uint8_t* image, size_t length, int mapped) {
    *m = (xp_module){0};
    if (!image || length < 0x40 || U16(image) != 0x5a4d) return 0;
    uint32_t nt_offset = U32(image + 0x3c);
    if (!span(length, nt_offset, 24)) return 0;
    const uint8_t* nt = image + nt_offset, *opt = nt + 24;
    if (U32(nt) != 0x4550 || U16(nt + 4) != 0x14c) return 0;
    uint32_t opt_size = U16(nt + 20), nsect = U16(nt + 6);
    if (opt_size < 96 || !span(length, nt_offset + 24, opt_size + nsect * 40) || U16(opt) != 0x10b) return 0;
    uint32_t size = U32(opt + 56), headers = U32(opt + 60), entry = U32(opt + 16);
    if (!size || size > 0x10000000 || headers > size || headers > length ||
        nt_offset + 24 + opt_size + nsect * 40 > headers || entry >= size) return 0;
    uint32_t preferred = U32(opt + 28);
    uint8_t* base = NULL;
#ifdef __linux__
    void* p = mmap((void*)(uintptr_t)preferred, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return 0;
    base = p;
#else
    uint32_t allocation = (size + XP_PAGE_SIZE - 1) & ~(XP_PAGE_SIZE - 1);
    if (posix_memalign((void**)&base, XP_PAGE_SIZE, allocation)) return 0;
    memset(base, 0, allocation);
#endif
    *m = (xp_module){base, size, entry};
    if (mapped) memcpy(base, image, length < size ? length : size);
    else {
        memcpy(base, image, headers);
        const uint8_t* section = opt + opt_size;
        for (uint32_t i = 0; i < nsect; ++i, section += 40) {
            uint32_t bytes = U32(section + 16), offset = U32(section + 20), rva = U32(section + 12);
            if (!bytes) continue;
            if (rva < headers || !span(length, offset, bytes) || !span(size, rva, bytes)) goto error;
            memcpy(base + rva, image + offset, bytes);
        }
    }
    if (!relocate(m, GUEST(base) - preferred)) goto error;
    if (!record_pages(m, headers, opt + opt_size, nsect)) goto error;
    return 1;
error:
    xp_pe_unmap(m);
    return 0;
}

int xp_pe_bind(const xp_module* m, xp_resolver resolve, int resolve_ordinals) {
    uint32_t size, imports = xp_pe_directory(m, 1, &size);
    if (!imports) return 1;
    for (uint32_t at = 0; at + 20 <= size; at += 20) {
        const uint8_t* d = m->base + imports + at;
        uint32_t name_rva = U32(d + 12);
        if (!name_rva) return 1;
        const char* dll = xp_pe_string(m, name_rva);
        uint32_t iat = U32(d + 16), names = U32(d) ? U32(d) : iat;
        if (!dll || !iat || iat >= m->size || names >= m->size) return 0;
        uint32_t slots = (m->size - iat) / 4, entries = (m->size - names) / 4;
        if (entries < slots) slots = entries;
        uint32_t i;
        for (i = 0; i < slots; ++i) {
            uint32_t sym = U32(m->base + names + 4 * i);
            if (!sym) break;
            const char* name;
            if (sym & 0x80000000u) name = (const char*)(uintptr_t)(sym & 0xffff);
            else if (sym < m->size && m->size - sym > 2) name = xp_pe_string(m, sym + 2);
            else return 0;
            if (!name && !(sym & 0x80000000u)) return 0;
            const char* lookup = (sym & 0x80000000u) && !resolve_ordinals ? "(ordinal)" : name;
            uint32_t proc = resolve ? resolve(dll, lookup) : 0;
            if (!proc) proc = missing(dll, name);
            if (!proc) return 0;
            memcpy(m->base + iat + 4 * i, &proc, 4);
        }
        if (i == slots) return 0;
    }
    return 0;
}

uint32_t xp_pe_export(const xp_module* m, const char* name, const char** forward) {
    uint32_t size, rva = xp_pe_directory(m, 0, &size);
    *forward = NULL;
    if (!rva || size < 40) return 0;
    const uint8_t* e = m->base + rva;
    uint32_t count = U32(e + 20), functions = U32(e + 28), index = UINT32_MAX;
    if (count > m->size / 4 || !span(m->size, functions, count * 4)) return 0;
    if (GUEST(name) <= UINT16_MAX) index = GUEST(name) - U32(e + 16);
    else {
        uint32_t names_count = U32(e + 24), names = U32(e + 32), ordinals = U32(e + 36);
        if (names_count > m->size / 4 || !span(m->size, names, names_count * 4) ||
            !span(m->size, ordinals, names_count * 2)) return 0;
        uint32_t lo = 0, hi = names_count;
        while (lo < hi) {
            uint32_t i = (lo + hi) / 2;
            const char* entry = xp_pe_string(m, U32(m->base + names + 4 * i));
            if (!entry) return 0;
            int order = strcmp(entry, name);
            if (!order) { index = U16(m->base + ordinals + 2 * i); break; }
            if (order < 0) lo = i + 1;
            else hi = i;
        }
    }
    if (index >= count) return 0;
    uint32_t function = U32(m->base + functions + 4 * index);
    if (!function || function >= m->size) return 0;
    if (function - rva < size) {
        *forward = xp_pe_string(m, function);
        return 0;
    }
    return GUEST(m->base + function);
}
