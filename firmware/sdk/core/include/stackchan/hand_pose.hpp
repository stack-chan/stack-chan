#pragma once
#include "mod.hpp"
#include "stackchan/hand_pose_abi.h"
namespace stackchan {
inline Status setHandPose(sc_hand_pair pair) {
    return detail::write(SC_HAND_PAIR, pair);
}
} // namespace stackchan
