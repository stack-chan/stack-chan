#include "../../../ports/esp_idf/main/input_gestures.hpp"
#include <cassert>

using namespace stackchan::input;

int main() {
    PanelRecognizer panel;
    sc_panel_sample off{3,{}}, back{3,{3,0,0}}, center{3,{0,2,0}}, front{3,{0,0,3}};
    const auto press = panel.update(back, 100);
    assert(press.kind == SC_TOUCH_PANEL && press.code == SC_PRESS && press.position == -100 && press.intensity == 3);
    assert(!panel.update(back, 170).kind);
    auto release = panel.update(off, 240);
    assert(release.code == SC_RELEASE && release.has_tap && release.tap_position == -100 &&
           release.duration_ms == 140 && !release.position && !release.intensity);
    panel.update(back, 500);
    assert(panel.update(front, 540).code == SC_FORWARD_SWIPE);
    assert(!panel.update(center, 570).kind);
    assert(!panel.update(off, 600).has_tap);
    panel.update(front, 800);
    assert(panel.update(back, 840).code == SC_BACKWARD_SWIPE);
    panel.update(off, 900);
    panel.update(center, 1000);
    assert(!panel.update(off, 1301).has_tap);
    panel.update(center, UINT32_MAX - 60);
    assert(panel.update(off, 9).duration_ms == 70);

    MotionRecognizer imu;
    const int8_t poses[][3] = {{0,0,-1},{0,0,1},{1,0,0},{-1,0,0},{0,-1,0}};
    const unsigned codes[]{SC_FALLEN_FORWARD,SC_FALLEN_BACKWARD,SC_FALLEN_LEFT,SC_FALLEN_RIGHT,SC_UPSIDE_DOWN};
    uint32_t ticks = 0;
    for (unsigned i = 0; i < 5; ++i) {
        auto detect = [&] { return imu.update(9.8f*poses[i][0],9.8f*poses[i][1],9.8f*poses[i][2],++ticks); };
        assert(!detect().kind && !detect().kind);
        const auto stable = detect();
        assert(stable.kind == SC_IMU && stable.code == codes[i]);
        assert(!detect().kind);
    }
    imu = {};
    assert(!imu.update(0, 9, 0, 0).kind);
    for (unsigned i=1; i<10; ++i) assert(!imu.update(0, i%2 ? 14 : 9, 0, i*100).kind);
    auto shake = imu.update(0,9,0,1000);
    assert(shake.kind == SC_IMU && shake.code == SC_SHAKE);
    for (unsigned i=11;i<25;++i) assert(!imu.update(0,i%2 ? 14 : 9,0,i*100).kind);
    assert(imu.update(0,14,0,2500).kind == SC_IMU);
}
