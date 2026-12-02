#include "neck_trajectory.h"
#include <cmath>

extern "C" double sc_neck_target_rad(double from, double goal, double elapsed, double duration) {
    if (duration <= 0 || elapsed >= duration)
        return goal;
    if (elapsed <= 0)
        return from;
    constexpr double pi = 3.14159265358979323846;
    const double weight = (1 - std::cos(pi * (elapsed / duration))) / 2;
    return from + (goal - from) * weight;
}
