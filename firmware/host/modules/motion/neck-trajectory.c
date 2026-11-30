#include "../../../../core/motion/neck_trajectory.h"
#include "xs.h"

void xs_neck_target_rad(xsMachine* the) {
    const double from = xsToNumber(xsArg(0));
    const double goal = xsToNumber(xsArg(1));
    const double elapsed = xsToNumber(xsArg(2));
    const double duration = xsToNumber(xsArg(3));
    xsResult = xsNumber(sc_neck_target_rad(from, goal, elapsed, duration));
}
