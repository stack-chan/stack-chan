#include "../../../../main/wifi_fixture.hpp"
#include <cstdio>
#include <cstring>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <hal/usb_serial_jtag_ll.h>
namespace {
unsigned long clientId(const uint8_t* mac) {
    return esp_rom_crc32_le(0x71a9c3, mac, 6);
}
void event(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED)
        std::printf("qa-ap joined client=%08lx\n",
                    clientId(static_cast<wifi_event_ap_staconnected_t*>(data)->mac));
    else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_WRONG_PASSWORD) {
        auto e = static_cast<wifi_event_ap_wrong_password_t*>(data);
        std::printf("qa-ap rejected client=%08lx\n", clientId(e->mac));
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        auto e = static_cast<wifi_event_ap_stadisconnected_t*>(data);
        std::printf("qa-ap left client=%08lx reason=%u\n", clientId(e->mac), unsigned(e->reason));
    } else if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED) {
        auto e = static_cast<ip_event_ap_staipassigned_t*>(data);
        std::printf("qa-ap lease client=%08lx\n", clientId(e->mac));
    }
    std::fflush(stdout);
}
void wipe(void* ptr, size_t count) {
    auto p = static_cast<volatile uint8_t*>(ptr);
    while (count--)
        *p++ = 0;
}
bool readKey(uint8_t* key) {
    char line[28]{};
    unsigned used{};
    auto deadline = esp_timer_get_time() + 90000000;
    while (esp_timer_get_time() < deadline) {
        uint8_t ch;
        if (usb_serial_jtag_ll_read_rxfifo(&ch, 1) != 1) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            bool valid = used == 20 && !std::memcmp(line, "key ", 4);
            for (unsigned i = 4; valid && i < used; ++i)
                valid = std::strchr("qwertyuiop", line[i]) != nullptr;
            if (valid)
                std::memcpy(key, line + 4, 16);
            wipe(line, sizeof(line));
            used = 0;
            if (valid)
                return true;
        } else if (used < sizeof(line))
            line[used++] = char(ch);
    }
    wipe(line, sizeof(line));
    return false;
}
} // namespace
extern "C" void app_main() {
    esp_log_level_set("wifi", ESP_LOG_WARN);
    std::printf("qa-ap ready\n");
    std::fflush(stdout);
    wifi_config_t settings{};
    if (!readKey(settings.ap.password)) {
        std::printf("qa-ap expired\n");
        return;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    auto iface = esp_netif_create_default_wifi_ap();
    assert(iface);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, event, nullptr));
    static_assert(sizeof(stackchan::wifi::fixtureName) <= sizeof(settings.ap.ssid));
    std::memcpy(settings.ap.ssid, stackchan::wifi::fixtureName, sizeof(stackchan::wifi::fixtureName));
    settings.ap.channel = 6;
    settings.ap.authmode = WIFI_AUTH_WPA2_PSK;
    settings.ap.max_connection = 1;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &settings));
    wipe(&settings, sizeof(settings));
    ESP_ERROR_CHECK(esp_wifi_start());
    uint8_t bssid[6]{};
    ESP_ERROR_CHECK(esp_wifi_get_mac(WIFI_IF_AP, bssid));
    std::printf("qa-ap serving ap=%08lx\n", clientId(bssid));
    std::fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(240000));
    ESP_ERROR_CHECK(esp_wifi_stop());
    ESP_ERROR_CHECK(esp_wifi_deinit());
    esp_netif_destroy_default_wifi(iface);
    std::printf("qa-ap expired\n");
    std::fflush(stdout);
}
