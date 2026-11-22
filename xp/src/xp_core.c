// Emulator set-up, traps into host functions, and calls into guest code.
#include "xp_internal.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "debug.h"
#include "custommem.h"
#include "box86context.h"
#include "x86emu.h"
#include "x86run.h"
#include "emu/x86emu_private.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"  // upstream header, kept unmodified
#include "emu/x87emu_private.h"
#pragma GCC diagnostic pop

extern FILE* ftrace;
uint8_t xp_teb[0x1000];
static char failure[256];

typedef struct { const char* name; xp_host_fn fn; void* user; int nargs, convention; } trap;
enum { TRAP_BYTES = 16, MAX_TRAPS = 8192 };
static uint8_t* trap_code;
static trap traps[MAX_TRAPS];
static int trap_count;
static x86emu_t* emu;
static int failed, depth;
static xp_foreign_fn foreign;

void xp_failf(const char* format, ...) {
    va_list va;
    va_start(va, format);
    vsnprintf(failure, sizeof failure, format, va);
    va_end(va);
    failed = 1;
    emu->quit = 1;
}
void xp_fail(const char* reason) { xp_failf("%s", reason); }
const char* xp_last_failure(void) { return failure; }

// Guest code is what xp_code was told about. Any other address the guest jumps to is the host's.
enum { MAX_CODE_RANGES = 64 };
static struct { uintptr_t start, end; } code_ranges[MAX_CODE_RANGES];
static int code_range_count;

void xp_code(void* start, size_t size) {
    uintptr_t s = (uintptr_t)start, e = s + size;
    int i = 0;
    while (i < code_range_count && (e < code_ranges[i].start || s > code_ranges[i].end)) ++i;  // touching merges
    if (i == MAX_CODE_RANGES) { xp_failf("more than %d separate code ranges", MAX_CODE_RANGES); return; }
    if (i == code_range_count) { code_ranges[i].start = s; code_ranges[i].end = e; ++code_range_count; }
    if (s < code_ranges[i].start) code_ranges[i].start = s;
    if (e > code_ranges[i].end) code_ranges[i].end = e;
#ifdef DYNAREC
    uintptr_t page = (uintptr_t)start & ~(uintptr_t)0xfff;  // setProtection loses the tail of unaligned ranges
    setProtection(page, (uintptr_t)start + size - page, 7);  // readable, writable, executable: may be translated
#endif
}

int xp_is_guest_code(uintptr_t address) {
    for (int i = 0; i < code_range_count; ++i)
        if (address >= code_ranges[i].start && address < code_ranges[i].end) return 1;
    return 0;
}

// Returns from a host function the way the guest function it stands for would have.
static void leave_host(uint32_t* stack, uint64_t result, int popped_args) {
    if (failed) { R_EIP = (uintptr_t)trap_code; return; }
    R_EAX = (uint32_t)result;
    R_EDX = (uint32_t)(result >> 32);
    R_EIP = stack[0];
    R_ESP = (uintptr_t)(stack + 1 + popped_args);
}

// A trap is box86's bridge sequence: CC 'S' 'C', then the wrapper and its argument. Trap 0 has both
// zero, which is box86's "leave the emulator".
static void run_trap(x86emu_t* e, uintptr_t index) {
    (void)e;  // box86 passes its emulator; there is only the one
    const trap* t = &traps[index];
    uint32_t* stack = (uint32_t*)R_ESP;
    leave_host(stack, t->fn(stack + 1, t->user), t->convention == XP_STDCALL ? t->nargs : 0);
}

void xp_return_real(double value) { fpu_do_push(emu); ST0.d = value; }

void xp_foreign(xp_foreign_fn handler) { foreign = handler; }

// box86 asks this before interpreting an address it has no translation for.
int xp_left_guest_code(void) {
    if (xp_is_guest_code(R_EIP)) return 0;
    uint32_t* stack = (uint32_t*)R_ESP;
    uint64_t result = 0;
    int popped = foreign ? foreign(R_EIP, stack + 1, &result) : -1;
    if (popped < 0) xp_failf("guest jumped to %p, which is not guest code", (void*)R_EIP);
    leave_host(stack, result, popped);
    return 1;
}

