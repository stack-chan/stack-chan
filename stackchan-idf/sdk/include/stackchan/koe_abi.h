#pragma once
#include <stdint.h>

enum { SC_KOE_START = 100, SC_KOE_READ, SC_KOE_CLOSE };
enum { SC_KOE_MAX_TEXT = 1024, SC_KOE_FRAME = 256, SC_KOE_RATE = 8000 };
struct sc_koe_options { uint16_t speed; uint8_t voice, reserved; };
