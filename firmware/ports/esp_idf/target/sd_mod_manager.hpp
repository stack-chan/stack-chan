#pragma once
#include <cstdint>

namespace stackchan::sd_mods {
int32_t call(uint32_t op, uint8_t* data, uint32_t size, unsigned activeSlot, uint32_t generation);
void close();
} // namespace stackchan::sd_mods
