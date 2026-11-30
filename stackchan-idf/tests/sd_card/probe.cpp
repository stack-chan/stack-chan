#include "../../../host/targets/esp_idf/stackchan_sd_card.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <array>
#include <cstring>

void startSdCardProbe() {
    xTaskCreate(
        [](void*) {
            vTaskDelay(pdMS_TO_TICKS(25000));
            using namespace stackchan::sd_card;
            for (unsigned i = 0; i < 2; ++i) {
                struct Files {
                    unsigned count{};
                    std::array<char, 71> first{};
                } files;
                const auto result = list(&files, [](void* ctx, const char* name) {
                    auto& out = *static_cast<Files*>(ctx);
                    if (!out.count)
                        std::memcpy(out.first.data(), name, std::strlen(name) + 1);
                    ++out.count;
                    return true;
                });
                size_t used = 0;
                int readResult = -1;
                if (files.count) {
                    constexpr size_t capacity = 512 * 1024;
                    auto* bytes = static_cast<uint8_t*>(heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM));
                    if (bytes) {
                        readResult = int(read(files.first.data(), bytes, capacity, used));
                        heap_caps_free(bytes);
                    }
                } else if (result == Result::ok) {
                    uint8_t unused{};
                    readResult = int(read("stackchan-read-probe.scmod", &unused, sizeof(unused), used));
                }
                ESP_LOGI("sd-probe", "pass=%u list=%u entries=%u read=%d bytes=%u", i + 1, unsigned(result),
                         files.count, readResult, unsigned(used));
                vTaskDelay(pdMS_TO_TICKS(2500));
            }
            vTaskDelete(nullptr);
        },
        "sd-probe", 6144, nullptr, 3, nullptr);
}
