#pragma once
#include "mod_abi.h"

enum {
    SC_DRAWER_ITEM_ADD = 431,
    SC_DRAWER_STATE = 432,
    SC_DRAWER_SELECTION_READ = 433,
    SC_DRAWER_SELECTION_BASE = 0x74000000,
    SC_DRAWER_TOKEN_LIMIT = 0xffffff,
    SC_DRAWER_OPTION_LIMIT = 32,
    SC_DRAWER_TOGGLE = 1,
    SC_DRAWER_CHOICE = 2,
    SC_DRAWER_SWATCH = 3
};
struct sc_drawer_item {
    struct sc_drawer_button button;
    uint8_t kind, active;
    uint16_t count;
    char value[32];
};
struct sc_drawer_option {
    char value[32], label[64];
    uint16_t color, has_color;
};
struct sc_drawer_toggle {
    char key[32];
    uint32_t active;
};
struct sc_drawer_selection {
    uint32_t token;
    uint16_t action_id;
    char value[32];
};
