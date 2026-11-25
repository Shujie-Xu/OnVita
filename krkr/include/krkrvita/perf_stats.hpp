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
