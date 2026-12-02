#pragma once
#include <cstdint>
namespace stackchan::ble {
int32_t stkCall(uint32_t op, uint8_t*, uint32_t);
void closeStk();
} // namespace stackchan::ble
