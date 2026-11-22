#pragma once
#include "xp.h"

uint8_t* xp_teb(void);
uint32_t xp_thread_id(void);
int xp_callv(uint32_t address, uint32_t* result, unsigned nargs, const uint32_t* args);
uint32_t xp_return_address(void);
void xp_raise_exception(const uint32_t* args, uint32_t filter);
void xp_unwind(const uint32_t* args);
void xp_return_double(double value);
void xp_invalidate_code(void* start, size_t size);
void xp_failf(const char* format, ...) __attribute__((format(printf, 1, 2)));
