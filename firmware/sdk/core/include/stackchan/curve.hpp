#pragma once
#include <stdint.h>

namespace stackchan {
// NOLINTNEXTLINE(performance-enum-size)
enum class Curve : uint16_t { step, linear, quadEaseOut, cosineInOut, native };
} // namespace stackchan
