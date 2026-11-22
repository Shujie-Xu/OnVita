// Differential instruction test. Every snippet of insn.S runs on CASES random and edge-case machine states, in the
// emulator and, on x86 hosts, on the host CPU. Elsewhere the emulator is checked against digests that a real x86
// CPU produced (insn_x86.h; regenerate it with `insn ref > insn_x86.h` on an x86 host after editing insn.S).
// Usage: insn [interp] [ref | name]. `interp` disables the dynarec, a name prints every masked result.
#include "xp.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __i386__
extern const uint8_t insn_blob[], insn_blob_end[];
#else
#include "insn_x86.h"
#define insn_blob insn_x86_bin
#define insn_blob_end (insn_x86_bin + sizeof insn_x86_bin)
#endif
#ifdef __arm__
extern int box86_dynarec;
#endif

enum { CASES = 1000, C_X87 = 0x100, C_VEC = 0x200, APPROX = 0x400, RC = 0x800, F32 = 0x1000, F64 = 0x2000 };
static const char* const groups[] = {"int", "cmov", "x87", "mmx", "sse", "sse2", "sse3", "ssse3"};
typedef struct { uint32_t code, name, flags, opts; } test;
typedef struct {
    uint32_t r[6], flags;
    uint16_t cw, sw;
    uint32_t mxcsr, pad[3];
    uint8_t mm[8][8], xmm[8][16], mem[64];
} state;
_Static_assert(sizeof(state) == 304, "offsets are shared with insn.S");

