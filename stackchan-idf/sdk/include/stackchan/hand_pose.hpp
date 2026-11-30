#pragma once
#include "hand_pose_abi.h"
#include "mod.hpp"
namespace stackchan {
inline Status setHandPose(sc_hand_pair pair) {
    return detail::write(SC_HAND_PAIR, pair);
}
} // namespace stackchan
