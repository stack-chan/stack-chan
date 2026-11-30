#pragma once
#include "stackchan/expression.hpp"
#include "../../../../sdk/include/stackchan/balloon_abi.h"
#include <array>
#include <mutex>
#include <cstddef>

namespace stackchan::expression {
struct BalloonLine { uint16_t begin, end; int16_t y; };
struct BalloonLayout {
    std::array<char, SC_BALLOON_MAX_TEXT> text{};
    std::array<BalloonLine, 21> lines{};
    unsigned lineCount = 0;
    int x = 0, y = 0, width = 0, height = 0;
    sc_balloon_tail tail = SC_BALLOON_TOP_LEFT;
};
class BalloonModel {
    mutable std::mutex mutex_;
    BalloonLayout current_;
    uint64_t revision_ = 0;
public:
    bool show(const void* data, size_t size);
    void hide();
    void snapshot(uint64_t& revision, BalloonLayout& destination) const;
};
void drawBalloon(Surface surface, const BalloonLayout& state, Palette colors);
}
