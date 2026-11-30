#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_TURN_IDLE,
    SC_TURN_CAPTURING,
    SC_TURN_RECOGNIZING,
    SC_TURN_TRANSCRIBED,
    SC_TURN_THINKING,
    SC_TURN_SYNTHESIZING,
    SC_TURN_PLAYING,
    SC_TURN_DRAINING,
    SC_TURN_COMPLETED,
    SC_TURN_INTERRUPTED
};
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
    SC_TURN_BEGIN_SPEECH,
    SC_TURN_END_SPEECH,
    SC_TURN_TRANSCRIPT_READY,
    SC_TURN_SUBMIT,
    SC_TURN_RESPONSE_READY,
    SC_TURN_PLAYBACK_BEGIN,
    SC_TURN_EOF,
    SC_TURN_DRAINED,
    SC_TURN_INTERRUPT,
    SC_TURN_COMPLETE_WITHOUT_AUDIO
};
struct sc_turn_state {
    uint32_t generation, phase;
};
static inline int sc_turn_can_begin(uint32_t phase) {
    return phase == SC_TURN_IDLE || phase == SC_TURN_COMPLETED || phase == SC_TURN_INTERRUPTED;
}
int sc_turn_apply(struct sc_turn_state* state, uint32_t owner, uint32_t event);

#ifdef __cplusplus
}
#endif
