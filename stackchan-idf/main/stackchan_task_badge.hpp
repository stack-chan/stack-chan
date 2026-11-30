#pragma once
#include "stackchan/expression.hpp"
#include <algorithm>

namespace stackchan::usb {
extern const uint8_t taskIndicator[] asm("_binary_task_indicator_bin_start");

class TaskBadge {
    bool visible_{};
    uint32_t start_{};

  public:
    void update(bool running, uint32_t now) {
        if (running && !visible_)
            start_ = now;
        visible_ = running;
    }
    int frame(uint32_t now) const { return visible_ ? int((now - start_) / 250 % 4) : -1; }
    void draw(expression::Surface s, uint32_t now, const uint8_t* atlas = taskIndicator) const {
        if (!visible_)
            return;
        const auto variant = frame(now);
        for (int y = std::max(s.originY, 8); y < std::min(s.originY + s.height, 36); ++y) {
            for (int x = std::max(s.originX, 252); x < std::min(s.originX + s.width, 280); ++x) {
                int ix = x - 258, iy = y - 14;
                unsigned a =
                    ix >= 0 && ix < 16 && iy >= 0 && iy < 16 ? atlas[iy * 64 + variant * 16 + ix] >> 4 : 0;
                unsigned blend = (a << 1) | (a >> 3);
                auto mix = [blend](unsigned bg, unsigned fg) {
                    return (bg * (31 - blend) + fg * blend + 15) / 31;
                };
                s.pixels[(y - s.originY) * s.stride + x - s.originX] =
                    uint16_t(mix(4, 8) << 11 | mix(9, 47) << 5 | mix(5, 29));
            }
        }
    }
};
} // namespace stackchan::usb
