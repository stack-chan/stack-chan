#pragma once
namespace stackchan::local_tts {
enum class WorkerPlacement { oppositeCaller, core1 };
constexpr int workerCore(bool unicore, WorkerPlacement placement, int caller) {
    if (unicore) return 0;
    return placement == WorkerPlacement::core1 ? 1 : 1 - caller;
}
static_assert(workerCore(false, WorkerPlacement::oppositeCaller, 0) == 1);
static_assert(workerCore(false, WorkerPlacement::oppositeCaller, 1) == 0);
static_assert(workerCore(false, WorkerPlacement::core1, 0) == 1);
static_assert(workerCore(false, WorkerPlacement::core1, 1) == 1);
static_assert(workerCore(true, WorkerPlacement::oppositeCaller, 0) == 0);
static_assert(workerCore(true, WorkerPlacement::core1, 0) == 0);
}
