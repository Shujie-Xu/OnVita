#pragma once
// Vita has no dynamic linker; box86 only uses dladdr to name addresses in its logs.
typedef struct { const char* dli_fname; void* dli_fbase; const char* dli_sname; void* dli_saddr; } Dl_info;
static inline int dladdr(const void* address, Dl_info* info) { (void)address; (void)info; return 0; }
