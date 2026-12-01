#include "main/diagnostic.hpp"

#include <cassert>
#include <vector>

using Op = recovery::Operation;
using Result = recovery::Result;

struct Peer {
    int goal = 800, position = 608, failAfter = 0;
    bool torque = false, identity = true, capsVerified = true;
    // Synthetic units and thresholds; no equipment calibration is assumed.
    int sampleMs = 10, speed = 1, load = 1;
    std::vector<Op> trace;

    bool exchange(Op op, int ticks) {
        trace.push_back(op);
        switch (op) {
        case Op::Identify:
            if (!identity)
                return false;
            break;
        case Op::TorqueOff:
            if (torque)
                return false;
            break;
        case Op::Position:
            if (position != ticks)
                return false;
            break;
        case Op::VerifyLimits:
            if (!capsVerified)
                return false;
            break;
        case Op::StageGoal:
            assert(!torque && ticks == 637);
            goal = ticks;
            break;
        case Op::VerifyGoal:
            if (goal != ticks)
                return false;
            break;
        case Op::Enable:
            assert(goal == 637);
            torque = true;
            break;
        case Op::ObserveBoundedMove:
            assert(torque && goal == ticks);
            for (int elapsed = 0; position < goal; elapsed += sampleMs) {
                if (elapsed + sampleMs > 300 || speed != 1 || load > 1)
                    return false;
                position += speed;
            }
            break;
        case Op::Disable:
            torque = false;
            break;
        case Op::VerifyStopped:
            if (torque || position != 637)
                return false;
            break;
        }
        return static_cast<int>(trace.size()) != failAfter;
    }

    Result run(recovery::Protection protections = {true, true, true}) {
        return recovery::once(protections, [this](Op op, int ticks) { return exchange(op, ticks); });
    }
};

int main() {
    const std::vector<Op> sequence{Op::Identify,  Op::TorqueOff,    Op::Position, Op::VerifyLimits,
                                   Op::StageGoal, Op::VerifyGoal,   Op::Enable,   Op::ObserveBoundedMove,
                                   Op::Disable,   Op::VerifyStopped};
    Peer success;
    assert(success.run() == Result::Finished && success.trace == sequence);
    Peer belowStart;
    belowStart.position = 606;
    belowStart.goal = 800;
    belowStart.torque = false;
    assert(belowStart.run() == Result::Aborted);
    const std::vector<Op> rejectedTrace{Op::Identify, Op::TorqueOff, Op::Position};
    assert(belowStart.trace == rejectedTrace);
    assert(belowStart.position == 606 && belowStart.goal == 800 && !belowStart.torque);

    for (int flags = 0; flags < 7; ++flags) {
        Peer p;
        assert(p.run({bool(flags & 1), bool(flags & 2), bool(flags & 4)}) == Result::Inhibited);
        assert(p.trace.empty());
    }
    for (int fault = 0; fault < 4; ++fault) {
        Peer p;
        p.identity = fault != 0;
        p.torque = fault == 1;
        p.position += fault == 2;
        p.capsVerified = fault != 3;
        assert(p.run() == Result::Aborted && p.goal == 800);
    }
    for (int fault = 0; fault < 3; ++fault) {
        Peer p;
        if (fault == 0)
            p.sampleMs = 11;
        if (fault == 1)
            p.speed = 2;
        if (fault == 2)
            p.load = 2;
        assert(p.run() == Result::Aborted && p.torque);
    }
    for (int n = 1; n <= static_cast<int>(sequence.size()); ++n) {
        Peer p;
        p.failAfter = n;
        assert(p.run() == Result::Aborted && static_cast<int>(p.trace.size()) == n);
        // A lost enable or motion reply leaves the drive active until an independent stop.
        assert(p.torque == (n == 7 || n == 8));
    }
}
