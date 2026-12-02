#pragma once
#include <cstdint>

namespace stackchan::ble {
void setPreferenceBoard(bool m5Base);
int32_t preferenceCall(uint32_t, uint8_t*, uint32_t);
void closePreferences();
}
