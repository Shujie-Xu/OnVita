// Runs the same workloads natively and as two x86 guest builds, x87 and SSE2, and reports the times.
// The native build is different machine code (other float rounding), so each guest build is checked against a real
// x86 CPU running it; the x87 results are the same with the x87 at 53- or 64-bit precision.
#include "xp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define k_run k_native
#include "kernels.c"  // the native build of the same source as kernels_x86.h
#undef k_run
#include "kernels_x86.h"
#include "kernels_sse2_x86.h"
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
        {"biquad DSP, 4 s stereo 48 kHz", FRAMES, 4}, {"16-bit PCM mix, 22 s stereo x8", 2 * PIXELS, 8},
        {"codec synthesis MAC", FLOATS, 8}};
    static const struct { const uint8_t* bin; unsigned len; uint32_t results[5]; } builds[] = {
        {kernels_x86_bin, sizeof kernels_x86_bin, {0xd31c562f, 0xeb6d26ef, 0xff1f90e8, 0xfec59d4d, 0xffffffd0}},
        {kernels_sse2_x86_bin, sizeof kernels_sse2_x86_bin, {0xd31c562f, 0x763a5d5f, 0xff1f90b3, 0xfec59d4d, 0xffffffd0}}};
    uint32_t* a = malloc(4 * PIXELS); uint32_t* b = malloc(4 * PIXELS); uint32_t* init = malloc(4 * PIXELS);
    uint8_t* code[2] = {malloc(sizeof kernels_x86_bin), malloc(sizeof kernels_sse2_x86_bin)};
    if (!a || !b || !init || !code[0] || !code[1]) return 0;
    for (int g = 0; g < 2; ++g) { memcpy(code[g], builds[g].bin, builds[g].len); xp_code(code[g], builds[g].len); }
    uint32_t seed = 12345;
    for (int i = 0; i < PIXELS; ++i) { seed = seed * 1664525 + 1013904223; init[i] = seed; b[i] = seed ^ (seed >> 7); }
    size_t used = 0;
    double total[3] = {0, 0, 0};
    for (int k = 0; k < 5; ++k) {
        double seconds[3];
        int same[2];
        for (int run = 0; run < 3; ++run) {
            memcpy(a, init, 4 * PIXELS);
            if (k == 4) for (int i = 0; i < FLOATS; ++i) ((float*)a)[i] = (int)(init[i] >> 20) * (1.0f / 4096) - 0.5f;
            uint32_t result;
            double t = now();
            if (!run) k_native(k, a, b, work[k].n, work[k].passes);
            else if (!xp_call((uint32_t)(uintptr_t)code[run - 1], &result, 5, (uint32_t)k, (uint32_t)(uintptr_t)a,
                              (uint32_t)(uintptr_t)b, (uint32_t)work[k].n, (uint32_t)work[k].passes)) {
                used += snprintf(out + used, size - used, "%s: interpreter failed: %s\n", work[k].name, xp_last_failure());
                return 0;
            }
            seconds[run] = now() - t;
            total[run] += seconds[run];
            if (run) same[run - 1] = result == builds[run - 1].results[k];
        }
        used += snprintf(out + used, size - used, "%-32s native %7.1f ms  x87 %8.1f ms x%-4.1f%s  SSE2 %8.1f ms x%-4.1f%s\n",
                         work[k].name, seconds[0] * 1e3, seconds[1] * 1e3, seconds[1] / seconds[0],
                         same[0] ? "" : " DIFFERS FROM x86", seconds[2] * 1e3, seconds[2] / seconds[0],
                         same[1] ? "" : " DIFFERS FROM x86");
        if (used >= size) break;
    }
    snprintf(out + used, size - used, "total native %.1f ms, x87 %.1f ms x%.1f, SSE2 %.1f ms x%.1f\n", total[0] * 1e3,
             total[1] * 1e3, total[1] / total[0], total[2] * 1e3, total[2] / total[0]);
    free(a); free(b); free(init); free(code[0]); free(code[1]);
    return 1;
}
