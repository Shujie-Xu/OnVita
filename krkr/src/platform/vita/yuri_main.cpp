#include "tjsCommHead.h"

#include "Application.h"
#include "RenderManager.h"
#include "krkrvita/engine_tick_pacer.hpp"
#include "krkrvita/perf_stats.hpp"
#include "krkrvita/retail_bootstrap.hpp"
#include "krkrvita/threading_self_test.hpp"
#include "krkrvita/vita_bitmap_allocator.hpp"
#include "krkrvita/vita_memory_budget.hpp"
#include "krkrvita/vita_thread_policy.hpp"
#include "krkrvita/vitagl_presenter.hpp"
#include "../../../../src/common/devlink.h"
#include "yuri_input.hpp"
#include "yuri_window_layer.hpp"

#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <algorithm>
#include <exception>
#include <cstdint>
#include <cstdio>
#include <malloc.h>
#include <string>
#include <thread>
#include <utility>

extern int _argc;
extern char** _argv;
extern std::thread::id TVPMainThreadID;
extern bool TVPStartupSuccess;
extern "C" std::uint64_t krkrvita_yuri_recycled_texture_count();

// VitaSDK otherwise reserves a fixed 128 MiB newlib heap and a 256 KiB main
// stack. ATTRIBUTE2=12 supplies the expanded application budget. Large decoded
// game images use independently reclaimable cached USER_RW memblocks; the
// 80 MiB VitaGL threshold keeps 64 MiB available for them plus 16 MiB for
// non-bitmap allocations outside both fixed pools. The larger stack is a real
// Vita process parameter:
// Kirikiri's nested
// script/render error path exceeded the default stack while reporting an
// allocation failure on hardware.
extern "C" {
unsigned int _newlib_heap_size_user =
    static_cast<unsigned int>(krkrvita::kVitaNewlibHeapBytes);
unsigned int sceUserMainThreadStackSize = 2u * 1024u * 1024u;
}

namespace {

struct InputShutdownGuard {
    ~InputShutdownGuard() { krkrvita_yuri_input_shutdown(); }
};

const char* option_value(int argc, char** argv, const char* prefix) {
    const std::string marker(prefix);
    for (int index = 1; index < argc; ++index) {
        if (!argv[index]) continue;
        const std::string argument(argv[index]);
        if (argument.compare(0, marker.size(), marker) == 0)
            return argv[index] + marker.size();
    }
    return nullptr;
}

const char* project_argument(int argc, char** argv) {
    for (int index = argc - 1; index >= 1; --index) {
        if (!argv[index] || argv[index][0] == '-') continue;
        if (std::string(argv[index]).compare(0, 5, "game=") == 0) continue;
        return argv[index];
    }
    return nullptr;
}

void log_memory(std::uint64_t elapsed_us) {
    const struct mallinfo heap = mallinfo();
    SceKernelFreeMemorySizeInfo free_memory{};
    free_memory.size = sizeof(free_memory);
    const int result = sceKernelGetFreeMemorySize(&free_memory);
    char message[320];
    std::snprintf(message, sizeof(message),
        "vita-memory t_ms=%llu newlib_used_bytes=%u newlib_arena_bytes=%u "
        "bitmap_memblock_bytes=%llu kernel_result=%d kernel_free_user_bytes=%d "
        "kernel_free_cdram_bytes=%d kernel_free_phycont_bytes=%d",
        static_cast<unsigned long long>(elapsed_us / 1000),
        static_cast<unsigned int>(heap.uordblks),
        static_cast<unsigned int>(heap.arena),
        static_cast<unsigned long long>(krkrvita::vita_bitmap_memblock_bytes_live()),
        result, free_memory.size_user, free_memory.size_cdram,
        free_memory.size_phycont);
    krkrvita_boot_trace(message);
}

// Event-loop and render-stage times since the previous report, for -perf=yes.
struct LoopPerf {
    unsigned loops = 0, presented = 0;
    std::uint64_t run_us = 0, run_max_us = 0, present_us = 0;
};

void log_perf(LoopPerf& loop) {
    using namespace krkrvita;
    const std::pair<const char*, PerfStage*> stages[] = {
        {"system", &perf_system}, {"events", &perf_events}, {"idle", &perf_idle},
        {"continuous", &perf_continuous}, {"update", &perf_update},
        {"image_load", &perf_image_load}, {"archive_read", &perf_archive_read},
        {"text", &perf_text}, {"render", &perf_render},
        {"resampled_copy", &perf_resampled_copy}, {"expand", &perf_expand},
        {"reduce", &perf_reduce}};
    char message[512];
    int length = std::snprintf(message, sizeof(message),
        "vita-perf loops=%u presented=%u run_ms=%llu run_max_ms=%llu present_ms=%llu",
        loop.loops, loop.presented,
        static_cast<unsigned long long>(loop.run_us / 1000),
        static_cast<unsigned long long>(loop.run_max_us / 1000),
        static_cast<unsigned long long>(loop.present_us / 1000));
    for (const auto& [name, stage] : stages)
        length += std::snprintf(message + length, sizeof(message) - length, " %s=%u/%ums", name,
            static_cast<unsigned>(stage->calls.exchange(0)),
            static_cast<unsigned>(stage->micros.exchange(0)) / 1000);
    krkrvita_boot_trace(message);
    loop = {};
}

// What a player sees after a button press or touch, for -perf=yes: when the
// first changed frame appears, when frames stop changing (none for a second),
// how many frames came in between and the longest wait between two of them.
// A press is seen at the start of the next loop iteration, so a long
// Application::Run delays it by up to run_max_ms before this clock starts.
class ResponsePerf {
public:
    void press(std::uint64_t now) {
        finish();
        active_ = true;
        pressed_ = last_ = now;
        first_ = 0;
        frames_ = 0;
        longest_gap_ = 0;
    }
    void loop(std::uint64_t now, bool presented) {
        if (!active_) return;
        if (presented) {
            if (!first_) first_ = now;
            longest_gap_ = std::max(longest_gap_, now - last_);
            last_ = now;
            ++frames_;
        } else if (now - last_ >= (first_ ? 1000000u : 15000000u)) {
            finish();
        }
    }

private:
    void finish() {
        if (!active_) return;
        active_ = false;
        char message[192];
        const auto ms = [](std::uint64_t us) { return static_cast<unsigned long long>(us / 1000); };
        std::snprintf(message, sizeof(message),
            "vita-response first_frame_ms=%lld settled_ms=%llu frames=%u fps=%.1f longest_gap_ms=%llu",
            first_ ? static_cast<long long>(ms(first_ - pressed_)) : -1LL, ms(last_ - pressed_),
            frames_, frames_ > 1 ? (frames_ - 1) * 1e6 / double(last_ - first_) : 0.0,
            ms(longest_gap_));
        krkrvita_boot_trace(message);
    }

