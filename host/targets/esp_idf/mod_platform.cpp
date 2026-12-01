#include "mod_platform.hpp"
#include "sd_mod_manager.hpp"
#include "stackchan/live_host.hpp"
#include "stackchan_artwork.hpp"
#include "stackchan_beacon.hpp"
#include "stackchan_dnssd.hpp"
#include "stackchan_peer.hpp"
#include "stackchan_preference_ble.hpp"
#include "stackchan_rfid.hpp"
#include "stackchan_stk_ble.hpp"
#include "stackchan_usb_dock.hpp"
#include "stackchan_websocket.hpp"
#include <driver/usb_serial_jtag.h>
#include <esp_rom_sys.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>

void stackchan_wifi_close();
extern "C" int stackchan_wake_call(unsigned, const uint8_t*, unsigned);
ModPlatform espIdfModPlatform() {
    return {[](const char* line, size_t length) {
                if (usb_serial_jtag_is_driver_installed() && usb_serial_jtag_is_connected() &&
                    usb_serial_jtag_write_bytes(line, length, pdMS_TO_TICKS(100)) == int(length))
                    return;
                esp_rom_printf("%s", line);
            },
            [] {
                stackchan::live::releaseHost();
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
            stackchan::live::hostCall,
            [](uint32_t op, const uint8_t* data, uint32_t size) -> int32_t {
                return stackchan_wake_call(op, data, size);
            },
            stackchan::ble::preferenceCall,
            stackchan::sd_mods::call,
            esp_restart};
}
