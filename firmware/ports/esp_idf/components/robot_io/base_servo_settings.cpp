#include "base_servo_settings.hpp"
#include <stackchan/json_view.hpp>

namespace stackchan::robot_io::servo {
namespace {
std::optional<int> integer(JsonView root, const char* key, int low, int high) {
    int value{};
    if (!root.uniqueAsciiIdentifier(key).integer(value) || value < low || value > high)
        return {};
    return value;
}

Axis calibratedAxis(Axis factory, std::optional<int> zero, std::optional<int> low, std::optional<int> high) {
    if (!zero && !low && !high)
        return factory;
    Axis result = factory;
    result.calibrated = true;
    result.center = zero.value_or(factory.center);
    if (low)
        result.minAngle = std::max(factory.minAngle, *low * 10);
    if (high)
        result.maxAngle = std::min(factory.maxAngle, *high * 10);
    const auto raw = [](int center, int angle) { return center + int(angle * .32); };
    result.minRaw = std::max(raw(factory.center, factory.minAngle), raw(result.center, result.minAngle));
    result.maxRaw = std::min(raw(factory.center, factory.maxAngle), raw(result.center, result.maxAngle));
    if (result.minAngle > result.maxAngle)
        result.maxRaw = result.minRaw - 1;
    return result;
}
} // namespace

BaseAxes parseBaseAxes(std::string_view text) {
    if (text.empty() || text.size() > 768 || text.find('\0') != text.npos)
        return {};
    const auto root = JsonView::parse(text.data(), text.size());
    if (!root.valid())
        return {};
    auto axis = [&](Axis factory, const char* zero, const char* low, const char* high) {
        return calibratedAxis(factory, integer(root, zero, 0, 1023), integer(root, low, -320, 320),
                              integer(root, high, -320, 320));
    };
    return {axis(yawAxis, "yaw_zero", "yaw_min", "yaw_max"),
            axis(pitchAxis, "pitch_zero", "pitch_min", "pitch_max")};
}
} // namespace stackchan::robot_io::servo
