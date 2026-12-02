#pragma once
#include <cstdint>
namespace stackchan::dnssd {
int32_t hostCall(uint32_t, uint8_t*, uint32_t);
void poll();
bool active();
void closeHost();
} // namespace stackchan::dnssd
