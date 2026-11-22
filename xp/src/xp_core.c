// Emulator set-up, traps into host functions, and calls into guest code.
#include "xp_internal.h"
#include "xp_win32.h"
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
#include "emu/x86run_private.h"

extern FILE* ftrace;
typedef struct {
    uint32_t teb[0x1000 / 4];
    xp_image_tls image_tls;
    int tls_registered;
    x86emu_t* emu;
    void* stack;
    uint32_t id;
    unsigned depth, return_to;
    int* trap_resumed;
    int failed;
    char failure[256];
} guest_thread;

typedef struct { xp_host_fn fn; void* user; uint8_t nargs, convention; } trap;
enum { TRAP_BYTES = 16, MAX_DEPTH = 64, MAX_TRAPS = 8192 };
static uint8_t* trap_code;
static trap traps[MAX_TRAPS];
static unsigned trap_count;
static pthread_mutex_t trap_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_key_t thread_key;
static pthread_once_t init_once = PTHREAD_ONCE_INIT;
static uint32_t next_id, peb[32];
static xp_foreign_fn foreign;

static guest_thread* current_thread(void) {
    guest_thread* t = pthread_getspecific(thread_key);
    if (t) return t;
    enum { STACK_SIZE = 1 << 20 };
    t = calloc(1, sizeof *t);
    if (!t) abort();
    t->stack = malloc(STACK_SIZE);
    if (!t->stack || pthread_setspecific(thread_key, t)) abort();
    t->id = __atomic_add_fetch(&next_id, 1, __ATOMIC_RELAXED);
    t->emu = NewX86Emu(my_context, 0, (uintptr_t)t->stack, STACK_SIZE, 0);
    t->teb[0x00 / 4] = UINT32_MAX; // end of the SEH chain
    t->teb[0x04 / 4] = (uintptr_t)t->stack + STACK_SIZE;
    t->teb[0x08 / 4] = (uintptr_t)t->stack;
    t->teb[0x18 / 4] = (uintptr_t)t->teb;
    t->teb[0x20 / 4] = 1; // guest process ID
    t->teb[0x24 / 4] = t->id;
    t->teb[0x2c / 4] = (uintptr_t)t->image_tls.values;
    t->teb[0x30 / 4] = (uintptr_t)peb;
    return t;
}

static void free_thread(void* arg) {
    guest_thread* t = arg;
    pthread_setspecific(thread_key, t);
    xp_user_thread_exit(t->id);
    FreeX86Emu(&t->emu);
    if (t->tls_registered) xp_unregister_image_tls(&t->image_tls);
    pthread_setspecific(thread_key, NULL);
    free(t->stack);
    free(t);
}

uint8_t* xp_teb(void) { return (uint8_t*)current_thread()->teb; }
uint32_t xp_thread_id(void) { return current_thread()->id; }

void xp_failf(const char* format, ...) {
    guest_thread* t = current_thread();
    if (t->failed) return;
    va_list va;
    va_start(va, format);
    vsnprintf(t->failure, sizeof t->failure, format, va);
    va_end(va);
    t->failed = 1;
    t->emu->quit = 1;
}
void xp_fail(const char* reason) { xp_failf("%s", reason); }
const char* xp_last_failure(void) { return current_thread()->failure; }

// Sorted, nonoverlapping guest address ranges. Unloading removes the range so a
// native allocation that reuses the same address still goes through xp_foreign.
typedef struct { uintptr_t start, end; } code_range;
static code_range* code_ranges;
static size_t range_count, range_capacity;
static pthread_mutex_t code_lock = PTHREAD_MUTEX_INITIALIZER;

static size_t code_range_after(uintptr_t address) {
    size_t lo = 0, hi = range_count;
    while (lo < hi) {
        size_t i = lo + (hi - lo) / 2;
        if (code_ranges[i].end <= address) lo = i + 1;
        else hi = i;
    }
    return lo;
}

