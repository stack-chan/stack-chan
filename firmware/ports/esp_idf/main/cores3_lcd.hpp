#pragma once

#include "stackchan/expression.hpp"

namespace stackchan::lcd {
// Render task only, with board::peripheralBus() locked.
void begin();
void write(expression::Surface band);
} // namespace stackchan::lcd
