#pragma once
#include "mod.hpp"
#include "stackchan/scene_abi.h"

namespace stackchan::scene {
// One event timeline per MOD. Actions are MOD-defined IDs, consumed once on poll.
inline Status play(const sc_cue_plan& plan) {
    return detail::write(SC_SCENE_PLAY, plan);
}
// Start visual keys and action cues together. Replaces the previous scene.
inline Status animate(const sc_animation& animation) {
    return detail::write(SC_SCENE_ANIMATE, animation);
}
inline Result<sc_cue_batch> poll() {
    return detail::read<sc_cue_batch>(SC_SCENE_POLL);
}
inline Status stop() {
    return detail::call(SC_SCENE_STOP, nullptr, 0);
}
} // namespace stackchan::scene
