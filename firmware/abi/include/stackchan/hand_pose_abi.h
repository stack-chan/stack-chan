#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_HAND_PAIR = 414
};
struct sc_hand_pose {
    int16_t x, y;
    uint8_t shape, eighth_turns, visible, reserved;
};
struct sc_hand_pair {
    struct sc_hand_pose left, right;
};