void x86Int3(x86emu_t* e) {
    uint32_t index = (R_EIP - 1 - (uintptr_t)trap_code) / TRAP_BYTES;
    if (index == 0) { e->quit = 1; return; }
    if (index >= (uint32_t)trap_count) { xp_fail("breakpoint outside the trap table"); return; }
    run_trap(e, index);
}

uint32_t xp_host(const char* name, xp_host_fn fn, void* user, int nargs, int convention) {
    if (trap_count >= MAX_TRAPS) abort();
    traps[trap_count] = (trap){strdup(name), fn, user, nargs, convention};
    uint32_t bridge[2] = {(uint32_t)(uintptr_t)run_trap, (uint32_t)trap_count};
    memcpy(trap_code + TRAP_BYTES * trap_count + 3, bridge, sizeof bridge);
    return (uint32_t)(uintptr_t)(trap_code + TRAP_BYTES * trap_count++);
}

void xp_init(void) {
    ftrace = stderr;
    my_context = calloc(1, sizeof *my_context);
    pthread_mutex_init(&my_context->mutex_lock, NULL);
    pthread_mutex_init(&my_context->mutex_trace, NULL);
#ifdef DYNAREC
    pthread_mutex_init(&my_context->mutex_dyndump, NULL);
#endif
    my_context->sel_serial = 1;  // makes the interpreter look up segment bases
#ifdef DYNAREC
    init_custommem_helper(my_context);
#endif
    trap_code = malloc(TRAP_BYTES * MAX_TRAPS);
    memset(trap_code, 0, TRAP_BYTES * MAX_TRAPS);
    for (int i = 0; i < MAX_TRAPS; ++i) memcpy(trap_code + TRAP_BYTES * i, "\xCCSC", 3);
    xp_code(trap_code, TRAP_BYTES * MAX_TRAPS);
    trap_count = 1;  // trap 0 returns to the host
    enum { STACK = 1 << 20 };
    uint8_t* stack = malloc(STACK);
    emu = NewX86Emu(my_context, 0, (uintptr_t)stack, STACK, 0);
        *(uint32_t*)(xp_teb + 0x00) = 0xffffffff;                // end of the exception handler chain
    *(uint32_t*)(xp_teb + 0x04) = (uint32_t)(uintptr_t)(stack + STACK);
    *(uint32_t*)(xp_teb + 0x08) = (uint32_t)(uintptr_t)stack;
    *(uint32_t*)(xp_teb + 0x18) = (uint32_t)(uintptr_t)xp_teb;
}

int xp_call(uint32_t address, uint32_t* result, int nargs, ...) {
    // Nested calls arrive from inside a trap, so everything the outer run still needs is kept here.
    if (depth++ == 0) failed = 0;
    uintptr_t saved_esp = R_ESP, saved_eip = R_EIP;
    defered_flags_t df = emu->df;
    uint32_t op1 = emu->op1, op2 = emu->op2, res = emu->res;
    R_ESP -= 4 * nargs;
    uint32_t* p = (uint32_t*)R_ESP;
    va_list va;
    va_start(va, nargs);
    for (int i = 0; i < nargs; ++i) p[i] = va_arg(va, uint32_t);
    va_end(va);
    R_ESP -= 4;
    *(uint32_t*)R_ESP = (uint32_t)(uintptr_t)trap_code;
    R_EIP = address;
    emu->quit = 0;
    DynaRun(emu);
    if (result) *result = R_EAX;
    R_ESP = saved_esp;
    R_EIP = saved_eip;
    emu->df = df; emu->op1 = op1; emu->op2 = op2; emu->res = res;
    emu->quit = failed;  // a failure unwinds every nested run
    --depth;
    return !failed;
}
