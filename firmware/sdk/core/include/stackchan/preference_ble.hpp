#pragma once
#include "mod.hpp"
#include "stackchan/preference_ble_abi.h"
namespace stackchan::preferenceBle {
inline Status open() { return detail::call(SC_PREF_BLE_OPEN); }
inline Result<sc_pref_ble_status> poll() { return detail::read<sc_pref_ble_status>(SC_PREF_BLE_POLL); }
inline Status close() { return detail::call(SC_PREF_BLE_CLOSE); }
}
