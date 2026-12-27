#pragma once
#include <cstdint>
namespace stackchan::ble {
int32_t beaconCall(uint32_t, uint8_t*, uint32_t);
bool closeBeacon();
} // namespace stackchan::ble