    bool active_ = false;
    std::uint64_t pressed_ = 0, first_ = 0, last_ = 0, longest_gap_ = 0;
    unsigned frames_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    devlink_start(argc, argv);
    krkrvita_boot_trace("main-entered");
    krkrvita_boot_trace("vita-newlib-heap-128m");
    krkrvita_boot_trace("vita-main-thread-stack-2m");
    try {
        // Applications start below the maximum clocks; run CPU and GPU at full
        // speed, as the ONScripter engine does.
        scePowerSetArmClockFrequency(444);
        scePowerSetBusClockFrequency(222);
        scePowerSetGpuClockFrequency(222);
        scePowerSetGpuXbarClockFrequency(166);
        char clocks[96];
        std::snprintf(clocks, sizeof(clocks), "vita-clocks arm_mhz=%d bus_mhz=%d gpu_mhz=%d",
            scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
            scePowerGetGpuClockFrequency());
        krkrvita_boot_trace(clocks);
        krkrvita::apply_vita_main_thread_policy();
        krkrvita_boot_trace("vita-main-thread-policy-ready");
        krkrvita_boot_trace("vita-threading-self-test-entered");
        // The self-test races a deadline, so a slow start can fail it; record it
        // instead of refusing to launch.
        krkrvita_boot_trace(krkrvita_vita_threading_self_test()
            ? "vita-threading-self-test-passed" : "vita-threading-self-test-failed");

        krkrvita_resolve_launch(argc, argv);
        krkrvita_boot_trace("retail-launch-resolved");
        if (krkrvita_launch_error_reported()) return 1;

        const char* project = project_argument(argc, argv);
        if (!project || !*project) {
            krkrvita_report_launch_error("No retail game project was selected.");
            return 1;
        }

        _argc = argc;
        _argv = argv;
        TVPMainThreadID = std::this_thread::get_id();
        krkrvita_yuri_input_initialize(
            option_value(argc, argv, "-krkrprofile="));
        InputShutdownGuard input_shutdown_guard;
        if (!krkrvita_vitagl_initialize()) return 1;
        krkrvita_boot_trace("yuri-platform-ready");

        Application->StartApplication(ttstr(project));
        krkrvita_boot_trace("yuri-start-application-returned");
        if (!TVPStartupSuccess) {
            krkrvita_report_launch_error(
                "Yuri did not complete the retail startup script.");
            return 1;
        }

        krkrvita_boot_trace("yuri-event-loop-entered");
        const std::uint64_t event_loop_started = sceKernelGetProcessTimeWide();
        std::uint64_t next_memory_log = 0;
        bool five_second_proof_written = false;
        bool thirty_second_proof_written = false;
        bool texture_recycler_proof_written = false;
        const char* perf_option = option_value(argc, argv, "-perf=");
        krkrvita::perf_enabled = perf_option && std::string(perf_option) == "yes";
        LoopPerf loop_perf;
        ResponsePerf response_perf;
        unsigned presses_seen = 0;
        std::uint64_t next_perf_log = 5u * 1000u * 1000u;
        while (!Application->IsTarminate()) {
            const std::uint64_t loop_started = sceKernelGetProcessTimeWide();
            krkrvita_yuri_input_pump();
            if (krkrvita::perf_enabled && krkrvita_yuri_input_presses() != presses_seen) {
                presses_seen = krkrvita_yuri_input_presses();
                response_perf.press(loop_started);
            }
            const std::uint64_t run_started = sceKernelGetProcessTimeWide();
            Application->Run();
            const std::uint64_t run_finished = sceKernelGetProcessTimeWide();
            const bool presented = krkrvita_yuri_present_frame();
            if (krkrvita::perf_enabled) {
                const std::uint64_t run_us = run_finished - run_started;
                ++loop_perf.loops;
                loop_perf.presented += presented;
                loop_perf.run_us += run_us;
                if (run_us > loop_perf.run_max_us) loop_perf.run_max_us = run_us;
                loop_perf.present_us += sceKernelGetProcessTimeWide() - run_finished;
                response_perf.loop(sceKernelGetProcessTimeWide(), presented);
            }
            const std::uint64_t recycled_before =
                krkrvita_yuri_recycled_texture_count();
            iTVPTexture2D::RecycleProcess();
            if (!texture_recycler_proof_written &&
                krkrvita_yuri_recycled_texture_count() > recycled_before) {
                krkrvita_boot_trace("yuri-texture-recycler-drained");
                texture_recycler_proof_written = true;
            }
            const std::uint64_t elapsed =
                sceKernelGetProcessTimeWide() - event_loop_started;
            if (elapsed >= next_memory_log) {
                log_memory(elapsed);
                next_memory_log = elapsed + 5u * 1000u * 1000u;
            }
            if (!five_second_proof_written && elapsed >= 5u * 1000u * 1000u &&
                krkrvita_vitagl_contentful_frames() > 0) {
                krkrvita_boot_trace("retail-runtime-5s-stable-with-video");
                five_second_proof_written = true;
            }
            if (!thirty_second_proof_written &&
                elapsed >= 30u * 1000u * 1000u &&
                krkrvita_vitagl_contentful_frames() > 0) {
                krkrvita_boot_trace("retail-runtime-30s-stable-with-video");
                thirty_second_proof_written = true;
            }
            if (krkrvita::perf_enabled && elapsed >= next_perf_log) {
                log_perf(loop_perf);
                next_perf_log = elapsed + 5u * 1000u * 1000u;
            }
            // Yuri Android lets the Cocos director impose one 60 Hz deadline
            // over update + draw + swap. Do the same here. VitaGL's swap is
            // deliberately nonblocking so a changed frame does not serialize
            // compositor time with an additional vblank before the next KAG
            // timer can be serviced. A slow frame receives no further delay.
            // This cadence also preserves Yuri's engine-frame-based compressed
            // texture lifetime instead of turning it into a millisecond cache.
            const std::uint32_t delay = krkrvita::yuri_frame_delay_us(
                loop_started, sceKernelGetProcessTimeWide());
            if (delay != 0) sceKernelDelayThread(delay);
        }
        krkrvita_boot_trace("yuri-event-loop-exited");
        krkrvita_yuri_input_shutdown();
        Application->OnExit();
        return 0;
    } catch (const std::exception& error) {
        krkrvita_report_launch_error(error.what());
    } catch (...) {
        krkrvita_report_launch_error("Unhandled native exception in Yuri backend.");
    }
    return 1;
}
