#include "wifi_credentials.hpp"
#include <cstdio>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <hal/usb_serial_jtag_ll.h>
#include <nvs_flash.h>

namespace {
bool readBytes(void* destination, size_t length, int64_t deadline) {
    auto* out = static_cast<uint8_t*>(destination);
    while (length && esp_timer_get_time() < deadline) {
        const auto count = usb_serial_jtag_ll_read_rxfifo(out, length);
        out += count;
        length -= count;
        if (!count)
            vTaskDelay(pdMS_TO_TICKS(10));
    }
    return length == 0;
}

bool setComparisonVolume() {
    nvs_handle_t handle{};
    if (nvs_open("tts", NVS_READWRITE, &handle) != ESP_OK)
        return false;
    char value[4]{};
    size_t length = sizeof(value);
    const bool ok = nvs_set_str(handle, "volume", "0.1") == ESP_OK && nvs_commit(handle) == ESP_OK &&
                    nvs_get_str(handle, "volume", value, &length) == ESP_OK && std::strcmp(value, "0.1") == 0;
    nvs_close(handle);
    return ok;
}
} // namespace

extern "C" void app_main() {
    if (nvs_flash_init() != ESP_OK)
        return;
    std::puts("dialogue-trial: awaiting USB profile");
    std::fflush(stdout);
    const auto deadline = esp_timer_get_time() + 60000000;
    uint8_t header[3]{};
    stackchan::wifi::Credentials profile{};
    const bool received = readBytes(header, sizeof(header), deadline) && (header[0] == 2 || header[0] == 4) &&
                          header[1] > 0 && header[1] < sizeof(profile.name) &&
                          header[2] >= 8 && header[2] < sizeof(profile.password) &&
                          readBytes(profile.name, header[1], deadline) &&
                          readBytes(profile.password, header[2], deadline);
    const bool saved = received && std::strlen(profile.name) == header[1] &&
                       std::strlen(profile.password) == header[2] && stackchan::wifi::Store::save(profile) &&
                       (header[0] != 4 || setComparisonVolume());
    stackchan::wifi::wipe(&profile, sizeof(profile));
    std::puts(saved ? "dialogue-trial: profile saved" : "dialogue-trial: profile rejected");
    std::fflush(stdout);
}
