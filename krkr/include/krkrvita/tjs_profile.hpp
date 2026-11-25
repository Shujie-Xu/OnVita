#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace krkrvita {

// Script function and native member times for -perf=script, recorded on the
// main thread only (the XP3 filter runs its own script engines on reader threads).
// It slows scripts down noticeably, so -perf=yes leaves it off.
// Exclusive time is a function's own time without the functions and native
// members it calls; inclusive time counts recursion more than once.
struct TjsFunctionTime {
    std::string name;
    unsigned calls = 0;
    std::uint64_t inclusive_us = 0, exclusive_us = 0;
};

class TjsProfile {
public:
    static TjsProfile& instance() {
        static TjsProfile profile;
        return profile;
    }
    // -perf=script: record from now on, on this thread.
    void start() {
        main_thread_ = std::this_thread::get_id();
        enabled_ = true;
    }
    bool recording() const { return enabled_ && std::this_thread::get_id() == main_thread_; }

    template<class Describe> void enter(const void* function, Describe describe) {
        auto& name = names_[function];
        if (name.empty()) name = describe();
        stack_.push_back({function, std::chrono::steady_clock::now(), 0});
    }
    void leave() {
        const Frame frame = stack_.back();
        stack_.pop_back();
        const auto us = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - frame.started).count());
        auto& time = functions_[frame.function];
        ++time.calls;
        time.inclusive_us += us;
        time.exclusive_us += us > frame.children_us ? us - frame.children_us : 0;
        if (!stack_.empty()) stack_.back().children_us += us;
    }

    // The functions with the most exclusive time since the last take or clear.
    std::vector<TjsFunctionTime> take_top(std::size_t count) {
        std::vector<std::pair<const void*, TjsFunctionTime*>> all;
        all.reserve(functions_.size());
        for (auto& entry : functions_) all.emplace_back(entry.first, &entry.second);
        const auto n = std::min(count, all.size());
        std::partial_sort(all.begin(), all.begin() + n, all.end(), [](const auto& a, const auto& b) {
            return a.second->exclusive_us > b.second->exclusive_us;
        });
        std::vector<TjsFunctionTime> top;
        for (std::size_t i = 0; i < n; ++i) {
            top.push_back(*all[i].second);
            top.back().name = names_[all[i].first];
        }
        functions_.clear();
        return top;
    }
    void clear() { functions_.clear(); }

private:
    struct Frame {
        const void* function;
        std::chrono::steady_clock::time_point started;
        std::uint64_t children_us;
    };
    bool enabled_ = false;
    std::thread::id main_thread_;
    std::vector<Frame> stack_;
    std::unordered_map<const void*, TjsFunctionTime> functions_;
    std::unordered_map<const void*, std::string> names_;
};

// A native member by its callback's distance from an anchor function in the
// same module, which survives relocation: addr2line on the anchor's linked
// address plus the offset names it.
inline std::string native_name(const char* kind, const void* callback, const void* anchor) {
    char name[64];
    std::snprintf(name, sizeof(name), "%s %+lld", kind,
                  static_cast<long long>(reinterpret_cast<std::intptr_t>(callback) -
                                         reinterpret_cast<std::intptr_t>(anchor)));
    return name;
}

class TjsProfileScope {
public:
    template<class Describe> TjsProfileScope(const void* function, Describe describe)
        : active_(TjsProfile::instance().recording()) {
        if (active_) TjsProfile::instance().enter(function, describe);
    }
    ~TjsProfileScope() {
        if (active_) TjsProfile::instance().leave();
    }
    TjsProfileScope(const TjsProfileScope&) = delete;
    TjsProfileScope& operator=(const TjsProfileScope&) = delete;

private:
    bool active_;
};

} // namespace krkrvita
