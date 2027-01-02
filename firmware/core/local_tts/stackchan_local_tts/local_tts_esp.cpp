#include "local_tts_esp.h"
#include "task_affinity.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <new>

namespace {
struct Work { void (*run)(void *); void *arg; };
void entry(void *arg) {
    auto *w = static_cast<Work *>(arg);
    const auto run = w->run;
    auto *user = w->arg;
    delete w;
    run(user);
    vTaskDelete(nullptr);
}
bool spawnAt(void (*run)(void *), void *arg, stackchan::local_tts::WorkerPlacement placement) {
    auto *w = new (std::nothrow) Work{run, arg};
    if (!w) return false;
#if CONFIG_FREERTOS_UNICORE
    constexpr bool unicore = true;
#else
    constexpr bool unicore = false;
#endif
    const auto core = stackchan::local_tts::workerCore(unicore, placement, xPortGetCoreID());
    if (xTaskCreatePinnedToCore(entry, "localTTS", 16384, w, 1, nullptr, core) == pdPASS) return true;
    delete w;
    return false;
}
bool spawn(void (*run)(void *), void *arg) {
    return spawnAt(run, arg, stackchan::local_tts::WorkerPlacement::oppositeCaller);
}
bool spawnCore1(void (*run)(void *), void *arg) {
    return spawnAt(run, arg, stackchan::local_tts::WorkerPlacement::core1);
}
void sleepMs(uint32_t ms) {
    auto ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks ? ticks : 1);
}
uint64_t nowUs() { return static_cast<uint64_t>(esp_timer_get_time()); }
void *allocPcm(size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void freePcm(void *p) { heap_caps_free(p); }
void report(const sc_local_tts_stream_metrics *m) {
    ESP_LOGI("local_tts", "preset=%u kind=%u result=%d samples=%u first_pcm_us=%llu synthesis_us=%llu worker_us=%llu "
                         "max_callback_gap_us=%llu backpressure_us=%llu progress_backpressure_us=%llu cooperative_us=%llu yields=%u",
        unsigned(m->preset), unsigned(m->kind), int(m->result), unsigned(m->samples),
        static_cast<unsigned long long>(m->first_pcm_us), static_cast<unsigned long long>(m->synthesis_us),
        static_cast<unsigned long long>(m->worker_us), static_cast<unsigned long long>(m->max_callback_gap_us),
        static_cast<unsigned long long>(m->backpressure_us), static_cast<unsigned long long>(m->progress_backpressure_us),
        static_cast<unsigned long long>(m->cooperative_us),
        unsigned(m->yields));
}
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, allocPcm, freePcm, report};
const sc_local_tts_platform sc_local_tts_esp_platform_core1{spawnCore1, sleepMs, nowUs, allocPcm, freePcm, report};
