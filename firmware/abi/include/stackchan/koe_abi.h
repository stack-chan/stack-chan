#pragma once
#include <stdint.h>

enum { SC_KOE_START = 100, SC_KOE_READ, SC_KOE_CLOSE, SC_KOE_TEXT, SC_KOE_READ24 };
enum { SC_KOE_MAX_TEXT = 2047, SC_KOE_FRAME = 256, SC_KOE_RATE = 8000 };
struct sc_koe_options { uint16_t speed; uint8_t voice, reserved; };
