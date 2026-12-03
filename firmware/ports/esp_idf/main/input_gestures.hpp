#pragma once
#include "input/gestures.h"
#include "stackchan/mod_abi.h"

namespace stackchan::input {
class PanelRecognizer {
    sc_panel_state state_{};

  public:
    PanelRecognizer() { sc_panel_init(&state_, nullptr); }
    void reset() { sc_panel_reset(&state_); }
    sc_input_event update(const sc_panel_sample& sample, uint32_t ticks) {
        const int32_t left = sample.count > 0 ? sample.channels[0] : 0;
        const int32_t center = sample.count > 1 ? sample.channels[1] : 0;
        const int32_t right = sample.count > 2 ? sample.channels[2] : 0;
        const sc_panel_event ev = sc_panel_update(&state_, left, center, right, ticks);
        if (ev.code == SC_PANEL_EVENT_NONE)
            return {};
        sc_input_event out{};
        out.kind = SC_TOUCH_PANEL;
        out.ticks = ticks;
        out.position = ev.position;
        out.intensity = ev.intensity;
        switch (ev.code) {
        case SC_PANEL_EVENT_PRESS:
            out.code = SC_PRESS;
            break;
        case SC_PANEL_EVENT_RELEASE:
            out.code = SC_RELEASE;
            if (ev.is_tap) {
                out.has_tap = 1;
                out.duration_ms = ev.tap_duration_ms;
                out.max_movement = ev.tap_max_movement;
                out.tap_position = ev.tap_position;
            }
            break;
        case SC_PANEL_EVENT_FORWARD_SWIPE:
            out.code = SC_FORWARD_SWIPE;
            break;
        case SC_PANEL_EVENT_BACKWARD_SWIPE:
            out.code = SC_BACKWARD_SWIPE;
            break;
        default:
            return {};
        }
        return out;
    }
};

class MotionRecognizer {
    sc_imu_state state_{};

  public:
    MotionRecognizer() { sc_imu_init(&state_, nullptr); }
    void reset() { sc_imu_reset(&state_); }
    sc_input_event update(float x, float y, float z, uint32_t ticks) {
        const uint32_t code = sc_imu_update(&state_, 1, x, y, z, 0, 0.0f, 0.0f, 0.0f, ticks);
        if (code == SC_IMU_EVENT_NONE)
            return {};
        sc_input_event out{};
        out.kind = SC_IMU;
        out.ticks = ticks;
        switch (code) {
        case SC_IMU_EVENT_SHAKE:
            out.code = SC_SHAKE;
            break;
        case SC_IMU_EVENT_FALLEN_FORWARD:
            out.code = SC_FALLEN_FORWARD;
            break;
        case SC_IMU_EVENT_FALLEN_BACKWARD:
            out.code = SC_FALLEN_BACKWARD;
            break;
        case SC_IMU_EVENT_FALLEN_LEFT:
            out.code = SC_FALLEN_LEFT;
            break;
        case SC_IMU_EVENT_FALLEN_RIGHT:
            out.code = SC_FALLEN_RIGHT;
            break;
        case SC_IMU_EVENT_UPSIDE_DOWN:
            out.code = SC_UPSIDE_DOWN;
            break;
        default:
            return {};
        }
        return out;
    }
};
} // namespace stackchan::input
