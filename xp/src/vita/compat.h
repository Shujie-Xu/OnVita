// What the box86 sources assume from Linux and glibc, mapped onto Vita. Force-included into them.
#pragma once
#ifndef __ASSEMBLER__
#include <malloc.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stddef.h>
#include <stdlib.h>

typedef void (*__sighandler_t)(int);
typedef struct { const char* dli_fname; void* dli_fbase; const char* dli_sname; void* dli_saddr; } Dl_info;
static inline int dladdr(const void* address, Dl_info* info) { (void)address; (void)info; return 0; }

#define __libc_calloc calloc
#define __libc_realloc realloc
#define __libc_free free
#define __libc_malloc malloc
#define posix_memalign(out, align, size) ((*(out) = memalign(align, size)) ? 0 : 12)

// newlib has no signal masks to save.
typedef jmp_buf sigjmp_buf;
#define sigsetjmp(buffer, save) setjmp(buffer)
#define siglongjmp longjmp

// Translated code lives in a VM memory block; see exec.c.
void* xp_exec_alloc(size_t size);
void xp_exec_sync(void* start, void* end);
#define __clear_cache(start, end) xp_exec_sync(start, end)
#endif
