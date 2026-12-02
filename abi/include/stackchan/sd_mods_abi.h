#pragma once
#include <stdint.h>

enum { SC_SD_MOD_COUNT = 530, SC_SD_MOD_NAME, SC_SD_MOD_INSTALL, SC_SD_MOD_CLOSE };
enum { SC_SD_MOD_NAME_MAX = 70 };
struct sc_sd_mod_name {
    uint32_t index, length;
    char bytes[SC_SD_MOD_NAME_MAX + 1];
};