static void replace_ranges(size_t first, size_t last, const code_range* ranges, size_t count) {
    size_t needed = range_count - (last - first) + count;
    if (needed > range_capacity) {
        size_t capacity = range_capacity ? range_capacity * 2 : 16;
        code_range* resized = realloc(code_ranges, capacity * sizeof *code_ranges);
        if (!resized) abort();
        range_capacity = capacity;
        code_ranges = resized;
    }
    memmove(code_ranges + first + count, code_ranges + last, (range_count - last) * sizeof *code_ranges);
    memcpy(code_ranges + first, ranges, count * sizeof *code_ranges);
    range_count = needed;
}

int xp_is_guest_code(uintptr_t address) {
    pthread_mutex_lock(&code_lock);
    size_t i = code_range_after(address);
    int found = i < range_count && code_ranges[i].start <= address;
    pthread_mutex_unlock(&code_lock);
    return found;
}

void xp_code(void* start, size_t size) {
    uintptr_t address = (uintptr_t)start;
    if (!size || size > UINTPTR_MAX - address) return;
#ifdef DYNAREC
    uintptr_t page = address & ~(uintptr_t)0xfff; // setProtection loses the tail of unaligned ranges
    setProtection(page, address + size - page, 7); // guest pages stay writable on Vita
#endif
    pthread_mutex_lock(&code_lock);
    code_range merged = {address, address + size};
    size_t first = code_range_after(address);
    if (first && code_ranges[first - 1].end == address) --first;
    size_t last = first;
    while (last < range_count && code_ranges[last].start <= merged.end) {
        if (code_ranges[last].start < merged.start) merged.start = code_ranges[last].start;
        if (code_ranges[last].end > merged.end) merged.end = code_ranges[last].end;
        ++last;
    }
    replace_ranges(first, last, &merged, 1);
    pthread_mutex_unlock(&code_lock);
}

void xp_flush_code(void* start, size_t size) {
#ifdef DYNAREC
    // Mark old blocks for revalidation. Another guest thread may still be executing one.
    cleanDBFromAddressRange((uintptr_t)start, size, 0);
#else
    (void)start; (void)size;
#endif
}

void xp_invalidate_code(void* start, size_t size) {
    uintptr_t address = (uintptr_t)start, end = address + size;
    if (!size || end < address) return;
    pthread_mutex_lock(&code_lock);
    size_t first = code_range_after(address), last = code_range_after(end - 1);
    if (last < range_count && code_ranges[last].start < end) ++last;
    if (first < last) {
        code_range remaining[2];
        size_t count = 0;
        if (code_ranges[first].start < address)
            remaining[count++] = (code_range){code_ranges[first].start, address};
        if (code_ranges[last - 1].end > end)
            remaining[count++] = (code_range){end, code_ranges[last - 1].end};
        replace_ranges(first, last, remaining, count);
    }
    pthread_mutex_unlock(&code_lock);
    xp_flush_code(start, size);
#ifdef DYNAREC
    freeProtection(address, size);
#endif
}

uint32_t xp_return_address(void) {
    guest_thread* t = current_thread();
    x86emu_t* emu = t->emu;
    return t->depth ? *(uint32_t*)R_ESP : 0;
}

void xp_return_real(double value) {
    x86emu_t* emu = current_thread()->emu;
    fpu_do_push(emu);
    ST0.d = value;
}

static void leave_host(x86emu_t* emu, guest_thread* thread, uint32_t* stack,
                       uint32_t return_address, uint64_t result, unsigned popped, int resumed) {
    if (thread->failed || thread->return_to) { R_EIP = (uintptr_t)trap_code; return; }
    if (resumed) return;
    R_EAX = (uint32_t)result;
    R_EDX = (uint32_t)(result >> 32);
    R_ESP = (uintptr_t)(stack + 1 + popped);
    R_EIP = return_address;
}

// Each nested call has its own return address so guest exception unwinding
// can return through an outer call without resuming a discarded guest frame.
static void run_trap(x86emu_t* emu, uintptr_t index) {
    guest_thread* thread = current_thread();
    if (index <= MAX_DEPTH) {
        thread->return_to = index;
        emu->quit = 1;
        return;
    }
    const trap* t = &traps[index];
    uint32_t* stack = (uint32_t*)R_ESP;
    uint32_t return_address = stack[0];
    int resumed = 0, *outer = thread->trap_resumed;
    thread->trap_resumed = &resumed;
    uint64_t result = t->fn(stack + 1, t->user);
    thread->trap_resumed = outer;
    leave_host(emu, thread, stack, return_address, result, t->convention == XP_STDCALL ? t->nargs : 0, resumed);
}

