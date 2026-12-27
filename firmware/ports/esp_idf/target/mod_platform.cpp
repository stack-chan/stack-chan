#include "mod_platform.hpp"
#include "sd_mod_manager.hpp"
#ifdef STACKCHAN_HAS_LIVE_PEER
#include "stackchan/live_host.hpp"
#endif
#include "stackchan_artwork.hpp"
#include "stackchan_beacon.hpp"
#include "stackchan_dnssd.hpp"
#include "stackchan_peer.hpp"
#include "stackchan_preference_ble.hpp"
#include "stackchan_rfid.hpp"
#include "stackchan_stk_ble.hpp"
#include "stackchan_units.hpp"
#include "stackchan_usb_dock.hpp"
#include "stackchan_websocket.hpp"
#include <driver/usb_serial_jtag.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_crc.h>
#include <esp_rom_sys.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <new>

int32_t stackchan_wifi_call(uint32_t, uint8_t*, uint32_t, const char*, size_t);
void stackchan_wifi_close();
int32_t stackchan_preference_call(uint32_t, uint8_t*, uint32_t);
#ifdef STACKCHAN_HAS_WAKENET
extern "C" int stackchan_wake_call(unsigned, const uint8_t*, unsigned);
#endif

ModPlatform espIdfModPlatform() {
    return {
        [](const char* line, size_t length) {
            if (usb_serial_jtag_is_driver_installed() && usb_serial_jtag_is_connected() &&
                usb_serial_jtag_write_bytes(line, length, pdMS_TO_TICKS(100)) == int(length))
                return;
            esp_rom_printf("%s", line);
        },
        [] {
#ifdef STACKCHAN_HAS_LIVE_PEER
            stackchan::live::releaseHost();
#endif
            stackchan::usb::closeDock();
            stackchan::sd_mods::close();
            stackchan::thumbnail::close();
            stackchan::rfid::close();
            stackchan::dnssd::closeHost();
            stackchan::ble::closeBeacon();
            stackchan::ble::closeStk();
            stackchan::ble::closePreferences();
            stackchan::websocket::closeHost();
            stackchan::peer::hostClose();
            stackchan_wifi_close();
        },
        stackchan::thumbnail::call,
        stackchan::peer::hostCall,
        [] { return !stackchan::peer::hostOpen()   ? -1
                    : stackchan::peer::hostReady() ? 0
                                                   : 25; },
        stackchan::dnssd::hostCall,
        stackchan::dnssd::active,
        stackchan::dnssd::poll,
        stackchan::ble::beaconCall,
        stackchan::rfid::operation,
        [](ModServer& server, uint32_t op, uint8_t* data, uint32_t size) {
            return server.call(op, data, size);
        },
        [](ModServer& server) { server.close(); },
        stackchan::websocket::hostCall,
        stackchan::ble::stkCall,
#ifdef STACKCHAN_HAS_LIVE_PEER
        stackchan::live::hostCall,
#else
        nullptr,
#endif
#ifdef STACKCHAN_HAS_WAKENET
        [](uint32_t op, const uint8_t* data, uint32_t size) -> int32_t {
            return stackchan_wake_call(op, data, size);
        },
#else
        nullptr,
#endif
        stackchan::ble::preferenceCall,
        stackchan::sd_mods::call,
        esp_restart,
        stackchan_wifi_call,
        stackchan_wifi_close,
        stackchan_preference_call,
        stackchan::usb::approvalTap,
        stackchan::usb::closeDock,
        stackchan::usb::remoteCall,
        stackchan::usb::startDock,
        stackchan::usb::pollDock,
        stackchan::unit::sampleTemperature,
        [](int level, const char* tag, const char* line) {
            if (level == 0)
                ESP_LOGE(tag, "%s", line);
            else if (level == 1)
                ESP_LOGW(tag, "%s", line);
            else
                ESP_LOGI(tag, "%s", line);
        },
        []() -> unsigned { return uxTaskGetStackHighWaterMark(nullptr); },
        [](size_t bytes) -> void* { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); },
        [](void* ptr) { heap_caps_free(ptr); },
        esp_rom_crc32_le,
        [](void (*run)(void*), void* argument) {
            struct Work {
                void (*run)(void*);
                void* argument;
            };
            auto job = new (std::nothrow) Work{run, argument};
            if (!job)
                return false;
            if (xTaskCreate(
                    [](void* opaque) {
                        auto work = static_cast<Work*>(opaque);
                        const auto task = *work;
                        delete work;
                        task.run(task.argument);
                        vTaskDelete(nullptr);
                    },
                    "mod-audio", 8192, job, 2, nullptr) == pdPASS)
                return true;
            delete job;
            return false;
        },
    };
}
