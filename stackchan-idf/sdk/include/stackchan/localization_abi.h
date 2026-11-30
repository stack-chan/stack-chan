#pragma once
#include <stdint.h>
enum { SC_LOCALE_GET=170, SC_LOCALE_SET, SC_LOCALIZE };
enum { SC_JA, SC_EN, SC_ZH_CN };
struct sc_message { uint16_t key_size, override_size, count; uint8_t locale, has_override; };
struct sc_message_arg { uint8_t name_size, number; uint16_t value_size; };