void xp_foreign(xp_foreign_fn handler) { __atomic_store_n(&foreign, handler, __ATOMIC_RELEASE); }
uint32_t xp_guest_ecx(void) { x86emu_t* emu = current_thread()->emu; return R_ECX; }
unsigned xp_call_depth(void) { return current_thread()->depth; }

// box86 asks this before using the interpreter at an untranslated address.
int xp_left_guest_code(void) {
    guest_thread* thread = current_thread();
    x86emu_t* emu = thread->emu;
    uint32_t target = R_EIP;
    if (xp_is_guest_code(target)) return 0;
    xp_foreign_fn handler = __atomic_load_n(&foreign, __ATOMIC_ACQUIRE);
    uint32_t* stack = (uint32_t*)R_ESP;
    uint32_t return_address = 0;
    uint64_t result = 0;
    int resumed = 0, popped = -1;
    if (handler) {
        return_address = stack[0];
        int* outer = thread->trap_resumed;
        thread->trap_resumed = &resumed;
        popped = handler(target, stack + 1, &result);
        thread->trap_resumed = outer;
    }
    if (popped < 0) {
        xp_failf("guest jumped to %p, which is not guest code", (void*)(uintptr_t)target);
        R_EIP = (uintptr_t)trap_code;
        return 1;
    }
    leave_host(emu, thread, stack, return_address, result, popped, resumed);
    return 1;
}

void x86Int3(x86emu_t* emu) {
    uintptr_t offset = R_EIP - 1 - (uintptr_t)trap_code;
    if (offset % TRAP_BYTES || offset / TRAP_BYTES >= __atomic_load_n(&trap_count, __ATOMIC_ACQUIRE)) {
        xp_fail("breakpoint outside the trap table");
        return;
    }
    if (!offset) { emu->quit = 1; return; }
    run_trap(emu, offset / TRAP_BYTES);
}

uint32_t xp_host(const char* name, xp_host_fn fn, void* user, int nargs, int convention) {
    (void)name;
    pthread_mutex_lock(&trap_lock);
    unsigned index = trap_count;
    if (index >= MAX_TRAPS) abort();
    traps[index] = (trap){fn, user, nargs, convention};
    uint8_t* code = trap_code + TRAP_BYTES * index;
    uint32_t bridge[2] = {(uintptr_t)run_trap, index};
    memcpy(code + 3, bridge, sizeof bridge);
    __atomic_store_n(&trap_count, index + 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&trap_lock);
    return (uintptr_t)code;
}

static void init_runtime(void) {
    if (pthread_key_create(&thread_key, free_thread)) abort();
    ftrace = stderr;
    peb[0x18 / 4] = 0x80; // GetProcessHeap()
    my_context = calloc(1, sizeof *my_context);
    pthread_mutex_init(&my_context->mutex_lock, NULL);
    pthread_mutex_init(&my_context->mutex_trace, NULL);
#ifdef DYNAREC
    pthread_mutex_init(&my_context->mutex_dyndump, NULL);
#endif
    my_context->sel_serial = 1;
#ifdef DYNAREC
    init_custommem_helper(my_context);
#endif
    if (posix_memalign((void**)&trap_code, 4096, TRAP_BYTES * MAX_TRAPS)) abort();
    memset(trap_code, 0, TRAP_BYTES * MAX_TRAPS);
    for (unsigned i = 0; i < MAX_TRAPS; ++i) {
        uint8_t* code = trap_code + TRAP_BYTES * i;
        memcpy(code, "\xCCSC", 3);
        if (i && i <= MAX_DEPTH) {
            uint32_t bridge[] = {(uintptr_t)run_trap, i};
            memcpy(code + 3, bridge, sizeof bridge);
        }
    }
    xp_code(trap_code, TRAP_BYTES * MAX_TRAPS);
    trap_count = MAX_DEPTH + 1;
}

void xp_init(void) {
    pthread_once(&init_once, init_runtime);
    current_thread();
}

