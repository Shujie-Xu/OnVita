#pragma once
#define SYS_gettid 0
static inline long syscall(long number, ...) { (void)number; return 1; }
