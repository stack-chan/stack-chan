#include "stackchan/context.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "nvs.h"
#include <cstring>

namespace {
using stackchan::NetworkState;
struct Station {
    std::atomic<NetworkState>& state;
    esp_timer_handle_t reconnect{};
    uint32_t delayMs = 500;
};

void retryConnection(void* arg) {
    auto& station = *static_cast<Station*>(arg);
    if (station.state == NetworkState::connected) return;
    auto error = esp_wifi_connect();
    if (error != ESP_OK) {
        ESP_LOGW("stackchan", "Wi-Fi reconnect: %s", esp_err_to_name(error));
        esp_timer_start_once(station.reconnect, 30000000);
    }
}

void wifiEvent(void* arg, esp_event_base_t base, int32_t id, void* event) {
    auto& station = *static_cast<Station*>(arg);
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto* info = static_cast<ip_event_got_ip_t*>(event);
        ESP_LOGI("stackchan", "Wi-Fi address " IPSTR, IP2STR(&info->ip_info.ip));
        station.state = NetworkState::connected;
        station.delayMs = 500;
        esp_timer_stop(station.reconnect);
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        auto* disconnected = static_cast<wifi_event_sta_disconnected_t*>(event);
        ESP_LOGW("stackchan", "Wi-Fi disconnected (reason %u), retrying", unsigned(disconnected->reason));
        station.state = NetworkState::connecting;
        esp_timer_stop(station.reconnect);
        if (esp_timer_start_once(station.reconnect, station.delayMs * 1000ULL) != ESP_OK)
            station.state = NetworkState::failed;
        station.delayMs = std::min<uint32_t>(station.delayMs * 2, 30000);
    }
}
}

esp_err_t stackchan_start_network(std::atomic<stackchan::NetworkState>& state) {
    char ssid[33]{}, password[65]{};
    auto readCredentials = [&](const char* space, const char* ssidKey, const char* passwordKey) {
        nvs_handle_t nvs;
        auto error = nvs_open(space, NVS_READONLY, &nvs);
        if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
        if (error != ESP_OK) return error;
        size_t length = sizeof(ssid);
        error = nvs_get_str(nvs, ssidKey, ssid, &length);
        if (error == ESP_OK && ssid[0]) {
            length = sizeof(password);
            error = nvs_get_str(nvs, passwordKey, password, &length);
        }
        nvs_close(nvs);
        return error == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : error;
    };
    auto error = readCredentials("stackchan_cfg", "wifi_ssid", "wifi_pass");
    if (error == ESP_OK && !ssid[0]) error = readCredentials("wifi", "ssid", "password");
    if (error != ESP_OK) return error;
    if (!ssid[0]) {
        static_assert(sizeof(CONFIG_STACKCHAN_WIFI_SSID) <= sizeof(ssid));
        std::strcpy(ssid, CONFIG_STACKCHAN_WIFI_SSID);
#ifdef CONFIG_STACKCHAN_WIFI_PASSWORD
        static_assert(sizeof(CONFIG_STACKCHAN_WIFI_PASSWORD) <= sizeof(password));
        std::strcpy(password, CONFIG_STACKCHAN_WIFI_PASSWORD);
#endif
    }
    if (!ssid[0]) { state = NetworkState::skipped; return ESP_OK; }
    if ((error = esp_netif_init()) != ESP_OK) return error;
    if ((error = esp_event_loop_create_default()) != ESP_OK) return error;
    if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if ((error = esp_wifi_init(&init)) != ESP_OK) return error;
    static Station station{state};
    esp_timer_create_args_t retry{};
    retry.callback = retryConnection;
    retry.arg = &station;
    retry.name = "wifi-retry";
    if ((error = esp_timer_create(&retry, &station.reconnect)) != ESP_OK) return error;
    if ((error = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, wifiEvent, &station)) != ESP_OK) return error;
    if ((error = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifiEvent, &station)) != ESP_OK) return error;
    wifi_config_t config{};
    std::memcpy(config.sta.ssid, ssid, std::strlen(ssid));
    std::memcpy(config.sta.password, password, std::strlen(password));
    config.sta.failure_retry_cnt = 3;
    if ((error = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return error;
    if ((error = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) return error;
    if ((error = esp_wifi_set_config(WIFI_IF_STA, &config)) != ESP_OK) return error;
    if ((error = esp_wifi_start()) != ESP_OK) return error;
    return esp_wifi_connect();
}
