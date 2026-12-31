#pragma once
#include "mod.hpp"
#include "stackchan/boot_wifi_abi.h"

namespace stackchan {
// Assign to Mod::onLaunch. The host finishes setup before onContextCreated.
inline Status useHostStartup() {
    return detail::call(SC_HOST_STARTUP);
}
inline Result<bool> startupOffline() {
    return detail::read<uint32_t>(SC_HOST_STARTUP).map([](uint32_t value) { return value != 0; });
}
inline Status restartFrom(MainScreenHandle view) {
    return detail::write(SC_STARTUP_RESTART, view.session);
}
struct BootWifi {
    uint32_t id{};
    static Result<BootWifi> open() {
        return detail::read<uint32_t>(SC_BOOT_WIFI_OPEN).map([](uint32_t id) { return BootWifi{id}; });
    }
    Status poll(sc_boot_wifi_status& status) const {
        status.handle = id;
        return detail::call(SC_BOOT_WIFI_READ, &status, sizeof(status));
    }
    Status retry() const {
        auto token = id;
        return detail::call(SC_BOOT_WIFI_RETRY, &token, sizeof(token));
    }
    Status offline() const {
        auto token = id;
        return detail::call(SC_BOOT_WIFI_OFFLINE, &token, sizeof(token));
    }
    void close() {
        if (id) {
            detail::call(SC_BOOT_WIFI_CLOSE, &id, sizeof(id));
            id = 0;
        }
    }
};
} // namespace stackchan
