// Host-to-guest Kirikiri object/callback crossings. Single-threaded, 32-bit hosts only.
#pragma once
#include "xp.h"

// Whether values of this type are converted at all; the others pass through unchanged.
bool xpk_converts(const char* type);
void* xpk_to_host(const char* type, uint32_t value);
uint32_t xpk_to_guest(const char* type, void* value);
void xpk_variant(void* value, bool into_host);
void xpk_closure(void* value, bool into_host);
void xpk_variant_array(void** values, size_t count, bool into_host);
// Called after an aborted guest call, before the generic failure is thrown.
void xpk_set_rethrow_hook(void (*hook)());
// Check after deleting a stream proxy: its noexcept destructor cannot rethrow.
void xpk_rethrow();
size_t xpk_proxy_count();
