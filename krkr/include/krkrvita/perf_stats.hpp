#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace krkrvita {

// Stage timers for -perf=yes; the event loop reports and clears them every
// five seconds. While it is off, a timed stage costs one branch.
struct PerfStage {
    std::atomic<std::uint32_t> calls{0}, micros{0};
};

inline std::atomic<bool> perf_enabled{false};
// expand: a reduced bitmap copied out to its logical shadow for direct pixel
// access. reduce: logical pixels filtered into a reduced bitmap (a loaded
// image, or a written shadow folded back). render: render operations on
// reduced bitmaps. resampled_copy: the part of render spent on 1:1 copies
// whose reduced source and target rectangles differ in size.
inline PerfStage perf_expand, perf_reduce, perf_render, perf_resampled_copy;
// Where Application::Run spends its time. system: the system tick, which
// delivers events and then does housekeeping; within it, as
// TVPDeliverAllEvents splits them, events: input, timer and script events;
// idle: idle-priority events; continuous: per-frame handlers (KAG, transitions,
// actions); update: the windows' layer composition. Inside those, image_load:
// Kirikiri graphic loads (decoding and cache hits included); archive_read: XP3
// reads on any thread (audio streams, decompression and filters included);
// text: drawing text into bitmaps. Nested stages overlap their parents.
inline PerfStage perf_system, perf_events, perf_idle, perf_continuous, perf_update;
inline PerfStage perf_image_load, perf_archive_read, perf_text;

class PerfTimer {
public:
    explicit PerfTimer(PerfStage* stage)
        : stage_(perf_enabled.load(std::memory_order_relaxed) ? stage : nullptr) {
        if (stage_) started_ = std::chrono::steady_clock::now();
    }
    ~PerfTimer() {
        if (!stage_) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started_);
        stage_->calls.fetch_add(1, std::memory_order_relaxed);
        stage_->micros.fetch_add(static_cast<std::uint32_t>(elapsed.count()),
                                 std::memory_order_relaxed);
    }
    PerfTimer(const PerfTimer&) = delete;
    PerfTimer& operator=(const PerfTimer&) = delete;

private:
    PerfStage* stage_;
    std::chrono::steady_clock::time_point started_;
};

} // namespace krkrvita
