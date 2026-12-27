#pragma once
#include <cstddef>
#include <cstdint>

namespace stackchan::board {
// Callers hold i2cBus() across a device transaction.
int internalI2cPort();
bool readRegister(uint8_t address, uint8_t reg, uint8_t* data, size_t length, uint32_t hz = 400000);
bool writeRegister(uint8_t address, uint8_t reg, const uint8_t* data, size_t length, uint32_t hz = 400000);
bool writeRegister8(uint8_t address, uint8_t reg, uint8_t value, uint32_t hz = 400000);
bool groveRead(uint8_t address, uint8_t* data, size_t length);
bool groveWrite(uint8_t address, const uint8_t* data, size_t length);
} // namespace stackchan::board
