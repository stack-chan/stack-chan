#pragma once
#include "mod.hpp"
#include "stackchan/temporary_motion_abi.h"
namespace stackchan::temporary_motion {
inline Status begin() {
    return detail::write(SC_TEMPORARY_MOTION, sc_temporary_motion{0, {}});
}
inline Status setPose(sc_pose pose) {
    return detail::write(SC_TEMPORARY_MOTION, sc_temporary_motion{1, pose});
}
inline Status end() {
    return detail::write(SC_TEMPORARY_MOTION, sc_temporary_motion{2, {}});
}
} // namespace stackchan::temporary_motion
