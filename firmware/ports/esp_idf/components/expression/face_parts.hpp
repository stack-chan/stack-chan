#pragma once
#include "stackchan/expression.hpp"

namespace stackchan::expression {
HandPairState sampleHands(std::string_view name, uint32_t elapsedMs);
int handSprite(const HandState& pose, bool left);
void drawHandSprite(Surface, int sprite, int x, int y, Palette);
EffectRect mouthBounds(int cx, int cy, float open, int minWidth, int maxWidth, int minHeight, int maxHeight);
void drawFaceEye(Surface, int cx, int cy, int radius, bool left, Emotion, float open, EyeGaze,
                 uint16_t color);
void drawRectMouth(Surface, int cx, int cy, float open, int minWidth, int maxWidth, int minHeight,
                   int maxHeight, uint16_t color);
} // namespace stackchan::expression
