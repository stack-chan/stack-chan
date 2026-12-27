#pragma once
#include "servo_drivers.hpp"
#include <board/board.hpp>

namespace stackchan::robot_io::servo {
struct Config {
    Driver driver{Driver::invalid};
    int panId{1}, tiltId{2}, panPin{5}, tiltPin{2}, panOffset{}, tiltOffset{};
    int tx{-1}, rx{-1}, port{1}, baud{}, timeout{};
    bool echo{};
};
Config configuration(board::Board &);
Capabilities openExternal(const Config&);
} // namespace stackchan::robot_io::servo
