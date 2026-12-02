#pragma once
#include <cstddef>
#include <cstdint>
namespace stackchan::peer {
int32_t hostCall(uint32_t op, uint8_t* bytes, uint32_t size);
bool hostOpen();
bool hostReady();
void hostClose();
} // namespace stackchan::peer
