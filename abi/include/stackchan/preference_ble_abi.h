#pragma once
#include <stdint.h>
enum { SC_PREF_BLE_OPEN = 520, SC_PREF_BLE_POLL, SC_PREF_BLE_CLOSE };
enum { SC_PREF_LANGUAGE_CHANGED = 1, SC_PREF_VOLUME_CHANGED = 2, SC_PREF_TIMEZONE_CHANGED = 4 };
struct sc_pref_ble_status {
    uint32_t connected, changes;
};
