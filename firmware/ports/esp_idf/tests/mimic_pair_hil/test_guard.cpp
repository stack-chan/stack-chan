#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <vector>
template <typename... A> void ESP_LOGI(A&&...) {
}
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(int) {
}
namespace scs_servo {
constexpr int kYawId = 1, kPitchId = 2;
}
struct Axis {
    int lo, hi;
};
int rawPosition(int side, Axis axis) {
    return side < 0 ? axis.lo : axis.hi;
}
struct FakeServo {
    int raw{}, target{}, offset{}, stages{}, on{}, off{}, reads{};
    bool enabled{}, respond = true, goalAck = true, stalled{};
    std::optional<int> read_present_position() {
        ++reads;
        if (!respond)
            return {};
        return enabled && !stalled ? target + offset : raw;
    }
    bool write_goal_position(int next, int ms, int) {
        assert(ms == 100 || ms == 250);
        ++stages;
        target = next;
        return goalAck;
    }
};
struct Rig {
    struct {
        Axis yaw{51, 869}, pitch{636, 892};
    } axes_;
    struct Target {
        int yaw = 464, pitch = 642, timeMs = 100;
    };
    FakeServo yaw_{460}, pitch_{640};
    bool powered_ = true, enableAck = true;
    bool power(bool state) {
        assert(!state);
        return true;
    }
    bool torque(FakeServo& s, int, bool on) {
        s.enabled = on;
        if (on)
            ++s.on;
        else
            ++s.off;
        return !on || enableAck;
    }
    bool run(Target target) {
        auto* goal = &target;
#include "measure.inc"
        return written;
    }
};
int main() {
    Rig good;
    assert(good.run({}) && !good.powered_ && good.yaw_.target == 460);
    Rig aligned;
    aligned.yaw_.raw = 434;
    aligned.pitch_.raw = 744;
    assert(aligned.run({410, 636, 100}) && aligned.pitch_.target == 744 && aligned.yaw_.target == 434);
    for (int failure = 0; failure < 7; ++failure) {
        Rig bad;
        Rig::Target goal;
        if (failure == 0)
            bad.pitch_.raw = 608;
        if (failure == 1)
            goal.yaw = 870;
        if (failure == 2)
            goal.pitch = 635;
        if (failure == 3)
            bad.pitch_.respond = false;
        if (failure == 4)
            bad.yaw_.offset = 500;
        if (failure == 5)
            bad.pitch_.goalAck = false;
        if (failure == 6)
            bad.enableAck = false;
        assert(!bad.run(goal) && !bad.powered_ && !bad.yaw_.enabled && !bad.pitch_.enabled);
        if (failure < 4)
            assert(!bad.yaw_.on && !bad.pitch_.on && !bad.yaw_.stages && !bad.pitch_.stages);
    }
    Rig stalled;
    stalled.pitch_.stalled = true;
    assert(!stalled.run({410, 740, 100}) && !stalled.powered_ && stalled.pitch_.stages == 1);
}
