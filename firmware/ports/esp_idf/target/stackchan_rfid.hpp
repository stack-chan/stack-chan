#pragma once
#include <cstdint>
namespace stackchan::rfid {
int32_t operation(uint32_t op, uint8_t* data, uint32_t size);
void close();
} // namespace stackchan::rfid
