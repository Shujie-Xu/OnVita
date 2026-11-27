// Windows heaps and a page-level virtual memory model. x86 code and data share host addresses.
#include "xp_win32.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#ifdef __vita__
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
#endif
#ifdef __linux__
#undef mprotect
#include <sys/mman.h>
#endif

typedef struct heap heap;
typedef struct block {
    struct block *next, *prev;
    heap* owner;
    uint32_t size;
} block;
struct heap { heap* next; block* blocks; uint32_t limit, used; };
enum { PROCESS_HEAP = 0x80, ZERO_MEMORY = 8, IN_PLACE_ONLY = 16 };
static heap process_heap, *heaps = &process_heap;
static pthread_mutex_t memory_lock = PTHREAD_MUTEX_INITIALIZER;

#ifdef __vita__
// The Vita's newlib heap is one fixed block shared with the engine
// (krkr/include/krkrvita/vita_memory_budget.hpp). A plug-in's large buffers,
// such as an x86 movie decoder's 1920x1088 frames, get memblocks of their own
// while the kernel keeps the engine's 32 MiB reserve, as large engine bitmaps
// do; past that they fall back to the heap.
enum { LARGE_BYTES = 1 << 20, LARGE_PAGE = 4096, LARGE_RESERVE = 32 << 20 };
typedef struct { uint32_t magic; SceUID uid; size_t size; uint32_t unused[5]; } large_block;
_Static_assert(sizeof(large_block) == 32, "large block header");
#define LARGE_MAGIC 0x4c425058u

static void* large_alloc(size_t size) {
    if (size > SIZE_MAX - sizeof(large_block) - LARGE_PAGE) return NULL;
    size_t mapped = (size + sizeof(large_block) + LARGE_PAGE - 1) & ~(size_t)(LARGE_PAGE - 1);
    SceKernelFreeMemorySizeInfo info = {.size = sizeof info};
    if (sceKernelGetFreeMemorySize(&info) < 0 || (size_t)info.size_user < mapped + LARGE_RESERVE) return NULL;
    SceUID uid = sceKernelAllocMemBlock("xp large", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, mapped, NULL);
    void* base = NULL;
    if (uid < 0) return NULL;
    if (sceKernelGetMemBlockBase(uid, &base) < 0) { sceKernelFreeMemBlock(uid); return NULL; }
    large_block* b = base;
    *b = (large_block){.magic = LARGE_MAGIC, .uid = uid, .size = size};
    return b + 1;
}

// A payload sits 32 bytes into its block's first page; the magic and the
// kernel's own base for the UID rule out a heap pointer that happens to match.
static large_block* large_of(void* p) {
    if (((uintptr_t)p & (LARGE_PAGE - 1)) != sizeof(large_block)) return NULL;
    large_block* b = (large_block*)p - 1;
    void* base = NULL;
    if (b->magic != LARGE_MAGIC || sceKernelGetMemBlockBase(b->uid, &base) < 0 || base != b) return NULL;
    return b;
}

void* xp_mem_alloc(size_t size) {
    void* p = size >= LARGE_BYTES ? large_alloc(size) : NULL;
    return p ? p : malloc(size);
}

void xp_mem_free(void* p) {
    large_block* b = large_of(p);
    if (!b) { free(p); return; }
    b->magic = 0;
    sceKernelFreeMemBlock(b->uid);
}

void* xp_mem_realloc(void* p, size_t size) {
    large_block* b = large_of(p);
    if (!b && size < LARGE_BYTES) return realloc(p, size);
    if (!p) return xp_mem_alloc(size);
    if (b && size >= LARGE_BYTES && size <= b->size) return p;
    void* moved = xp_mem_alloc(size);
    if (!moved) return NULL;
    size_t old = b ? b->size : malloc_usable_size(p);
    memcpy(moved, p, old < size ? old : size);
    xp_mem_free(p);
    return moved;
}
#else
void* xp_mem_alloc(size_t size) { return malloc(size); }
void xp_mem_free(void* p) { free(p); }
void* xp_mem_realloc(void* p, size_t size) { return realloc(p, size); }
#endif

void* xp_mem_calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) return NULL;
    void* p = xp_mem_alloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

uint32_t xp_heap_process(void) { return PROCESS_HEAP; }

