// Executable memory for translated code on Vita. The VM block is read+execute until the domain is
// opened, so every box86 function that writes translated code is wrapped to open it first.
#include <stdint.h>
#include <stddef.h>
#include <psp2/kernel/sysmem.h>

enum { EXEC_BYTES = 8 << 20 };
static SceUID exec_block = -1;
static uint8_t* exec_base;
static size_t exec_used;
static int open_depth;

void* xp_exec_alloc(size_t size) {
    if (exec_block < 0) {
        exec_block = sceKernelAllocMemBlockForVM("x86 translation", EXEC_BYTES);
        if (exec_block < 0 || sceKernelGetMemBlockBase(exec_block, (void**)&exec_base) < 0) return NULL;
    }
    if (exec_used + size > EXEC_BYTES) return NULL;
    void* p = exec_base + exec_used;
    exec_used += size;
    return p;
}

void xp_exec_sync(void* start, void* end) {
    sceKernelSyncVMDomain(exec_block, start, (uint8_t*)end - (uint8_t*)start);
}

static void exec_open(void) { if (open_depth++ == 0) sceKernelOpenVMDomain(); }
static void exec_close(void) { if (--open_depth == 0) sceKernelCloseVMDomain(); }

void* __real_CreateEmptyBlock(void* block, uintptr_t addr);
void* __real_FillBlock(void* block, uintptr_t addr);
void __real_FreeDynarecMap(uintptr_t addr);
void* __wrap_CreateEmptyBlock(void* block, uintptr_t addr) {
    exec_open(); void* r = __real_CreateEmptyBlock(block, addr); exec_close(); return r;
}
void* __wrap_FillBlock(void* block, uintptr_t addr) {
    exec_open(); void* r = __real_FillBlock(block, addr); exec_close(); return r;
}
void __wrap_FreeDynarecMap(uintptr_t addr) { exec_open(); __real_FreeDynarecMap(addr); exec_close(); }
