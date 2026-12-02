#pragma once
#include "stackchan/dynamixel.hpp"

namespace stackchan::examples::dynamixel {
inline Status changeBaudrate() {
    return servos::Dynamixel(1).setBaudrate(3).andThen(
        [](Unit) { return servos::Dynamixel(2).setBaudrate(3); });
}
} // namespace stackchan::examples::dynamixel
