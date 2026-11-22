// Executable memory for translated code on Vita. The VM block is read+execute until the domain is
// opened, so every box86 function that writes translated code is wrapped to open it first.
#include <stdint.h>
#include <stddef.h>
#include <pthread.h>
#include <string.h>
#include <psp2/kernel/sysmem.h>

enum { EXEC_BYTES = 8 << 20 };
static SceUID exec_block = -1;
static uint8_t* exec_base;
static size_t exec_used;
static pthread_mutex_t exec_lock = PTHREAD_MUTEX_INITIALIZER;
static __thread int open_depth;

void* xp_exec_alloc(size_t size) {
    pthread_mutex_lock(&exec_lock);
    if (!exec_base) {
        SceUID block = sceKernelAllocMemBlockForVM("x86 translation", EXEC_BYTES);
        if (block >= 0) {
            if (sceKernelGetMemBlockBase(block, (void**)&exec_base) < 0) sceKernelFreeMemBlock(block);
            else exec_block = block;
        }
    }
    void* p = NULL;
    if (exec_base && size <= EXEC_BYTES - exec_used) {
        p = exec_base + exec_used;
        exec_used += size;
    }
    pthread_mutex_unlock(&exec_lock);
    return p;
}

void xp_exec_sync(void* start, void* end) {
    pthread_mutex_lock(&exec_lock);
    SceUID block = exec_base && (uintptr_t)start - (uintptr_t)exec_base < EXEC_BYTES
        ? exec_block : sceKernelFindMemBlockByAddr(start, 0);
    pthread_mutex_unlock(&exec_lock);
    sceKernelSyncVMDomain(block, start, (uint8_t*)end - (uint8_t*)start);
}

static void exec_open(void) { if (open_depth++ == 0) sceKernelOpenVMDomain(); }
static void exec_close(void) { if (--open_depth == 0) sceKernelCloseVMDomain(); }

void* xp_host_code(const void* code, size_t size) {
    enum { CHUNK_BYTES = 1 << 20 }; // VM block sizes must be multiples of 1 MiB.
    static pthread_mutex_t host_code_lock = PTHREAD_MUTEX_INITIALIZER;
    static uint8_t* next;
    static size_t remaining;
    if (!code || !size || size > SIZE_MAX - (CHUNK_BYTES - 1)) return NULL;
    size_t aligned = (size + 15) & ~(size_t)15;
    pthread_mutex_lock(&host_code_lock);
    if (aligned > remaining) {
        size_t chunk = (aligned + CHUNK_BYTES - 1) & ~(size_t)(CHUNK_BYTES - 1);
        SceUID block = sceKernelAllocMemBlockForVM("xpk callbacks", chunk);
        void* base = NULL;
        if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) {
            if (block >= 0) sceKernelFreeMemBlock(block);
            pthread_mutex_unlock(&host_code_lock);
            return NULL;
        }
        next = base;
        remaining = chunk;
    }
    void* result = next;
    exec_open();
    memcpy(result, code, size);
    exec_close();
    xp_exec_sync(result, (uint8_t*)result + size);
    next += aligned;
    remaining -= aligned;
    pthread_mutex_unlock(&host_code_lock);
    return result;
}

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
