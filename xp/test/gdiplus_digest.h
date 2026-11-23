#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
static unsigned gd_ink(const uint32_t* pixels, int bounds[4], unsigned cells[16]) {
    bounds[0] = bounds[1] = GD_SIZE;
    bounds[2] = bounds[3] = -1;
    memset(cells, 0, 16 * sizeof *cells);
    unsigned count = 0;
    for (int y = 0; y < GD_SIZE; ++y)
        for (int x = 0; x < GD_SIZE; ++x) {
            if ((pixels[y * GD_SIZE + x] >> 24) <= 16) continue;
            if (x < bounds[0]) bounds[0] = x;
            if (y < bounds[1]) bounds[1] = y;
            if (x > bounds[2]) bounds[2] = x;
            if (y > bounds[3]) bounds[3] = y;
            ++cells[(y / 16) * 4 + x / 16];
            ++count;
        }
    return count;
}
static void gd_digest(FILE* out, const char* name, const uint32_t* pixels) {
    fprintf(out, "scene %s\n", name);
    if (!strncmp(name, "text-", 5)) {
        int bounds[4];
        unsigned cells[16], count = gd_ink(pixels, bounds, cells);
        fprintf(out, "bounds %d %d %d %d 4\nink %u %u\n", bounds[0], bounds[1], bounds[2], bounds[3],
                count / 2, count * 2 + 16);
        for (int i = 0; i < 16; ++i)
            fprintf(out, "cell %d %u %u\n", i, cells[i] / 2, cells[i] * 2 + 16);
        return;
    }
    for (int i = 0; i < GD_PROBES; ++i)
        fprintf(out, "probe %d %08x 2\n", i, pixels[gd_probes[i][1] * GD_SIZE + gd_probes[i][0]]);
    for (int y = 0; y < GD_THUMB; ++y) {
        for (int x = 0; x < GD_THUMB; ++x)
            fprintf(out, "thumb %d %08x 4\n", y * GD_THUMB + x, gd_mean(pixels, x, y));
    }
}
