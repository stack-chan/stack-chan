#pragma once
#include "stackchan/mod_abi.h"
#include "stackchan/robot_io.hpp"
#include "stackchan/scservo_abi.h"

namespace stackchan {
inline sc_status scsCalibration(robot_io::ServoMaintenance& maintenance, sc_scs_request request,
                                double (&values)[4]) {
    using Action = robot_io::ScsAction;
    if (request.axis > 1 || request.action > SC_SCS_CLOCK)
        return SC_INVALID;
    if (request.action == SC_SCS_CLOCK)
        return SC_OK;
    const auto execute = [&](Action action, unsigned axis, double& angle) {
        const auto ok = maintenance.scsCalibrate(action, axis, angle);
        return !ok ? SC_UNAVAILABLE : *ok ? SC_OK : SC_IO;
    };
    if (request.action == SC_SCS_POLL) {
        for (unsigned i = 0; i < 4; ++i) {
            auto result = execute(i < 2 ? Action::angle : Action::offset, i % 2, values[i]);
            if (result != SC_OK)
                return result;
        }
        return SC_OK;
    }
    constexpr Action actions[]{Action::zero, Action::capture, Action::center, Action::release};
    return execute(actions[request.action], request.axis, values[0]);
}
} // namespace stackchan
