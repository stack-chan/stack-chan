#pragma once
#include <stdint.h>

enum { SC_PREF_GET = 90, SC_PREF_SET, SC_PREF_DELETE, SC_PREF_KEYS };
enum { SC_PREF_MISSING, SC_PREF_BOOL, SC_PREF_INT, SC_PREF_TEXT, SC_PREF_BYTES };
struct sc_preference {
    char domain[16], key[16];
    uint32_t kind, length;
    int32_t number;
};
