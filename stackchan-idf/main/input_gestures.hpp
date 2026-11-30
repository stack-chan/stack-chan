#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <algorithm>
#include <cmath>

namespace stackchan::input {
class PanelRecognizer {
    bool touched_{}, swiped_{};
    int initial_{}, maxMovement_{};
    uint32_t began_{};
public:
    sc_input_event update(const sc_panel_sample& sample, uint32_t ticks) {
        const int left = sample.count > 0 ? sample.channels[0] : 0;
        const int center = sample.count > 1 ? sample.channels[1] : 0;
        const int right = sample.count > 2 ? sample.channels[2] : 0;
        const int total = left + center + right;
        const int position = total ? 100 * (right - left) / total : 0;
        sc_input_event event{};
        event.kind = SC_TOUCH_PANEL;
        event.ticks = ticks;
        event.position = position;
        event.intensity = std::max({left, center, right});
        if (!touched_ && total) {
            touched_ = true;
            swiped_ = false;
            began_ = ticks;
            initial_ = position;
            maxMovement_ = 0;
            event.code = SC_PRESS;
        } else if (touched_ && !total) {
            touched_ = false;
            event.code = SC_RELEASE;
            const uint32_t duration = ticks - began_;
            if (!swiped_ && duration <= 300 && maxMovement_ <= 15) {
                event.has_tap = 1;
                event.duration_ms = duration;
                event.max_movement = maxMovement_;
                event.tap_position = initial_;
            }
        } else if (touched_ && !swiped_) {
            const int delta = position - initial_;
            maxMovement_ = std::max(maxMovement_, std::abs(delta));
            if (std::abs(delta) <= 60) return {};
            swiped_ = true;
            event.code = delta > 0 ? SC_FORWARD_SWIPE : SC_BACKWARD_SWIPE;
        } else return {};
        return event;
    }
};

class MotionRecognizer {
    enum { unknown = 8, upright };
    int candidate_{unknown}, current_{unknown}, stable_{}, moving_{};
    bool previousSet_{}, shaken_{};
    float previous_{};
    uint32_t shakeAt_{};
public:
    sc_input_event update(float x, float y, float z, uint32_t ticks) {
        const float magnitude = std::sqrt(x*x + y*y + z*z);
        const bool moving = previousSet_ && std::abs(previous_ - magnitude) >= 1.2f;
        previousSet_ = true;
        previous_ = magnitude;
        moving_ = moving ? std::min(10, moving_ + 1) : 0;
        sc_input_event event{};
        event.kind = SC_IMU;
        event.ticks = ticks;
        if (moving_ >= 10 && (!shaken_ || ticks - shakeAt_ >= 1500)) {
            shaken_ = true;
            shakeAt_ = ticks;
            moving_ = 0;
            event.code = SC_SHAKE;
            return event;
        }
        int posture = unknown;
        const float threshold = magnitude * .75f;
        if (magnitude > 0) {
            if (y >= threshold) posture = upright;
            else if (y <= -threshold) posture = SC_UPSIDE_DOWN;
            else if (std::abs(x) >= std::abs(z) && std::abs(x) >= threshold)
                posture = x >= 0 ? SC_FALLEN_LEFT : SC_FALLEN_RIGHT;
            else if (std::abs(z) >= threshold) posture = z < 0 ? SC_FALLEN_FORWARD : SC_FALLEN_BACKWARD;
        }
        if (candidate_ != posture) { candidate_ = posture; stable_ = 0; }
        stable_ = std::min(3, stable_ + 1);
        if (current_ == posture || stable_ < 3) return {};
        current_ = posture;
        if (posture == unknown || posture == upright) return {};
        event.code = posture;
        return event;
    }
};
}
