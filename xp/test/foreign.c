#include "xp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static uint32_t integer = 0x12345678, real = 0x12345680, nested = 0x12345690, reentrant = 0x123456b0, short_target, method;
static int calls;
static uint32_t code(const unsigned char* bytes, size_t count) {
    void* p = xp_alloc(count); memcpy(p, bytes, count); xp_code(p, count); return (uint32_t)(uintptr_t)p;
}
static int foreign(uint32_t target, uint32_t* args, uint64_t* result) {
    ++calls;
    if (target == integer || target == short_target) { *result = UINT64_C(0x1234567800000000) | args[0]; return 1; }
    if (target == real) { xp_return_real(1.5); return 0; }
    if (target == reentrant) {
        CHECK(xp_guest_ecx() == 77);
        CHECK(xp_call_ex(method, 42, result, 1, args));
        CHECK(*result == UINT64_C(0x123456780000002a));
        CHECK(xp_guest_ecx() == 77);
        return 1;
    }
    if (target == nested) {
        uint32_t value;
        CHECK(!xp_call(0x123456a0, &value, 0));
        *result = 99;
        return 0;
    }
    return -1;
}
int main(void) {
    xp_init(); xp_foreign(foreign);
#if defined(__arm__)
    const uint32_t host_code[] = {0xe2800001, 0xe12fff1e};
#elif defined(__i386__)
    const unsigned char host_code[] = {0x8b,0x44,0x24,0x04,0x40,0xc3};
#endif
    CHECK(!xp_host_code(NULL, 0));
    CHECK(!xp_host_code(host_code, 0));
    CHECK(!xp_host_code(host_code, SIZE_MAX));
    int (*first)(int) = xp_host_code(host_code, sizeof host_code);
    int (*second)(int) = xp_host_code(host_code, sizeof host_code);
    CHECK(first && second && first(41) == 42 && second(6) == 7);
    CHECK((uintptr_t)first % 16 == 0 && (uintptr_t)second % 16 == 0);
    CHECK((uintptr_t)second - (uintptr_t)first == 16);
    puts("PASS xp_host_code execution, alignment, chunk sharing and invalid sizes");
    uint32_t arg = 7; uint64_t wide;
    CHECK(xp_call_ex(integer, 0, &wide, 1, &arg) && wide == UINT64_C(0x1234567800000007));
    const unsigned char ecx[] = {0x89,0xc8,0xba,0x78,0x56,0x34,0x12,0xc2,0x04,0};
    method = code(ecx, sizeof ecx);
    CHECK(xp_call_ex(method, 42, &wide, 1, &arg) && wide == UINT64_C(0x123456780000002a));
    puts("PASS owner foreign popped-argument ABI, explicit ECX and EDX:EAX result");
    unsigned char nested_ecx[] = {0x6a,7,0xb8,0,0,0,0,0xff,0xd0,0x89,0xc8,0xc3};
    memcpy(nested_ecx + 3, &reentrant, 4);
    CHECK(xp_call_ex(code(nested_ecx, sizeof nested_ecx), 77, &wide, 0, NULL) &&
          wide == UINT64_C(0x123456780000004d));
    CHECK(!xp_call_ex(method, 42, &wide, -1, NULL));
    puts("PASS nested xp_call_ex preserves ECX through numbered return traps");
    unsigned char call[] = {0x6a,7,0xb8,0,0,0,0,0xff,0xd0,0xc3};
    memcpy(call + 3, &integer, 4);
    uint32_t entry = code(call, sizeof call), result;
    CHECK(xp_call(entry, &result, 0) && result == 7);
    unsigned char direct_call[] = {0x6a,7,0xe8,0,0,0,0,0xc3};
    uint32_t direct = code(direct_call, sizeof direct_call), relative = integer - (direct + 7);
    memcpy((void*)(uintptr_t)(direct + 3), &relative, 4);
    CHECK(xp_call(direct, &result, 0) && result == 7);
    unsigned char direct_jump[] = {0xe9,0,0,0,0};
    uint32_t jump_entry = code(direct_jump, sizeof direct_jump);
    relative = integer - (jump_entry + 5);
    memcpy((void*)(uintptr_t)(jump_entry + 1), &relative, 4);
    CHECK(xp_call(jump_entry, &result, 1, arg) && result == 7);
    unsigned char returns[] = {0x68,0,0,0,0,0xc3};
    memcpy(returns + 1, &integer, 4);
    CHECK(xp_call(code(returns, sizeof returns), &result, 1, arg) && result == 7);
    unsigned char return_pop[] = {0x6a,0,0x68,0,0,0,0,0xc2,4,0};
    memcpy(return_pop + 3, &integer, 4);
    CHECK(xp_call(code(return_pop, sizeof return_pop), &result, 1, arg) && result == 7);
    unsigned char vtable[] = {0x6a,7,0xff,0x15,0,0,0,0,0xc3};
    uint32_t slot = (uint32_t)(uintptr_t)&integer;
    memcpy(vtable + 4, &slot, 4);
    CHECK(xp_call(code(vtable, sizeof vtable), &result, 0) && result == 7);
    unsigned char* short_jump = xp_alloc(64);
    short_jump[0] = 0xeb; short_jump[1] = 30;
    xp_code(short_jump, 2); short_target = (uint32_t)(uintptr_t)(short_jump + 32);
    CHECK(xp_call((uint32_t)(uintptr_t)short_jump, &result, 1, arg) && result == 7);
    puts("PASS direct/indirect/vtable CALL, direct/indirect/short JMP, RET and RET imm foreign targets");
    unsigned char jump[] = {0xb8,0,0,0,0,0xff,0xe0};
    memcpy(jump + 1, &real, 4);
    uint32_t tail = code(jump, sizeof jump);
    CHECK(xp_call(tail, &result, 0));
    double floating = 0;
    uint32_t destination = (uint32_t)(uintptr_t)&floating;
    unsigned char store[] = {0xb8,0,0,0,0,0xff,0xd0,0xdd,0x1d,0,0,0,0,0xc3};
    memcpy(store + 1, &tail, 4); memcpy(store + 9, &destination, 4);
    CHECK(xp_call(code(store, sizeof store), &result, 0) && floating == 1.5);
    puts("PASS interpreter/dynarec indirect foreign CALL and JMP with xp_return_real");
    CHECK(!xp_call(nested, &result, 0));
    CHECK(strstr(xp_last_failure(), "not guest code"));
    CHECK(xp_call(entry, &result, 0) && result == 7);
    CHECK(calls >= 5);
    puts("PASS nested failure aborts outermost xp_call and next top-level call recovers");
    return 0;
}
