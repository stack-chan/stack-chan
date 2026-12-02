#pragma once
#include "stackchan/expression.hpp"

namespace stackchan::expression {
void drawFaceEye(Surface, int cx, int cy, int radius, bool left, Emotion, float open, EyeGaze,
                 uint16_t color);
void drawRectMouth(Surface, int cx, int cy, float open, int minWidth, int maxWidth, int minHeight,
                   int maxHeight, uint16_t color);
} // namespace stackchan::expression
