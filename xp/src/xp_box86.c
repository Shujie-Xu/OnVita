// Everything the vendored box86 sources expect from the parts of box86 that are not vendored:
// settings, and hooks into its ELF loader, signal handling and tracing, none of which exist here.
#include "xp_internal.h"
#include <stdio.h>
#include "debug.h"
#include "box86context.h"
#include "x86emu.h"
#include "x86run.h"
#include "emu/x86emu_private.h"
#include "emu/x86run_private.h"

int box86_log = 0, box86_dump = 0, box86_sse_flushto0 = 0, box86_wine = 1, box86_x87_no80bits = 0;
int trace_emm = 0, trace_xmm = 0;
uintptr_t trace_start = 0, trace_end = 0;
uint32_t default_fs = 0x3b;
FILE* ftrace;
box86context_t* my_context;

void* GetSegmentBase(uint32_t desc) { (void)desc; return xp_teb(); }
int GetTID(void) { return (int)xp_thread_id(); }
#ifndef DYNAREC
int DynaRun(x86emu_t* emu) { return Run(emu, 0); }
#endif
void* getAlternate(void* addr) { return addr; }
const char* ElfName(elfheader_t* h) { (void)h; return ""; }
elfheader_t* FindElfAddress(box86context_t* c, uintptr_t a) { (void)c; (void)a; return NULL; }
const char* FindNearestSymbolName(elfheader_t* h, void* p, uintptr_t* s, uint32_t* z) { (void)h; (void)p; (void)s; (void)z; return NULL; }
void* GetBaseAddress(elfheader_t* h) { (void)h; return NULL; }
const char* GetNameOffset(lib_t* m, void* o) { (void)m; (void)o; return NULL; }
void MarkElfInitDone(elfheader_t* h) { (void)h; }
void RunElfInit(elfheader_t* h, x86emu_t* emu) { (void)h; (void)emu; }
uint32_t RunFunctionWithEmu(x86emu_t* emu, int q, uintptr_t f, int n, ...) { (void)emu; (void)q; (void)f; (void)n; return 0; }
void Push16(x86emu_t* emu, uint16_t v) { R_ESP -= 2; *(uint16_t*)R_ESP = v; }
uint16_t Pop16(x86emu_t* emu) { uint16_t v = *(uint16_t*)R_ESP; R_ESP += 2; return v; }
int my_setcontext(x86emu_t* emu, void* ucp) { (void)emu; (void)ucp; return 0; }
x86emu_t* x86emu_fork(x86emu_t* e, int t) { (void)t; return e; }
void x86Syscall(x86emu_t* emu) { (void)emu; xp_fail("guest issued a system call"); }
void emit_signal(x86emu_t* emu, int sig, void* addr, int code) {
    (void)emu; (void)code;
    xp_failf("guest fault %d at %p", sig, addr);
}
void emit_div0(x86emu_t* emu, void* addr, int code) { emit_signal(emu, 8, addr, code); }
void my_cpuid(x86emu_t* emu, uint32_t leaf) {
    // A plain Pentium: FPU, TSC, CMPXCHG8, CMOV. No MMX or SSE, so plugins take their scalar paths.
    R_EAX = R_EBX = R_ECX = R_EDX = 0;
    if (leaf == 0) { R_EAX = 1; R_EBX = 0x756E6547; R_EDX = 0x49656E69; R_ECX = 0x6C65746E; }
    else if (leaf == 1) { R_EAX = 0x601; R_EDX = 1 | 1 << 4 | 1 << 8 | 1 << 15; }
}

#ifdef DYNAREC
// Settings and hooks the box86 dynarec expects from the rest of box86.
int box86_dynarec = 1, box86_dynarec_log = 0, box86_dynarec_dump = 0, box86_dynarec_forced = 0, box86_dynarec_largest = 0,
    box86_dynarec_bigblock = 1, box86_dynarec_forward = 128, box86_dynarec_strongmem = 0, box86_dynarec_x87double = 0,
    box86_dynarec_fastnan = 1, box86_dynarec_fastround = 1, box86_dynarec_safeflags = 1, box86_dynarec_callret = 0,
    box86_dynarec_hotpage = 16, box86_dynarec_bleeding_edge = 1, box86_dynarec_jvm = 0, box86_dynarec_tbb = 0,
    box86_dynarec_wait = 1, box86_dynarec_fastpage = 0, box86_dynarec_test = 0, box86_dynarec_missing = 0,
    box86_dynarec_trace = 0;
uintptr_t box86_nodynarec_start = 0, box86_nodynarec_end = 0;
int arm_vfp = 3, arm_swap = 0, arm_div = 0, arm_v8 = 0, arm_aes = 0, arm_pmull = 0;  // Cortex-A9
uintptr_t box86_pagesize = 4096;
int box86_mapclean = 0, cycle_log = 0;
int isRetX87Wrapper(void* fn) { (void)fn; return 0; }
int hasAlternate(void* addr) { (void)addr; return 0; }
int checkUnlockMutex(void* m) { (void)m; return 0; }
void* GetNativeFnc(uintptr_t fn) { (void)fn; return NULL; }
int RunTest(x86test_t* test) { (void)test; return 0; }
void PltResolver(x86emu_t* emu) { (void)emu; }
const char* DecodeX86Trace(void* dec, uint32_t p) { (void)dec; (void)p; return ""; }
// Translated code is never write-protected: plugin code does not rewrite itself, and Vita has no
// page-fault handler to catch a protected write with.
int xp_mprotect(void* addr, size_t size, int prot) { (void)addr; (void)size; (void)prot; return 0; }
#endif
