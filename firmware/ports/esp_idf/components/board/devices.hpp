#pragma once

#include <cstdint>

namespace stackchan::board {
bool beginPower();
bool beginIna226();
bool beginBmi270();
bool readPy32Version(uint8_t& version);
bool disableServosAtBoot();
} // namespace stackchan::board
