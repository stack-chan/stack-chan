#pragma once

#include "geometry.hpp"
#include <string_view>

namespace stackchan::robot_io::servo {
BaseAxes parseBaseAxes(std::string_view text);
struct BaseSettings {
    bool enabled = true;
    BaseAxes axes{};
};
BaseSettings loadBaseSettings(bool readAxes);
} // namespace stackchan::robot_io::servo
