#include "../turn.h"
#include <assert.h>

int main(void) {
    struct sc_turn_state state = {0};
    for (uint32_t id = 1; id <= 2; ++id) {
        assert(sc_turn_apply(&state, id - 1, SC_TURN_BEGIN_SPEECH));
        assert(state.generation == id && state.phase == SC_TURN_CAPTURING);
        for (uint32_t event = SC_TURN_END_SPEECH; event <= SC_TURN_DRAINED; ++event) {
            assert(sc_turn_apply(&state, id, event));
            assert(state.phase == event + 1);
        }
        assert(!sc_turn_apply(&state, id, SC_TURN_DRAINED));
    }
    assert(sc_turn_apply(&state, 2, SC_TURN_SUBMIT));
    assert(sc_turn_apply(&state, 3, SC_TURN_INTERRUPT));
    assert(sc_turn_apply(&state, 3, SC_TURN_SUBMIT));
    assert(!sc_turn_apply(&state, 3, SC_TURN_RESPONSE_READY));
    assert(!sc_turn_apply(&state, 4, SC_TURN_DRAINED));
    assert(state.generation == 4 && state.phase == SC_TURN_THINKING);
    assert(!sc_turn_apply(&state, 3, SC_TURN_COMPLETE_WITHOUT_AUDIO));
    assert(sc_turn_apply(&state, 4, SC_TURN_COMPLETE_WITHOUT_AUDIO));
    assert(state.phase == SC_TURN_COMPLETED);
    assert(sc_turn_apply(&state, 4, SC_TURN_SUBMIT));
    assert(sc_turn_apply(&state, 5, SC_TURN_RESPONSE_READY));
    assert(!sc_turn_apply(&state, 5, SC_TURN_COMPLETE_WITHOUT_AUDIO));
    state.generation = UINT32_MAX;
    assert(sc_turn_apply(&state, UINT32_MAX, SC_TURN_INTERRUPT));
    assert(!sc_turn_apply(&state, UINT32_MAX, SC_TURN_SUBMIT));
    return 0;
}
