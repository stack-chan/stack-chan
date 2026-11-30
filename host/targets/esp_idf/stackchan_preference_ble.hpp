#pragma once
#include <cstdint>

namespace stackchan::ble {
int32_t preferenceCall(uint32_t, uint8_t*, uint32_t);
void closePreferences();
}
