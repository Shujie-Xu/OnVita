#pragma once
#include <stdint.h>
#include <stdio.h>

enum { GD_SIZE = 64, GD_THUMB = 8, GD_PROBES = 8 };
static const int gd_probes[GD_PROBES][2] = {{0, 0}, {8, 8}, {9, 8}, {9, 9}, {24, 24}, {40, 40}, {63, 63}, {16, 16}};
static uint32_t gd_mean(const uint32_t* pixels, int bx, int by) {
    unsigned sum[4] = {0};
    for (int y = by * 8; y < by * 8 + 8; ++y)
        for (int x = bx * 8; x < bx * 8 + 8; ++x) {
            uint32_t v = pixels[y * GD_SIZE + x];
            for (int k = 0; k < 4; ++k)
                sum[k] += (v >> (8 * k)) & 255;
        }
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k)
        v |= ((sum[k] + 32) / 64) << (8 * k);
    return v;
}
static void gd_digest(FILE* out, const char* name, const uint32_t* pixels) {
    fprintf(out, "scene %s\n", name);
    for (int i = 0; i < GD_PROBES; ++i)
        fprintf(out, "probe %d %08x 2\n", i, pixels[gd_probes[i][1] * GD_SIZE + gd_probes[i][0]]);
    for (int y = 0; y < GD_THUMB; ++y) {
        for (int x = 0; x < GD_THUMB; ++x)
            fprintf(out, "thumb %d %08x 4\n", y * GD_THUMB + x, gd_mean(pixels, x, y));
    }
}
