#pragma once
#include <cstdint>

namespace recovery {
// Units are raw encoder ticks. All transport operations address pitch only.
// Evidence and the motion backend exist only in the PC fixture.
struct Protection {
    bool driveInhibitedAtBoot, yawIsolated, independentStop;
};
enum class Operation : std::uint8_t {
    Identify,
    TorqueOff,
    Position,
    VerifyLimits,
    StageGoal,
    VerifyGoal,
    Enable,
    ObserveBoundedMove,
    Disable,
    VerifyStopped
};
enum class Result : std::uint8_t { Inhibited, Aborted, Finished };

template <class PitchPeer> Result once(Protection protection, PitchPeer exchange) {
    if (!protection.driveInhibitedAtBoot || !protection.yawIsolated || !protection.independentStop)
        return Result::Inhibited;
    using Op = Operation;
    struct Step {
        Op operation;
        int ticks;
    };
    constexpr Step steps[] = {
        {Op::Identify, 0},    {Op::TorqueOff, 0},    {Op::Position, 608}, {Op::VerifyLimits, 0},
        {Op::StageGoal, 637}, {Op::VerifyGoal, 637}, {Op::Enable, 0},     {Op::ObserveBoundedMove, 637},
        {Op::Disable, 0},     {Op::VerifyStopped, 0}};
    for (const auto& step : steps) {
        if (!exchange(step.operation, step.ticks))
            return Result::Aborted;
    }
    return Result::Finished;
}
} // namespace recovery
