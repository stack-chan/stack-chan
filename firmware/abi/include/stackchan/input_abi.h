#pragma once
#include <stdint.h>

enum sc_input_source { SC_BUTTON=1, SC_TOUCH_PANEL=2, SC_IMU=4 };
enum sc_button_name { SC_BUTTON_A, SC_BUTTON_B, SC_BUTTON_C, SC_BUTTON_POWER };
enum sc_panel_gesture { SC_PRESS, SC_RELEASE, SC_FORWARD_SWIPE, SC_BACKWARD_SWIPE };
enum sc_imu_motion { SC_SHAKE, SC_FALLEN_FORWARD, SC_FALLEN_BACKWARD, SC_FALLEN_LEFT,
                     SC_FALLEN_RIGHT, SC_UPSIDE_DOWN };
struct sc_input_event {
    uint32_t kind, code, ticks;
    int32_t position;
    uint32_t intensity, pressed, has_tap, duration_ms, max_movement;
    int32_t tap_position;
};
struct sc_input_command { uint32_t source, enabled; };
struct sc_input_caps { uint32_t sources, buttons; };
struct sc_panel_sample { uint32_t count; uint8_t channels[12]; };
struct sc_panel_config {
    uint32_t interval_ms, channels, sensitivity_type, sensitivity_level;
};

struct sc_input_counts { uint32_t buttons, panel, imu; };
