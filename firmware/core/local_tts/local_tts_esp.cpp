#include "local_tts_esp.h"
#include "esp_heap_caps.h"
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
bool spawn(void (*run)(void *), void *arg) {
    auto *w = new (std::nothrow) Work{run, arg};
    if (!w) return false;
#if CONFIG_FREERTOS_UNICORE
    const auto core = 0;
#else
    const auto core = 1 - xPortGetCoreID();
#endif
    if (xTaskCreatePinnedToCore(entry, "localTTS", 16384, w, 1, nullptr, core) == pdPASS) return true;
    delete w;
    return false;
}
void sleepMs(uint32_t ms) {
    auto ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks ? ticks : 1);
}
uint64_t nowUs() { return static_cast<uint64_t>(esp_timer_get_time()); }
void *allocPcm(size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void freePcm(void *p) { heap_caps_free(p); }
}
const sc_local_tts_platform sc_local_tts_esp_platform{spawn, sleepMs, nowUs, allocPcm, freePcm};
