#pragma once
#include <stdint.h>

#define SC_FACE_BUTTON_ADD 470u
#define SC_FACE_BUTTON_REMOVE 471u
#define SC_FACE_BUTTON_EVENT 0x75000000u
#define SC_FACE_BUTTON_TOKEN_LIMIT 0x7fffffu
struct sc_face_button {
    uint32_t token;
    int16_t x, y, width, height;
    uint16_t normal, pressed, foreground;
    char label[64];
};