static heap* find_heap(uint32_t id) {
    if (id == PROCESS_HEAP) return &process_heap;
    for (heap* h = heaps; h != &process_heap; h = h->next) if (GUEST(h) == id) return h;
    return NULL;
}

static void link_block(heap* h, block* b) {
    b->prev = NULL;
    b->next = h->blocks;
    if (b->next) b->next->prev = b;
    h->blocks = b;
}

static void unlink_block(heap* h, block* b) {
    if (b->prev) b->prev->next = b->next;
    else h->blocks = b->next;
    if (b->next) b->next->prev = b->prev;
}

static uint32_t heap_alloc(uint32_t id, uint32_t flags, uint32_t size) {
    pthread_mutex_lock(&memory_lock);
    heap* h = find_heap(id);
    uint32_t error = h ? WIN_NOT_ENOUGH_MEMORY : WIN_INVALID_HANDLE;
    block* b = NULL;
    if (h && size <= UINT32_MAX - sizeof *b && size <= UINT32_MAX - h->used &&
        (!h->limit || size <= h->limit - h->used)) {
        b = xp_mem_alloc(sizeof *b + (size ? size : 1));
        if (b) {
            b->owner = h;
            b->size = size;
            link_block(h, b);
            h->used += size;
        }
    }
    pthread_mutex_unlock(&memory_lock);
    if (!b) return xp_error(error, 0);
    if (flags & ZERO_MEMORY) memset(b + 1, 0, size);
    return GUEST(b + 1);
}

void* xp_alloc(uint32_t size) { return (void*)(uintptr_t)heap_alloc(PROCESS_HEAP, ZERO_MEMORY, size); }

