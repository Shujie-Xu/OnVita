/* -*- C++ -*-
 *
 *  Perf.h - Stage timers for measuring the engine on the device
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef __PERF_H__
#define __PERF_H__

#include <SDL2/SDL.h>
#include <stdio.h>

// Enabled by --perf; while it is off a Scope costs one branch.
namespace perf {
    enum Stage {
        ARCHIVE_LOOKUP,
        IMAGE_READ,
        IMAGE_DECODE,
        IMAGE_CACHE_HIT,
        SOUND_READ,
        SOUND_DECODE,
        COMPOSE,
        UPLOAD,
        PRESENT,
        NUM_STAGES
    };

    extern bool enabled;
    void add(Stage stage, Uint64 ticks);
    void report(FILE *fp);

    struct Scope {
        Stage stage;
        Uint64 start;
        Scope(Stage stage) : stage(stage), start(enabled ? SDL_GetPerformanceCounter() : 0) {}
        ~Scope() { if (enabled) add(stage, SDL_GetPerformanceCounter() - start); }
    };
}

#endif // __PERF_H__
