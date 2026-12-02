#include "../geometry.hpp"

#include <cassert>
#include <limits>

using namespace stackchan::robot_io;

int main() {
    auto neutral = goalFor({{0, 0, 0}}, .5);
    assert(neutral && neutral->yaw == 460 && neutral->pitch == 636 && neutral->timeMs == 500);
    auto left = goalFor({{-100, 0, 0}}, 0), right = goalFor({{100, 0, 0}}, 0);
    assert(left->yaw == 51 && right->yaw == 869);
    auto tilted = goalFor({{.1, -.2, 0}}, .125);
    assert(tilted->yaw > neutral->yaw && tilted->pitch > neutral->pitch && tilted->timeMs == 125);
    auto recoveredYaw = radiansFromRaw(tilted->yaw, yawAxis);
    auto recoveredPitch = -radiansFromRaw(tilted->pitch, pitchAxis);
    assert(std::abs(recoveredYaw - .1) < .01 && std::abs(recoveredPitch + .2) < .01);
    assert(!goalFor({{std::numeric_limits<double>::quiet_NaN(), 0, 0}}, .5));
    assert(!goalFor({}, -1) && !goalFor({}, 66));
    for (int i = -3; i <= 15; ++i)
        for (int n = -3; n <= 15; ++n) {
            auto range = ledRange(i, n);
            assert(range.start >= 0 && range.end >= range.start && range.end <= 12);
            if (n <= 0 || i >= 12)
                assert(range.end == range.start);
            if (i >= 0 && i <= 12 && n >= 0 && i + n <= 12)
                assert(range.start == i && range.end == i + n);
        }
}
