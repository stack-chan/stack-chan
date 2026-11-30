#pragma once
#include "stackchan/expression.hpp"
#include "stackchan/usb_audio_wire.hpp"
#include <algorithm>

namespace stackchan::usb {
extern const uint8_t taskIndicator[] asm("_binary_task_indicator_bin_start");

namespace badge {
constexpr uint16_t background = 0x2125;
template <class Pixel> void draw(expression::Surface s, int left, Pixel pixel) {
    for (int y = std::max(s.originY, 8); y < std::min(s.originY + s.height, 36); ++y)
        for (int x = std::max(s.originX, left); x < std::min(s.originX + s.width, left + 28); ++x)
            s.pixels[(y - s.originY) * s.stride + x - s.originX] = pixel(x - left - 6, y - 14);
}
inline uint16_t spinner(const uint8_t* atlas, int variant, uint16_t color, int x, int y) {
    if (x < 0 || x >= 16 || y < 0 || y >= 16)
        return background;
    unsigned alpha = atlas[y * 64 + variant * 16 + x] >> 4;
    unsigned blend = (alpha << 1) | (alpha >> 3);
    auto mix = [blend](unsigned bg, unsigned fg) { return (bg * (31 - blend) + fg * blend + 15) / 31; };
    return uint16_t(mix(4, color >> 11) << 11 | mix(9, (color >> 5) & 63) << 5 | mix(5, color & 31));
}
constexpr uint16_t microphone[2][16] = {{0, 0x3c0, 0x7e0, 0x7e0, 0x7e0, 0x7e0, 0x17e8, 0x17e8, 0x17e8, 0x17e8,
                                         0x13c8, 0x810, 0x7e0, 0x180, 0x7e0, 0},
                                        {0, 0x23c0, 0x17e0, 0xfe0, 0x7e0, 0x3e0, 0x15e8, 0x16e8, 0x1768,
                                         0x17a8, 0x13d8, 0x808, 0x7e4, 0x180, 0x7e0, 0}};
} // namespace badge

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
        badge::draw(s, 252, [&](int x, int y) { return badge::spinner(atlas, variant, 0x45fd, x, y); });
    }
};

class StatusBadge {
    MediaStatus status_{MediaStatus::idle};
    uint32_t start_{};
    bool spinning() const {
        return status_ == MediaStatus::recognizing || status_ == MediaStatus::connecting;
    }

  public:
    void update(MediaStatus status, uint32_t now) {
        if (status != status_) {
            status_ = status;
            start_ = now;
        }
    }
    int frame(uint32_t now) const {
        if (status_ == MediaStatus::idle)
            return -1;
        return spinning() ? int((now - start_) / 250 % 4) : 0;
    }
    void draw(expression::Surface s, uint32_t now, const uint8_t* atlas = taskIndicator) const {
        const int variant = frame(now);
        if (variant < 0)
            return;
        badge::draw(s, 284, [&](int x, int y) -> uint16_t {
            if (spinning())
                return badge::spinner(atlas, variant, status_ == MediaStatus::connecting ? 0xfd80 : 0xffff, x,
                                      y);
            if (status_ == MediaStatus::error)
                return x == 7 && ((y >= 3 && y <= 8) || y == 11) ? 0xfa8a : badge::background;
            if (x >= 0 && x < 16 && y >= 0 && y < 16 &&
                (badge::microphone[status_ == MediaStatus::speaking][y] & (1u << x)))
                return 0xffff;
            return badge::background;
        });
    }
};
} // namespace stackchan::usb
