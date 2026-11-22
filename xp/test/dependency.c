#include <stdint.h>

extern unsigned long _tls_index;
extern char _tls_start;
static int initial __attribute__((section(".tls$XP"))) = 21;

__declspec(dllexport) int value(void) {
    void** blocks;
    __asm__("movl %%fs:0x2c, %0" : "=r"(blocks));
    char* block = blocks[_tls_index];
    if (!block) return -1;
    int* local = (int*)(block + ((uintptr_t)&initial - (uintptr_t)&_tls_start));
    return (*local)++;
}
