/* -*- C++ -*-
 *
 *  Perf.cpp - Stage timers for measuring the engine on the device
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "Perf.h"

namespace perf {

bool enabled = false;

static const char *names[NUM_STAGES] = {
    "archive lookup",
    "image read",
    "image decode",
    "image cache hit",
    "sound read",
    "sound decode",
    "compose",
    "texture upload",
    "present (waits for vsync)",
};

static struct {
    Uint64 ticks, max_ticks;
    unsigned int count;
} stats[NUM_STAGES];

// Called from the main thread only.
void add(Stage stage, Uint64 ticks)
{
    stats[stage].ticks += ticks;
    stats[stage].count++;
    if (ticks > stats[stage].max_ticks) stats[stage].max_ticks = ticks;
}

void report(FILE *fp)
{
    const double ms = 1000.0 / SDL_GetPerformanceFrequency();
    fprintf(fp, "OnVita " ONVITA_VERSION ", %.1f s since start\n", SDL_GetTicks() / 1000.0);
    fprintf(fp, "%-26s %8s %10s %9s %9s\n", "stage", "count", "total ms", "mean ms", "max ms");
    for (int i = 0; i < NUM_STAGES; i++){
        if (stats[i].count == 0) continue;
        fprintf(fp, "%-26s %8u %10.1f %9.3f %9.3f\n", names[i], stats[i].count,
                stats[i].ticks * ms, stats[i].ticks * ms / stats[i].count, stats[i].max_ticks * ms);
    }
}

}