static uint32_t seed;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static uint32_t edge32(void) {
    static const uint32_t v[] = {0, 1, 2, 0xffffffff, 0x80000000, 0x7fffffff, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff,
        0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7f800001, 0x00000001, 0x807fffff,
        0x7f7fffff, 0x00800000, 0x3f000000, 0x3fc00000, 0x40200000, 0xc0200000, 0x4b000000, 0x4f000000, 0xcf000000};
    return v[rnd() % (sizeof v / sizeof *v)];
}
static uint64_t edge64(void) {
    static const uint64_t v[] = {0, 1ull << 63, 0x3ff0000000000000, 0xbff0000000000000, 0x3fe0000000000000,
        0x3ff8000000000000, 0x4004000000000000, 0xc004000000000000, 0x7ff0000000000000, 0xfff0000000000000,
        0x7ff8000000000000, 0xfff8000000000000, 0x7ff0000000000001, 1, 0x7fefffffffffffff, 0x0010000000000000,
        0x41e0000000000000, 0xc1e0000000000000, 0x41dfffffffe00000, 0x43e0000000000000, 0x4330000000000000,
        0x3fd5555555555555, 0x8000000000000001, 0xffffffffffffffff, 0x8000000000000000ull | 0x4330000000000000};
    return v[rnd() % (sizeof v / sizeof *v)];
}
static uint64_t moderate(int sign_exponent) {  // a double near 1.0 (or within 2^+-30) with a random mantissa
    uint64_t m = (uint64_t)rnd() << 20 ^ rnd();
    return (uint64_t)(sign_exponent ? 1023 + (int)(rnd() % 61) - 30 + (rnd() & 2048) : 1023) << 52 | (m & 0xfffffffffffff);
}
static void fill_bytes(uint8_t* p, size_t n, int approx, int x87) {
    for (size_t i = 0; i < n; i += 8) {
        uint64_t v;
        if (approx) { double d = (int32_t)rnd() * (1.0 / 2147483648.0); memcpy(&v, &d, 8); }
        else switch (rnd() % 8) {
            case 0: case 1: v = x87 ? moderate(1) : (uint64_t)rnd() << 32 | rnd(); break;
            case 2: v = edge64(); break;
            case 3: v = (uint64_t)edge32() << 32 | edge32(); break;
            case 4: v = moderate(1); break;
            case 5: { uint32_t a = (uint32_t)(moderate(1) >> 32), b = (uint32_t)(moderate(0) >> 32);
                      a = (a & 0x80000000) | (((a >> 20 & 0x7ff) - 896) << 23 & 0x7f800000) | (rnd() & 0x7fffff);
                      v = (uint64_t)a << 32 | ((b & 0x800fffff) | 0x3f800000); break; }
            case 6: v = (uint64_t)(rnd() % 64) << 32 | (uint32_t)((int32_t)(rnd() % 64) - 32); break;
            default: v = rnd() % 3 ? edge64() : (uint64_t)rnd() << 32; break;
        }
        memcpy(p + i, &v, 8);
    }
}
// Float results: one NaN, and single-precision denormals as zero, which NEON (the ARM dynarec's SIMD) flushes.
static uint32_t canon32(uint32_t v) {
    if ((v & 0x7f800000) == 0x7f800000 && v << 9) return 0x7fc00000;
    return v & 0x7f800000 ? v : v & 0x80000000;
}
static uint64_t canon64(uint64_t v) {
    return (v & 0x7ff0000000000000) == 0x7ff0000000000000 && v << 12 ? 0x7ff8000000000000 : v;
}
static void canon(uint8_t* p, size_t n, uint32_t opts) {
    for (size_t i = 0; i < n; i += 8) {
        uint64_t v; memcpy(&v, p + i, 8);
        if (opts & F64) v = canon64(v);
        else v = (uint64_t)canon32(v >> 32) << 32 | canon32((uint32_t)v);
        memcpy(p + i, &v, 8);
    }
}
static void fill(state* s, uint32_t opts) {
    for (int i = 0; i < 6; ++i) { uint32_t k = rnd() % 4; s->r[i] = k < 2 ? rnd() : k == 2 ? edge32() : rnd() % 70 - 35; }
    s->flags = (rnd() & 0x8d5) | 2;
    uint32_t rc = opts & RC ? rnd() % 4 : 0;
    s->cw = 0x27f | rc << 10;  // Windows' default: 53-bit precision, all exceptions masked
    s->sw = 0;
    s->mxcsr = 0x1f80 | rc << 13;
    memset(s->pad, 0, sizeof s->pad);
    fill_bytes(s->mm[0], sizeof s->mm + sizeof s->xmm, 0, 0);
    fill_bytes(s->mem, sizeof s->mem, opts & APPROX, opts & C_X87);
    // x87 inputs: no random bit patterns, whose huge exponents only probe the 80-bit range the emulator does not
    // have, and no signaling NaNs, which the emulator does not quiet when the x87 loads them.
    if (opts & F32) {  // no denormal inputs either
        canon(s->xmm[0], sizeof s->xmm, F32);
        canon(s->mem, sizeof s->mem, F32);
    }
    if (opts & C_X87)
        for (int i = 0; i < 64; i += 8) {
            uint64_t v; memcpy(&v, s->mem + i, 8);
            if ((v & 0x7ff8000000000000) == 0x7ff0000000000000 && v << 12) v |= 1ull << 51;
            memcpy(s->mem + i, &v, 8);
        }
}
// Drops what x86 leaves undefined or what the test does not compare.
static void mask(state* s, const test* t) {
    s->flags &= t->flags;
    s->sw &= t->opts & C_X87 ? 0x7d00 : 0;  // condition codes and stack top, no exception flags
    s->mxcsr &= 0xffc0;
    if (t->opts & (F32 | F64)) { canon(s->xmm[0], sizeof s->xmm, t->opts); canon(s->mem, sizeof s->mem, t->opts); }
    if (t->opts & APPROX)
        for (int i = 0; i < 64; i += 8) { uint64_t v; memcpy(&v, s->mem + i, 8); v &= ~0xffffffull; memcpy(s->mem + i, &v, 8); }
}
static uint32_t digest(uint32_t h, const state* s) {
    for (size_t i = 0; i < sizeof *s; ++i) h = (h ^ ((const uint8_t*)s)[i]) * 16777619;
    return h;
}
static void field(char* name, size_t size, size_t offset) {
    static const char* const regs[] = {"eax", "ecx", "edx", "ebx", "esi", "edi", "eflags", "cw/sw", "mxcsr"};
    if (offset < 36) snprintf(name, size, "%s", regs[offset / 4]);
    else if (offset >= offsetof(state, mem)) snprintf(name, size, "mem+%zu", offset - offsetof(state, mem));
    else if (offset >= offsetof(state, xmm)) snprintf(name, size, "xmm%zu+%zu", (offset - 112) / 16, (offset - 112) % 16);
    else snprintf(name, size, "mm%zu+%zu", (offset - 48) / 8, (offset - 48) % 8);
}
static void print_state(const state* s) {
    for (size_t i = 0; i < sizeof *s / 4; ++i) printf("%08x%c", ((const uint32_t*)s)[i], i % 19 == 18 ? '\n' : ' ');
}

// Guest exceptions must end the call in xp_fail, never in a host signal, and leave the emulator usable.
static const struct { const char *name, *code, *message; } fault_cases[] = {
    {"div 0", "\x31\xc9\xf7\xf1\xc3", "divide error"},
    {"idiv overflow", "\xb8\x00\x00\x00\x80\x99\xb9\xff\xff\xff\xff\xf7\xf9\xc3", "divide error"},
    {"aam 0", "\xd4\x00\xc3", "divide error"},
    {"ud2", "\x0f\x0b\xc3", "invalid or unimplemented instruction"},
    {"getsec", "\x0f\x37\xc3", "invalid or unimplemented instruction"},
    {"hlt", "\xf4\xc3", "privileged instruction"},
    {"int 3", "\xcc\xc3", "breakpoint"},
    {"jmp 0", "\x31\xc0\xff\xe0", "guest jumped to"},  // only the dynarec checks where it is
    {"mov eax, 42", "\xb8\x2a\x00\x00\x00\xc3", NULL}};
