#pragma once
#include <cstdint>
namespace stackchan::live {
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size);
void releaseHost();
} // namespace stackchan::live
