#pragma once
#include <stddef.h>
#include <malloc.h>
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void*)-1)
// Only anonymous data mappings are asked for; translated code comes from xp_exec_alloc instead.
static inline void* mmap(void* address, size_t length, int protection, int flags, int file, long offset) {
    (void)address; (void)protection; (void)flags; (void)file; (void)offset;
    void* p = memalign(4096, length);
    return p ? p : MAP_FAILED;
}
static inline int munmap(void* address, size_t length) { (void)length; free(address); return 0; }
int mprotect(void* address, size_t length, int protection);
