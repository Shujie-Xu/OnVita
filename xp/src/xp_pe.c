// Loads 32-bit PE images: sections, base relocations, imports and exports.
#include "xp_internal.h"
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <sys/mman.h>
#endif

static uint64_t missing_import(uint32_t* args, void* user) {
    (void)args;
    xp_failf("unimplemented import %s", (const char*)user);
    return 0;
}
static uint16_t u16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t u32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

int xp_load(xp_module* m, const uint8_t* image, size_t length, int mapped, xp_resolver resolve) {
    if (length < 0x40 || u16(image) != 0x5a4d) return 0;
    const uint8_t* nt = image + u32(image + 0x3c);
    if (u32(nt) != 0x4550 || u16(nt + 4) != 0x14c) return 0;
    const uint8_t* opt = nt + 24;
    uint32_t preferred = u32(opt + 28);
    m->size = u32(opt + 56);
    m->entry = u32(opt + 16);
    m->base = NULL;
#ifdef __linux__
    void* at = mmap((void*)(uintptr_t)preferred, m->size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (at != MAP_FAILED) m->base = at;
#endif
    if (!m->base && posix_memalign((void**)&m->base, 4096, m->size)) return 0;
    memset(m->base, 0, m->size);
    xp_code(m->base, m->size);
    if (mapped) {
        memcpy(m->base, image, length < m->size ? length : m->size);
    } else {
        memcpy(m->base, image, u32(opt + 60));
        const uint8_t* section = opt + u16(nt + 20);
        for (int i = 0; i < u16(nt + 6); ++i, section += 40) {
            uint32_t raw = u32(section + 16), offset = u32(section + 20), rva = u32(section + 12);
            if (offset + raw > length || rva + raw > m->size) return 0;
            memcpy(m->base + rva, image + offset, raw);
        }
    }
    const uint8_t* dir = opt + 96;
    uint32_t delta = (uint32_t)(uintptr_t)m->base - preferred;
    uint32_t reloc = u32(dir + 8 * 5), reloc_size = u32(dir + 8 * 5 + 4);
    if (delta && !reloc) return 0;
    for (uint32_t at = 0; delta && at + 8 <= reloc_size;) {
        const uint8_t* block = m->base + reloc + at;
        uint32_t page = u32(block), size = u32(block + 4);
        if (size < 8) return 0;
        for (uint32_t i = 8; i + 2 <= size; i += 2) {
            uint16_t entry = u16(block + i);
            if (entry >> 12 == 3) {
                uint8_t* target = m->base + page + (entry & 0xfff);
                uint32_t v = u32(target) + delta;
                memcpy(target, &v, 4);
            }
        }
        at += size;
    }
    uint32_t imports = u32(dir + 8);
    for (const uint8_t* d = m->base + imports; imports && u32(d + 12); d += 20) {
        const char* dll = (const char*)m->base + u32(d + 12);
        uint32_t names = u32(d) ? u32(d) : u32(d + 16);
        uint32_t* thunk = (uint32_t*)(m->base + u32(d + 16));
        for (const uint8_t* n = m->base + names; u32(n); n += 4, ++thunk) {
            const char* name = (u32(n) & 0x80000000u) ? "(ordinal)" : (const char*)m->base + u32(n) + 2;
            uint32_t address = resolve(dll, name);
            *thunk = address ? address : xp_host(name, missing_import, strdup(name), 0, XP_CDECL);
        }
    }
    return 1;
}

uint32_t xp_export(const xp_module* m, const char* name) {
    const uint8_t* nt = m->base + u32(m->base + 0x3c);
    uint32_t rva = u32(nt + 24 + 96);
    if (!rva) return 0;
    const uint8_t* e = m->base + rva;
    uint32_t count = u32(e + 24);
    const uint32_t* functions = (const uint32_t*)(m->base + u32(e + 28));
    const uint32_t* names = (const uint32_t*)(m->base + u32(e + 32));
    const uint16_t* ordinals = (const uint16_t*)(m->base + u32(e + 36));
    for (uint32_t i = 0; i < count; ++i)
        if (!strcmp((const char*)m->base + names[i], name))
            return (uint32_t)(uintptr_t)m->base + functions[ordinals[i]];
    return 0;
}