#ifdef __linux__
void* xp_host_code(const void* code, size_t size) {
    static uint8_t* next;
    static size_t remaining;
    if (!code || !size || size > SIZE_MAX - 15) return NULL;
    size_t aligned = (size + 15) & ~(size_t)15;
    pthread_mutex_lock(&memory_lock);
    if (aligned > remaining) {
        size_t chunk = aligned > 65536 ? aligned : 65536;
        void* block = mmap(NULL, chunk, PROT_READ | PROT_WRITE | PROT_EXEC,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (block == MAP_FAILED) { pthread_mutex_unlock(&memory_lock); return NULL; }
        next = block;
        remaining = chunk;
    }
    void* result = next;
    memcpy(result, code, size);
    __builtin___clear_cache((char*)result, (char*)result + size);
    next += aligned;
    remaining -= aligned;
    pthread_mutex_unlock(&memory_lock);
    return result;
}
#endif

static uint32_t heap_free(uint32_t id, void* ptr) {
    pthread_mutex_lock(&memory_lock);
    heap* h = find_heap(id);
    block* b = ptr ? (block*)ptr - 1 : NULL;
    if (!h || !b || b->owner != h) {
        pthread_mutex_unlock(&memory_lock);
        return xp_error(h ? WIN_INVALID_PARAMETER : WIN_INVALID_HANDLE, 0);
    }
    unlink_block(h, b);
    h->used -= b->size;
    pthread_mutex_unlock(&memory_lock);
    xp_mem_free(b);
    return 1;
}

FN(HeapAlloc) { return heap_alloc(A(0), A(1), A(2)); }
FN(HeapFree) { return heap_free(A(0), P(2)); }
FN(GetProcessHeap) { return PROCESS_HEAP; }
FN(HeapSize) {
    block* b = P(2) ? (block*)P(2) - 1 : NULL;
    pthread_mutex_lock(&memory_lock);
    heap* h = find_heap(A(0));
    uint32_t size = h && b && b->owner == h ? b->size : UINT32_MAX;
    pthread_mutex_unlock(&memory_lock);
    return size == UINT32_MAX ? xp_error(WIN_INVALID_PARAMETER, size) : size;
}

FN(HeapReAlloc) {
    block* b = P(2) ? (block*)P(2) - 1 : NULL;
    uint32_t size = A(3), result = 0, error = WIN_INVALID_PARAMETER;
    pthread_mutex_lock(&memory_lock);
    heap* h = find_heap(A(0));
    if (h && b && b->owner == h) {
        uint32_t old = b->size, used = h->used - old;
        error = WIN_NOT_ENOUGH_MEMORY;
        if (size <= UINT32_MAX - sizeof *b && size <= UINT32_MAX - used &&
            (!h->limit || size <= h->limit - used) && (!(A(1) & IN_PLACE_ONLY) || size <= old)) {
            unlink_block(h, b);
            block* grown = (A(1) & IN_PLACE_ONLY) ? b : xp_mem_realloc(b, sizeof *b + (size ? size : 1));
            link_block(h, grown ? grown : b);
            if (grown) {
                grown->size = size;
                h->used = used + size;
                if ((A(1) & ZERO_MEMORY) && size > old) memset((char*)(grown + 1) + old, 0, size - old);
                result = GUEST(grown + 1);
            }
        }
    }
    pthread_mutex_unlock(&memory_lock);
    return result ? result : xp_error(error, 0);
}

FN(HeapCreate) {
    if (A(2) && A(1) > A(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    heap* h = calloc(1, sizeof *h);
    if (!h) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    h->limit = A(2);
    pthread_mutex_lock(&memory_lock);
    h->next = heaps;
    heaps = h;
    pthread_mutex_unlock(&memory_lock);
    return GUEST(h);
}

FN(HeapDestroy) {
    pthread_mutex_lock(&memory_lock);
    heap** list = &heaps;
    while (*list != &process_heap && GUEST(*list) != A(0)) list = &(*list)->next;
    heap* h = *list;
    if (h == &process_heap) { pthread_mutex_unlock(&memory_lock); return xp_error(WIN_INVALID_HANDLE, 0); }
    *list = h->next;
    pthread_mutex_unlock(&memory_lock);
    for (block* b = h->blocks; b;) { block* next = b->next; xp_mem_free(b); b = next; }
    free(h);
    return 1;
}

FN(HeapValidate) {
    int valid = 0;
    pthread_mutex_lock(&memory_lock);
    heap* h = find_heap(A(0));
    if (h) {
        valid = !P(2);
        for (block* b = h->blocks; b && !valid; b = b->next) valid = b + 1 == P(2);
    }
    pthread_mutex_unlock(&memory_lock);
    return valid;
}

FN(GetProcessHeaps) {
    pthread_mutex_lock(&memory_lock);
    uint32_t n = 0;
    for (heap* h = heaps; h; h = h->next) {
        if (P(1) && n < A(0)) ((uint32_t*)P(1))[n] = h == &process_heap ? PROCESS_HEAP : GUEST(h);
        ++n;
    }
    pthread_mutex_unlock(&memory_lock);
    return n;
}

FN(HeapSetInformation) {
    if (A(1) == 1 && !A(0) && !P(2) && !A(3)) return 1; // process termination on corruption
    if (A(1) == 0 && P(2) && A(3) >= 4 && !*(uint32_t*)P(2)) {
        pthread_mutex_lock(&memory_lock);
        int valid = find_heap(A(0)) != NULL;
        pthread_mutex_unlock(&memory_lock);
        if (valid) return 1;
    }
    return xp_error(WIN_NOT_SUPPORTED, 0);
}

typedef struct { uint32_t data, locks; } movable;
static movable* move_handle(uint32_t value) { return (movable*)(uintptr_t)(value & ~1u); }

FN(GlobalAlloc) {
    uint32_t zero = A(0) & 0x40 ? ZERO_MEMORY : 0;
    if (!(A(0) & 2)) return heap_alloc(PROCESS_HEAP, zero, A(1));
    movable* h = calloc(1, sizeof *h);
    if (!h) return xp_error(WIN_NOT_ENOUGH_MEMORY, 0);
    if (A(1) && !(h->data = heap_alloc(PROCESS_HEAP, zero, A(1)))) { free(h); return 0; }
    return GUEST(h) | 1;
}

FN(GlobalFree) {
    if (!A(0)) return 0;
    if (!(A(0) & 1)) return heap_free(PROCESS_HEAP, P(0)) ? 0 : A(0);
    movable* h = move_handle(A(0));
    if (h->data) heap_free(PROCESS_HEAP, (void*)(uintptr_t)h->data);
    free(h);
    return 0;
}

FN(GlobalLock) {
    if (!A(0)) return xp_error(WIN_INVALID_HANDLE, 0);
    if (!(A(0) & 1)) return A(0);
    movable* h = move_handle(A(0));
    if (!h->data) return xp_error(157, 0); // ERROR_DISCARDED
    if (h->locks < 255) ++h->locks;
    return h->data;
}

FN(GlobalUnlock) {
    if (!A(0)) return xp_error(WIN_INVALID_HANDLE, 0);
    if (!(A(0) & 1)) return xp_error(158, 0); // ERROR_NOT_LOCKED
    movable* h = move_handle(A(0));
    if (!h->locks) return xp_error(158, 0);
    return --h->locks ? 1 : xp_error(0, 0);
}

FN(GlobalSize) {
    if (!A(0)) return xp_error(WIN_INVALID_HANDLE, 0);
    uint32_t data = (A(0) & 1) ? move_handle(A(0))->data : A(0);
    if (!data) return 0;
    uint32_t a[] = {PROCESS_HEAP, 0, data};
    uint32_t size = HeapSize(a, NULL);
    return size == UINT32_MAX ? 0 : size;
}

FN(GlobalFlags) {
    if (!A(0)) return xp_error(WIN_INVALID_HANDLE, 0x8000);
    if (!(A(0) & 1)) return 0;
    movable* h = move_handle(A(0));
    return h->locks | (h->data ? 0 : 0x4000);
}

FN(GlobalReAlloc) {
    if (!A(0) || A(2) & 0x80) return xp_error(WIN_INVALID_PARAMETER, 0);
    movable* h = (A(0) & 1) ? move_handle(A(0)) : NULL;
    uint32_t data = h ? h->data : A(0), zero = A(2) & 0x40 ? ZERO_MEMORY : 0;
    if (h && !A(1) && (A(2) & 2)) {
        if (h->locks) return xp_error(WIN_INVALID_PARAMETER, 0);
        if (data) heap_free(PROCESS_HEAP, (void*)(uintptr_t)data);
        h->data = 0;
        return A(0);
    }
    if (data) {
        uint32_t flags = zero | ((!h && !(A(2) & 2)) || (h && h->locks) ? IN_PLACE_ONLY : 0);
        uint32_t a[] = {PROCESS_HEAP, flags, data, A(1)};
        data = HeapReAlloc(a, NULL);
    } else data = heap_alloc(PROCESS_HEAP, zero, A(1));
    if (!data || !h) return data;
    h->data = data;
    return A(0);
}

enum { PAGE = XP_PAGE_SIZE, GRANULARITY = 65536, COMMIT = 0x1000, RESERVE = 0x2000,
       DECOMMIT = 0x4000, RELEASE = 0x8000, FREE = 0x10000, PRIVATE = 0x20000, IMAGE = 0x1000000 };
typedef struct region {
    struct region* next;
    uint32_t base, pages, initial, type;
    uint8_t protect[];
} region;
static region* regions;

int xp_record_image(const xp_module* m, const uint8_t* protection, uint32_t pages) {
    region* r = malloc(sizeof *r + pages);
    if (!r) return 0;
    r->base = GUEST(m->base); r->pages = pages; r->initial = 0x80; r->type = IMAGE;
    memcpy(r->protect, protection, pages);
    pthread_mutex_lock(&memory_lock);
    r->next = regions;
    regions = r;
    pthread_mutex_unlock(&memory_lock);
    return 1;
}

void xp_forget_image(const xp_module* m) {
    pthread_mutex_lock(&memory_lock);
    region** link = &regions;
    while (*link && ((*link)->base != GUEST(m->base) || (*link)->type != IMAGE)) link = &(*link)->next;
    region* old = *link;
    if (old) *link = old->next;
    pthread_mutex_unlock(&memory_lock);
    free(old);
}

static region* find_region(uint32_t addr) {
    for (region* r = regions; r; r = r->next)
        if (addr - r->base < r->pages * PAGE) return r;
    return NULL;
}

static void* reserve_pages(uint32_t addr, uint32_t size) {
#ifdef __linux__
    if (addr) {
        void* want = (void*)(uintptr_t)addr;
        void* p = mmap(want, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == want) return p;
        if (p != MAP_FAILED) munmap(p, size);
        return NULL;
    }
    if (size > UINT32_MAX - GRANULARITY) return NULL;
    void* p = mmap(NULL, size + GRANULARITY, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return NULL;
    uint32_t head = (-GUEST(p)) & (GRANULARITY - 1);
    char* base = (char*)p + head;
    if (head) munmap(p, head);
    munmap(base + size, GRANULARITY - head);
    return base;
#else
    void* p = NULL;
    if (addr || posix_memalign(&p, GRANULARITY, size)) return NULL;
    return p;
#endif
}

static void release_pages(void* addr, uint32_t size) {
#ifdef __linux__
    munmap(addr, size);
#else
    (void)size;
    free(addr);
#endif
}

static int commit_pages(region* r, uint32_t first, uint32_t count, uint32_t prot) {
    char* addr = (char*)(uintptr_t)(r->base + first * PAGE);
#ifdef __linux__
    if (mprotect(addr, count * PAGE, PROT_READ | PROT_WRITE)) return 0;
#endif
    for (uint32_t i = 0; i < count; ++i) {
        if (!r->protect[first + i]) memset(addr + i * PAGE, 0, PAGE);
        r->protect[first + i] = prot;
    }
    if (prot & 0xf0) xp_code(addr, count * PAGE);
    return 1;
}

static uint32_t page_span(uint32_t offset, uint32_t size) {
    uint64_t span = (uint64_t)offset + size + PAGE - 1;
    return size && span <= UINT32_MAX ? (uint32_t)span / PAGE : 0;
}

static int valid_protection(uint32_t p) { return p && p <= 0x80 && !(p & (p - 1)); }

FN(VirtualAlloc) {
    uint32_t addr = A(0), flags = A(2), prot = A(3), result = 0, error = WIN_INVALID_ADDRESS;
    if (!valid_protection(prot) || !(flags & (COMMIT | RESERVE)) || flags & ~(COMMIT | RESERVE | 0x100000))
        return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&memory_lock);
    region* r = addr ? find_region(addr) : NULL;
    if ((flags & RESERVE) || (!addr && (flags & COMMIT))) {
        uint32_t base = addr & ~(GRANULARITY - 1);
        uint32_t pages = page_span(addr - base, A(1));
        if (!pages) error = WIN_INVALID_PARAMETER;
        if (pages && !r && (uint64_t)base + pages * (uint64_t)PAGE <= UINT32_MAX) {
            r = calloc(1, sizeof *r + pages);
            error = WIN_NOT_ENOUGH_MEMORY;
            if (r) {
                r->base = GUEST(reserve_pages(base, pages * PAGE));
                r->pages = pages;
                r->initial = prot;
                r->type = PRIVATE;
                if (r->base && (!(flags & COMMIT) || commit_pages(r, 0, pages, prot))) {
                    r->next = regions;
                    regions = r;
                    result = r->base;
                } else {
                    if (r->base) release_pages((void*)(uintptr_t)r->base, pages * PAGE);
                    free(r);
                    if (base) error = WIN_INVALID_ADDRESS;
                }
            }
        }
    } else if (r && r->type == PRIVATE) {
        uint32_t first = (addr - r->base) / PAGE, count = page_span(addr & (PAGE - 1), A(1));
        if (count && count <= r->pages - first && commit_pages(r, first, count, prot))
            result = r->base + first * PAGE;
    }
    pthread_mutex_unlock(&memory_lock);
    return result ? result : xp_error(error, 0);
}

FN(VirtualFree) {
    uint32_t addr = A(0), size = A(1), flags = A(2);
    if (flags != RELEASE && flags != DECOMMIT) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&memory_lock);
    region** list = &regions;
    while (*list && addr - (*list)->base >= (*list)->pages * PAGE) list = &(*list)->next;
    region* r = *list;
    int ok = 0;
    if (r && r->type == PRIVATE && flags == RELEASE && addr == r->base && !size) {
        xp_invalidate_code(P(0), r->pages * PAGE);
        release_pages(P(0), r->pages * PAGE);
        *list = r->next;
        free(r);
        ok = 1;
    } else if (r && r->type == PRIVATE && flags == DECOMMIT) {
        uint32_t first = (addr - r->base) / PAGE;
        uint32_t count = !size && !first ? r->pages : page_span(addr & (PAGE - 1), size);
        if (count && count <= r->pages - first) {
            void* start = (void*)(uintptr_t)(r->base + first * PAGE);
            xp_invalidate_code(start, count * PAGE);
#ifdef __linux__
            if (!mprotect(start, count * PAGE, PROT_NONE)) {
                madvise(start, count * PAGE, MADV_DONTNEED);
#endif
                memset(r->protect + first, 0, count);
                ok = 1;
#ifdef __linux__
            }
#endif
        }
    }
    pthread_mutex_unlock(&memory_lock);
    return ok ? 1 : xp_error(WIN_INVALID_ADDRESS, 0);
}

FN(VirtualProtect) {
    if (!P(3) || !valid_protection(A(2))) return xp_error(WIN_INVALID_PARAMETER, 0);
    pthread_mutex_lock(&memory_lock);
    region* r = find_region(A(0));
    int ok = 0;
    if (r) {
        uint32_t first = (A(0) - r->base) / PAGE, count = page_span(A(0) & (PAGE - 1), A(1));
        if (count && count <= r->pages - first && !memchr(r->protect + first, 0, count)) {
            *(uint32_t*)P(3) = r->protect[first];
            memset(r->protect + first, A(2), count);
            void* start = (void*)(uintptr_t)(r->base + first * PAGE);
            if (A(2) & 0xf0) xp_code(start, count * PAGE);
            else xp_invalidate_code(start, count * PAGE);
            ok = 1;
        }
    }
    pthread_mutex_unlock(&memory_lock);
    return ok ? 1 : xp_error(WIN_INVALID_ADDRESS, 0);
}

FN(VirtualQuery) {
    if (!P(1) || A(2) < 28) return xp_error(WIN_INVALID_PARAMETER, 0);
    uint32_t addr = A(0) & ~(PAGE - 1), info[7] = {addr, 0, 0, 0, FREE, 0, 0};
    pthread_mutex_lock(&memory_lock);
    region* r = find_region(addr);
    if (r) {
        uint32_t first = (addr - r->base) / PAGE, end = first + 1, prot = r->protect[first];
        while (end < r->pages && r->protect[end] == prot) ++end;
        info[1] = r->base; info[2] = r->initial; info[3] = (end - first) * PAGE;
        info[4] = prot ? COMMIT : RESERVE; info[5] = prot; info[6] = r->type;
    } else {
        uint64_t bound = UINT64_C(1) << 32;
        for (r = regions; r; r = r->next) if (r->base > addr && r->base < bound) bound = r->base;
        info[3] = bound - addr > UINT32_MAX ? UINT32_MAX : (uint32_t)(bound - addr);
    }
    pthread_mutex_unlock(&memory_lock);
    memcpy(P(1), info, sizeof info);
    return sizeof info;
}

FN(FlushInstructionCache) {
    if (A(0) != UINT32_MAX || !P(1) || !A(2)) return xp_error(WIN_INVALID_PARAMETER, 0);
    xp_flush_code(P(1), A(2));
    return 1;
}

xp_win_api xp_memory_api[] = {
    API(GetProcessHeap, 0), API(GetProcessHeaps, 2), API(HeapAlloc, 3), API(HeapFree, 3), API(HeapSize, 3),
    API(HeapReAlloc, 4), API(HeapCreate, 3), API(HeapDestroy, 1), API(HeapValidate, 3), API(HeapSetInformation, 4),
    API(GlobalAlloc, 2), API(GlobalReAlloc, 3), API(GlobalFree, 1), API(GlobalLock, 1), API(GlobalUnlock, 1),
    API(GlobalSize, 1), API(GlobalFlags, 1), ALIAS(LocalAlloc, GlobalAlloc, 2), ALIAS(LocalReAlloc, GlobalReAlloc, 3),
    ALIAS(LocalFree, GlobalFree, 1), ALIAS(LocalLock, GlobalLock, 1), ALIAS(LocalUnlock, GlobalUnlock, 1),
    ALIAS(LocalSize, GlobalSize, 1), ALIAS(LocalFlags, GlobalFlags, 1),
    API(VirtualAlloc, 4), API(VirtualFree, 3), API(VirtualProtect, 4), API(VirtualQuery, 3), API(FlushInstructionCache, 3),
    END
};