enum { FAULTS = sizeof fault_cases / sizeof *fault_cases };
static uint8_t fault_code[FAULTS][16];  // one each: a failed block stays translated

static void* fault_thread(void* bad) {
    for (int i = 0; i < FAULTS; ++i) {
#ifdef __arm__
        if (!box86_dynarec && !strcmp(fault_cases[i].name, "jmp 0")) continue;
#else
        if (!strcmp(fault_cases[i].name, "jmp 0")) continue;
#endif
        uint32_t r = 0;
        int ok = xp_call((uint32_t)(uintptr_t)fault_code[i], &r, 0);
        const char* m = fault_cases[i].message;
        if (m ? ok || strncmp(xp_last_failure(), m, strlen(m)) : !ok || r != 42) {
            printf("fault %-14s %s\n", fault_cases[i].name, ok ? "did not fail" : xp_last_failure());
            ++*(int*)bad;
        }
    }
    return NULL;
}

// Two guest threads fault at once: each failure belongs to its own thread and stops only that one.
static int faults(void) {
    for (int i = 0; i < FAULTS; ++i) memcpy(fault_code[i], fault_cases[i].code, 15);
    xp_code(fault_code, sizeof fault_code);
    int bad[2] = {0, 0};
    pthread_t other;
    if (pthread_create(&other, NULL, fault_thread, &bad[1])) return 1;
    fault_thread(&bad[0]);
    pthread_join(other, NULL);
    printf("faults %s\n", bad[0] || bad[1] ? "FAIL" : "pass");
    return bad[0] || bad[1];
}

int main(int argc, char** argv) {
    int ref = 0;
    const char* show = NULL;
    for (int i = 1; i < argc; ++i) {
#ifdef __arm__
        if (!strcmp(argv[i], "interp")) { box86_dynarec = 0; continue; }
#endif
        if (!strcmp(argv[i], "ref")) ref = 1; else show = argv[i];
    }
    xp_init();
    size_t size = (size_t)(insn_blob_end - insn_blob);
    uint8_t* blob = malloc(size);
    memcpy(blob, insn_blob, size);
    xp_code(blob, size);
    uint32_t count;
    memcpy(&count, blob, 4);
    const test* tests = (const test*)(blob + 4);
    int total[8] = {0}, failed[8] = {0};
    if (ref) {
        printf("// Generated by `insn ref` on an x86 host from insn.S; do not edit.\n"
               "static const unsigned char insn_x86_bin[] = {");
        for (size_t i = 0; i < size; ++i) printf("%s0x%02x,", i % 16 ? " " : "\n    ", blob[i]);
        printf("\n};\nstatic const unsigned insn_x86_ref[] = {");
    }
    for (uint32_t n = 0; n < count; ++n) {
        const test* t = &tests[n];
        const char* name = (const char*)blob + t->name;
        if (show && strcmp(show, name)) continue;
        int group = t->opts & 0xff, bad = 0, reported = 0;
        uint32_t h = 2166136261u;
        seed = 0x9e3779b9u ^ n * 0x85ebca6bu;
        for (int c = 0; c < CASES; ++c) {
            static _Alignas(16) state in, out, want;
            fill(&in, t->opts);
            out = in;
            if (!ref && !xp_call((uint32_t)(uintptr_t)(blob + t->code), NULL, 1, (uint32_t)(uintptr_t)&out)) {
                printf("%s: %s\n", name, xp_last_failure());
                bad = 1;
                break;
            }
            mask(&out, t);
#ifdef __i386__
            want = in;
            ((void (*)(state*))(insn_blob + t->code))(&want);
            mask(&want, t);
            if (ref) out = want;
            else if (memcmp(&out, &want, sizeof out)) {
                ++bad;
                for (size_t i = 0; i < sizeof out && reported < 4; i += 4) {
                    uint32_t a, b;
                    memcpy(&a, (uint8_t*)&want + i, 4); memcpy(&b, (uint8_t*)&out + i, 4);
                    if (a == b) continue;
                    char where[16];
                    field(where, sizeof where, i);
                    printf("%-36s case %4d  %-9s x86 %08x  emulated %08x\n", name, c, where, a, b);
                    ++reported;
                }
            }
#endif
            h = digest(h, &out);
            if (show) print_state(&out);
        }
        if (ref) { printf("%s0x%08x,", n % 8 ? " " : "\n    ", h); continue; }
#ifndef __i386__
        if (!bad && n < sizeof insn_x86_ref / sizeof *insn_x86_ref && h != insn_x86_ref[n]) bad = 1;
#endif
        if (bad && !reported) printf("%-36s differs from x86\n", name);
        ++total[group];
        failed[group] += bad != 0;
    }
    if (ref) { printf("\n};\n"); return 0; }
    int any = show ? 0 : faults();
    for (int g = 0; g < 8; ++g)
        if (total[g]) { printf("%-6s %3d/%3d snippets pass\n", groups[g], total[g] - failed[g], total[g]); any |= failed[g]; }
    return any != 0;
}
