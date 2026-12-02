#pragma once
#include "mod.hpp"
#include "stackchan/wifi_setup_abi.h"
namespace stackchan {
struct WifiSetup {
    uint32_t id{};
    static Result<WifiSetup> open() {
        return detail::read<uint32_t>(SC_WIFI_OPEN).map([](uint32_t handle) { return WifiSetup{handle}; });
    }
    Result<sc_wifi_status> status() const {
        sc_wifi_status s{};
        s.handle = id;
        return detail::call(SC_WIFI_READ, &s, sizeof(s)).map([&](Unit) { return s; });
    }
    Result<sc_wifi_row> row(uint32_t revision, unsigned index) const {
        sc_wifi_row r{};
        r.handle = id;
        r.revision = revision;
        r.index = index;
        return detail::call(SC_WIFI_ROW, &r, sizeof(r)).map([&](Unit) { return r; });
    }
    Status scan() const { return action(SC_WIFI_SCAN); }
    Status cancel() const { return action(SC_WIFI_CANCEL); }
    Status close() const { return action(SC_WIFI_CLOSE); }
    Status clearAndBoot() const { return action(SC_WIFI_OFFLINE); }
    Status connect(uint32_t revision, unsigned index, WidgetHandle keyboard = {}) const {
        sc_wifi_connect r{id, revision, index, keyboard.session, keyboard.id, 0};
        return detail::call(SC_WIFI_CONNECT, &r, sizeof(r));
    }

  private:
    Status action(uint32_t op) const {
        auto handle = id;
        return detail::call(op, &handle, sizeof(handle));
    }
};
} // namespace stackchan
