// clang-cl /MT linked to the Microsoft CRT, with a real /GS stack cookie.
#include <stdlib.h>
#include <string.h>

__declspec(noinline) static char* transform(char* dst, const char* src) {
    for (unsigned i = 0; i < 8; ++i) dst[i] = src[i] ^ 1;
    return dst;
}

extern "C" __declspec(dllexport) int xp_mt(const char* input) {
    char stack[8];
    char* heap = static_cast<char*>(malloc(8));
    if (!heap) return 1;
    memcpy(heap, transform(stack, input), 8);
    int result = memcmp(heap, "@CBEDGFI", 8) ? 2 : 0;
    free(heap);
    return result;
}

static int destroyed;
struct scope {
    ~scope() { ++destroyed; }
};

__declspec(noinline) static void throw_value(int value) {
    scope local;
    throw value;
}

extern "C" __declspec(dllexport) int xp_msvc_exception(void) {
    try {
        throw_value(27);
    } catch (int result) {
        return result == 27 && destroyed == 1 ? 0 : 2;
    }
    return 1;
}
