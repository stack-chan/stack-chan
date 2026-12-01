#include "../../../main/input_gestures.hpp"
#include <iostream>
#include <string>

int main() {
    stackchan::input::PanelRecognizer panel;
    stackchan::input::MotionRecognizer imu;
    std::string source;
    uint32_t ticks;
    double x, y, z;
    while (std::cin >> source >> ticks >> x >> y >> z) {
        sc_input_event event{};
        if (source == "panel") {
            sc_panel_sample sample{3, {uint8_t(x), uint8_t(y), uint8_t(z)}};
            event = panel.update(sample, ticks);
        } else if (source == "imu") {
            event = imu.update(x, y, z, ticks);
        } else
            return 1;
        if (event.kind)
            std::cout << event.ticks << ' ' << event.kind << ' ' << event.code << ' ' << event.has_tap << ' '
                      << event.duration_ms << ' ' << event.max_movement << ' ' << event.tap_position << ' '
                      << event.position << ' ' << event.intensity << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
