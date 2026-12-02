#include "turn.h"

extern "C" int sc_turn_apply(sc_turn_state* state, uint32_t owner, uint32_t event) {
    if (!state || state->generation != owner)
        return 0;
    const auto phase = state->phase;
    if (sc_turn_can_begin(phase)) {
        if ((event != SC_TURN_BEGIN_SPEECH && event != SC_TURN_SUBMIT) || owner == UINT32_MAX)
            return 0;
        ++state->generation;
        state->phase = event == SC_TURN_BEGIN_SPEECH ? SC_TURN_CAPTURING : SC_TURN_THINKING;
        return 1;
    }
    if (event == SC_TURN_INTERRUPT) {
        state->phase = SC_TURN_INTERRUPTED;
        return 1;
    }
    struct Transition {
        uint32_t from, event, to;
    };
    static constexpr Transition edges[] = {
        {SC_TURN_CAPTURING, SC_TURN_END_SPEECH, SC_TURN_RECOGNIZING},
        {SC_TURN_RECOGNIZING, SC_TURN_TRANSCRIPT_READY, SC_TURN_TRANSCRIBED},
        {SC_TURN_TRANSCRIBED, SC_TURN_SUBMIT, SC_TURN_THINKING},
        {SC_TURN_THINKING, SC_TURN_RESPONSE_READY, SC_TURN_SYNTHESIZING},
        {SC_TURN_THINKING, SC_TURN_COMPLETE_WITHOUT_AUDIO, SC_TURN_COMPLETED},
        {SC_TURN_SYNTHESIZING, SC_TURN_PLAYBACK_BEGIN, SC_TURN_PLAYING},
        {SC_TURN_PLAYING, SC_TURN_EOF, SC_TURN_DRAINING},
        {SC_TURN_DRAINING, SC_TURN_DRAINED, SC_TURN_COMPLETED},
    };
    for (const auto& edge : edges) {
        if (phase == edge.from && event == edge.event) {
            state->phase = edge.to;
            return 1;
        }
    }
    return 0;
}