static int call_guest(uint32_t address, const uint32_t* ecx, uint32_t* result,
                     uint64_t* wide_result, unsigned nargs, const uint32_t* args) {
    guest_thread* t = current_thread();
    x86emu_t* emu = t->emu;
    if (!t->depth) {
        t->failed = 0;
        t->failure[0] = 0;
    }
    if (t->return_to || t->failed) return 0;
    if (!t->tls_registered) {
        if (!xp_register_image_tls(&t->image_tls)) {
            xp_fail("cannot allocate PE thread-local storage");
            return 0;
        }
        t->tls_registered = 1;
    }
    if (t->depth == MAX_DEPTH || R_ESP < t->teb[2] || R_ESP > t->teb[1] ||
        (nargs + UINT64_C(1)) * 4 > R_ESP - t->teb[2]) {
        xp_fail("guest stack exhausted");
        return 0;
    }
    ++t->depth;
    uintptr_t saved_esp = R_ESP, saved_eip = R_EIP;
    uint32_t saved_ecx = R_ECX;
    defered_flags_t df = emu->df;
    uint32_t op1 = emu->op1, op2 = emu->op2, res = emu->res, flags = emu->eflags.x32;
    R_ESP -= 4 * (nargs + 1);
    uint32_t* stack = (uint32_t*)R_ESP;
    stack[0] = (uintptr_t)(trap_code + t->depth * TRAP_BYTES);
    if (nargs) memcpy(stack + 1, args, 4 * nargs);
    R_EIP = address;
    if (ecx) R_ECX = *ecx;
    emu->quit = 0;
    DynaRun(emu);
    unsigned return_to = t->return_to, depth = t->depth--;
    if (return_to && return_to < depth && !t->failed) return 0;
    t->return_to = 0;
    if (!t->failed && return_to != depth) xp_fail("guest did not return to the call boundary");
    if (result) *result = R_EAX;
    if (wide_result) *wide_result = (uint64_t)R_EDX << 32 | R_EAX;
    R_ESP = saved_esp;
    R_EIP = saved_eip;
    if (ecx) R_ECX = saved_ecx;
    emu->df = df; emu->op1 = op1; emu->op2 = op2; emu->res = res; emu->eflags.x32 = flags;
    emu->quit = t->failed;
    return !t->failed;
}

int xp_callv(uint32_t address, uint32_t* result, unsigned nargs, const uint32_t* args) {
    return call_guest(address, NULL, result, NULL, nargs, args);
}

int xp_call_ex(uint32_t address, uint32_t ecx, uint64_t* result, int nargs, const uint32_t* args) {
    if (nargs < 0) return 0;
    return call_guest(address, &ecx, NULL, result, nargs, args);
}

int xp_call(uint32_t address, uint32_t* result, int nargs, ...) {
    if (nargs < 0 || nargs > 256) return 0;
    uint32_t args[256];
    va_list va;
    va_start(va, nargs);
    for (int i = 0; i < nargs; ++i) args[i] = va_arg(va, uint32_t);
    va_end(va);
    return xp_callv(address, result, nargs, args);
}

// i386 Win32 CONTEXT integer/control offsets follow the 112-byte FLOATING_SAVE_AREA.
typedef struct {
    uint32_t flags, debug[6], float_save[28];
    uint32_t gs, fs, es, ds, edi, esi, ebx, edx, ecx, eax, ebp, eip, cs, eflags, esp, ss;
    uint8_t extended[512];
} exception_context;
typedef struct {
    uint32_t code, flags, prior, address, count, info[15];
} exception_record;
_Static_assert(sizeof(exception_context) == 716, "i386 CONTEXT layout");
_Static_assert(sizeof(exception_record) == 80, "i386 EXCEPTION_RECORD layout");

static exception_context capture_context(x86emu_t* emu) {
    if (emu->df) UpdateFlags(emu);
    return (exception_context){
        .flags = 0x10007, .gs = emu->segs[_GS], .fs = emu->segs[_FS],
        .es = emu->segs[_ES], .ds = emu->segs[_DS], .edi = R_EDI, .esi = R_ESI,
        .ebx = R_EBX, .edx = R_EDX, .ecx = R_ECX, .eax = R_EAX, .ebp = R_EBP,
        .eip = xp_return_address(), .cs = emu->segs[_CS], .eflags = emu->eflags.x32,
        .esp = R_ESP + 20, .ss = emu->segs[_SS]
    };
}

