#include "stackchan/dynamixel.hpp"

namespace {
using namespace stackchan;
using servos::Dynamixel;
constexpr Dynamixel pan{1}, tilt{2};
int32_t goalPan = 2048, goalTilt = 2048;
uint32_t randomState = 1;
unsigned count{};
bool running{}, led = true;

int32_t nextGoal(unsigned halfRange) {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return int32_t((uint64_t(randomState) * (2 * halfRange)) >> 32) - int32_t(halfRange);
}
Status current(const Dynamixel& servo, int32_t goal, double gain, int16_t limit) {
    auto read = servo.readPresentPosition();
    if (read.isErr())
        return Status::ok({});
    double distance = double(goal) - read.value();
    double value = (distance < 0 ? -distance : distance) * gain;
    return servo.setGoalCurrent(value < limit ? int16_t(value) : limit);
}
Status launch() {
    auto start = pan.setOperatingMode(5);
    if (start.isErr() && start.error() == SC_UNAVAILABLE)
        return Status::ok({});
    return start.andThen([](Unit) { return tilt.setOperatingMode(5); })
        .andThen([](Unit) { return pan.setProfileAcceleration(20); })
        .andThen([](Unit) { return pan.setProfileVelocity(100); })
        .andThen([](Unit) { return tilt.setProfileVelocity(20); })
        .andThen([](Unit) { return pan.setTorque(true); })
        .andThen([](Unit) { return tilt.setTorque(true); })
        .andThen([](Unit) { return pan.setGoalPosition(0); })
        .andThen([](Unit) { return tilt.setGoalPosition(0); })
        .map([](Unit) {
            running = true;
            return Unit{};
        });
}
Status setup(StackchanContext& ctx) {
    if (!running)
        return Status::ok({});
    auto frame = ctx.ui.renderedFrames();
    if (frame.isOk())
        randomState |= frame.value();
    return ctx.lifecycle.schedule(1000);
}
Status tick(StackchanContext& ctx) {
    auto scheduled = ctx.lifecycle.schedule(1000);
    if (scheduled.isErr())
        return scheduled;
    if (pan.setLED(led).isErr() || tilt.setLED(!led).isErr())
        return scheduled;
    led = !led;
    if (++count == 3) {
        count = 0;
        goalPan = nextGoal(512);
        goalTilt = nextGoal(256);
        if (pan.setGoalPosition(goalPan).isErr() || tilt.setGoalPosition(goalTilt).isErr())
            return scheduled;
    }
    pan.readPresentVelocity();
    if (current(pan, goalPan, .1, 80).isOk())
        current(tilt, goalTilt, .3, 100);
    return scheduled;
}
constexpr Mod mod{.onLaunch = launch, .onContextCreated = setup, .onTimer = tick};
} // namespace
STACKCHAN_MOD(mod)
