#pragma once
#include <stdint.h>
#ifdef __cplusplus
enum : uint16_t {
#else
enum {
#endif
    SC_EFFECT_IN_RECT = 415
};
struct sc_effect_rect {
    int16_t left, top, width, height;
};
struct sc_placed_effect {
    struct sc_effect_rect bounds;
    char name[40];
};