static const uint32_t* exception_frame(const guest_thread* t, uint32_t frame) {
    if (frame % 4 || frame < t->teb[2] || frame > t->teb[1] - 8) {
        xp_fail("invalid guest SEH chain");
        return NULL;
    }
    return (const uint32_t*)(uintptr_t)frame;
}

void xp_raise_exception(const uint32_t* args, uint32_t filter) {
    guest_thread* t = current_thread();
    x86emu_t* emu = t->emu;
    exception_context context = capture_context(emu);
    exception_record record = {.code = args[0], .flags = args[1] & 1, .address = context.eip,
                               .count = args[3] ? (args[2] > 15 ? 15 : args[2]) : 0};
    if (record.count) memcpy(record.info, (void*)(uintptr_t)args[3], record.count * 4);
    uint32_t nested_frame = 0;
    uint32_t dispatch[] = {(uintptr_t)&record, 0, (uintptr_t)&context, (uintptr_t)&nested_frame};
    int resume = 0;
    for (uint32_t frame = t->teb[0]; frame != UINT32_MAX;) {
        const uint32_t* node = exception_frame(t, frame);
        if (!node) return;
        uint32_t next = node[0], handler = node[1], result;
        dispatch[1] = frame;
        if (!xp_callv(handler, &result, 4, dispatch)) return;
        if (result == 0) { resume = 1; break; } // ExceptionContinueExecution
        if (result != 1 || (next != UINT32_MAX && next <= frame)) {
            xp_fail("unsupported guest SEH disposition or invalid frame link");
            return;
        }
        frame = next;
    }
    if (!resume && filter) {
        uint32_t pointers[] = {(uintptr_t)&record, (uintptr_t)&context}, arg = (uintptr_t)pointers, result;
        if (!xp_callv(filter, &result, 1, &arg)) return;
        resume = result == UINT32_MAX;
    }
    if (!resume || (record.flags & 1)) {
        xp_failf("unhandled guest exception 0x%08x at 0x%08x", record.code, record.address);
        return;
    }
    R_EAX = context.eax; R_EBX = context.ebx; R_ECX = context.ecx; R_EDX = context.edx;
    R_EBP = context.ebp; R_ESI = context.esi; R_EDI = context.edi;
    R_ESP = context.esp; R_EIP = context.eip;
    emu->eflags.x32 = context.eflags;
    *t->trap_resumed = 1;
}

void xp_unwind(const uint32_t* args) {
    guest_thread* t = current_thread();
    uint32_t target = args[0];
    exception_context context = capture_context(t->emu);
    context.eax = args[3];
    exception_record local = {.code = 0xc0000027, .address = context.eip};
    exception_record* record = args[2] ? (exception_record*)(uintptr_t)args[2] : &local;
    record->flags |= target ? 2 : 6; // EXCEPTION_UNWINDING, optionally EXCEPTION_EXIT_UNWIND

    while (t->teb[0] != target && t->teb[0] != UINT32_MAX) {
        uint32_t frame = t->teb[0];
        const uint32_t* node = exception_frame(t, frame);
        if (!node) return;
        if (target && frame > target) break;
        uint32_t next = node[0], collided = 0, result;
        uint32_t dispatch[] = {(uintptr_t)record, frame, (uintptr_t)&context, (uintptr_t)&collided};
        if (!xp_callv(node[1], &result, 4, dispatch)) return;
        if (result == 3) { // ExceptionCollidedUnwind
            node = exception_frame(t, collided);
            if (!node) return;
            next = node[0];
        }
        if ((result != 1 && result != 3) || (next != UINT32_MAX && next <= frame)) {
            xp_fail("invalid guest RtlUnwind disposition or frame link");
            return;
        }
        t->teb[0] = next;
    }
    if (target && t->teb[0] != target) xp_fail("invalid guest RtlUnwind target");
}
