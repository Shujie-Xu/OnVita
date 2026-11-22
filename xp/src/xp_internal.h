#pragma once
#include "xp.h"

extern uint8_t xp_teb[0x1000];  // the guest thread environment block, addressed through FS
void xp_failf(const char* format, ...) __attribute__((format(printf, 1, 2)));
