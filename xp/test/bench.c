// Runs the same workloads natively and inside the x86 interpreter, and reports both times.
#include "xp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define k_run k_native
#include "kernels.c"  // the native build of the same source as kernels_x86.h
#undef k_run
#include "kernels_x86.h"
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
static double now(void) { return sceKernelGetProcessTimeWide() * 1e-6; }
#else
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
#endif

int xp_bench(char* out, size_t size) {
    enum { PIXELS = 960 * 544, FRAMES = 48000, FLOATS = 65536 };
    static const struct { const char* name; int n, passes; } work[] = {
        {"alpha blend 960x544 x4", PIXELS, 4}, {"bilinear texture fill 960x544", PIXELS, 1},
        {"biquad DSP, 4 s stereo 48 kHz", FRAMES, 4}, {"codec synthesis MAC", FLOATS, 8}};
    uint32_t* a = malloc(4 * PIXELS); uint32_t* b = malloc(4 * PIXELS); uint32_t* init = malloc(4 * PIXELS);
    uint8_t* code = malloc(kernels_x86_bin_len);
    if (!a || !b || !init || !code) return 0;
    memcpy(code, kernels_x86_bin, kernels_x86_bin_len);
    xp_code(code, kernels_x86_bin_len);
    uint32_t seed = 12345;
    for (int i = 0; i < PIXELS; ++i) { seed = seed * 1664525 + 1013904223; init[i] = seed; b[i] = seed ^ (seed >> 7); }
    size_t used = 0;
    double native_total = 0, guest_total = 0;
    for (int k = 0; k < 4; ++k) {
        uint32_t results[2] = {0, 0}; double seconds[2];
        for (int guest = 0; guest < 2; ++guest) {
            memcpy(a, init, 4 * PIXELS);
            if (k == 3) for (int i = 0; i < FLOATS; ++i) ((float*)a)[i] = (int)(init[i] >> 20) * (1.0f / 4096) - 0.5f;
            double t = now();
            if (!guest) results[0] = k_native(k, a, b, work[k].n, work[k].passes);
            else if (!xp_call((uint32_t)(uintptr_t)code, &results[1], 5, (uint32_t)k, (uint32_t)(uintptr_t)a,
                              (uint32_t)(uintptr_t)b, (uint32_t)work[k].n, (uint32_t)work[k].passes)) {
                used += snprintf(out + used, size - used, "%s: interpreter failed: %s\n", work[k].name, xp_last_failure());
                return 0;
            }
            seconds[guest] = now() - t;
        }
        native_total += seconds[0]; guest_total += seconds[1];
        used += snprintf(out + used, size - used, "%-32s native %7.1f ms  x86 %8.1f ms  x%.0f  %s\n", work[k].name,
                         seconds[0] * 1e3, seconds[1] * 1e3, seconds[1] / seconds[0],
                         results[0] == results[1] ? "same result" : "RESULT DIFFERS");
        if (used >= size) break;
    }
    snprintf(out + used, size - used, "total native %.1f ms, x86 %.1f ms, x%.0f\n", native_total * 1e3, guest_total * 1e3,
             guest_total / native_total);
    free(a); free(b); free(init); free(code);
    return 1;
}
