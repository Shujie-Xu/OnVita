#pragma once
#include "xp.h"

enum { XP_IMAGE_TLS_SLOTS = 64 };
typedef struct xp_image_tls {
    struct xp_image_tls* next;
    void* values[XP_IMAGE_TLS_SLOTS];
} xp_image_tls;

int xp_register_image_tls(xp_image_tls* tls);
void xp_unregister_image_tls(xp_image_tls* tls);
uint8_t* xp_teb(void);
uint32_t xp_thread_id(void);
int xp_callv(uint32_t address, uint32_t* result, unsigned nargs, const uint32_t* args);
uint32_t xp_return_address(void);
void xp_raise_exception(const uint32_t* args, uint32_t filter);
void xp_unwind(const uint32_t* args);
void xp_invalidate_code(void* start, size_t size);
void xp_flush_code(void* start, size_t size);
void xp_failf(const char* format, ...) __attribute__((format(printf, 1, 2)));
// Guest heap memory (CRT malloc family, Win32 heaps); see xp_memory.c.
void* xp_mem_alloc(size_t size);
void* xp_mem_calloc(size_t count, size_t size);
void* xp_mem_realloc(void* p, size_t size);
void xp_mem_free(void* p);
