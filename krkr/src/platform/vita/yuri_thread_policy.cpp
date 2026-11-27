#include "krkrvita/vita_thread_policy.hpp"

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>

#include <stdexcept>
#include <string>

namespace krkrvita {
namespace {

static_assert(kVitaMainThreadPolicy.cpu_affinity_mask ==
                  SCE_KERNEL_CPU_MASK_USER_0,
              "main-thread affinity no longer matches the Vita SDK");
static_assert(kVitaRenderWorkerPolicies[0].cpu_affinity_mask ==
                  SCE_KERNEL_CPU_MASK_USER_1,
              "first render-worker affinity no longer matches the Vita SDK");
static_assert(kVitaRenderWorkerPolicies[1].cpu_affinity_mask ==
                  SCE_KERNEL_CPU_MASK_USER_2,
              "second render-worker affinity no longer matches the Vita SDK");

void apply_policy(const char* role, const VitaThreadPolicy& policy) {
    const SceUID thread = sceKernelGetThreadId();
    if (thread < 0)
        throw std::runtime_error(std::string("Cannot identify Vita ") + role +
                                 " thread (" + std::to_string(thread) + ")");

    const int affinity_result =
        sceKernelChangeThreadCpuAffinityMask(thread, policy.cpu_affinity_mask);
    if (affinity_result < 0)
        throw std::runtime_error(std::string("Cannot set Vita ") + role +
                                 " CPU affinity (" +
                                 std::to_string(affinity_result) + ")");

    const int priority_result =
        sceKernelChangeThreadPriority(thread, policy.priority);
    if (priority_result < 0)
        throw std::runtime_error(std::string("Cannot set Vita ") + role +
                                 " priority (" +
                                 std::to_string(priority_result) + ")");

    const int actual_affinity = sceKernelGetThreadCpuAffinityMask(thread);
    const int actual_priority = sceKernelGetThreadCurrentPriority();
    if (actual_affinity != policy.cpu_affinity_mask ||
        actual_priority != policy.priority)
        throw std::runtime_error(std::string("Vita ") + role +
                                 " scheduling policy did not take effect");
}

} // namespace

void apply_vita_main_thread_policy() {
    apply_policy("main", kVitaMainThreadPolicy);
}

void apply_vita_render_worker_policy(int task_index) {
    if (task_index < 1 || task_index > 2)
        throw std::runtime_error("Invalid Vita render-worker index");
    apply_policy("render-worker", kVitaRenderWorkerPolicies[task_index - 1]);
}

void apply_vita_background_worker_policy() {
    const int result = sceKernelChangeThreadPriority(sceKernelGetThreadId(),
                                                     kVitaBackgroundWorkerPriority);
    if (result < 0)
        throw std::runtime_error("Cannot set Vita background-worker priority (" +
                                 std::to_string(result) + ")");
}

} // namespace krkrvita

// VitaSDK's pthread-embedded implements its cancellable wait (sem_wait and
// sem_timedwait, and through them condition variables and barriers) by
// polling the thread's cancel flag and re-waiting on the semaphore every 500 us. Each blocked thread then wakes
// 2000 times a second; with the engine's ~40 mostly idle threads that took
// about half of all three cores. Nothing in this program calls pthread_cancel
// (libstdc++ only takes its address to detect threads), so wait the way the
// library's own non-cancellable pend does: one blocking
// sceKernelWaitSema with the same timeout and result codes.
// Linked with -Wl,--wrap=pte_osSemaphoreCancellablePend (cmake/YuriBackend.cmake).
extern "C" int pte_osSemaphorePend(SceUID semaphore, unsigned int* timeout_ms);
extern "C" int __wrap_pte_osSemaphoreCancellablePend(SceUID semaphore,
                                                     unsigned int* timeout_ms) {
    return pte_osSemaphorePend(semaphore, timeout_ms);
}
