#pragma once
#include <cstdint>

namespace stackchan::websocket {
int32_t hostCall(uint32_t operation, uint8_t* data, uint32_t size);
void closeHost();
} // namespace stackchan::websocket
