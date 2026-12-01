#pragma once
#include "mod_abi.h"
#define SC_TEMPORARY_MOTION 456u
struct sc_temporary_motion {
    uint32_t operation;
    struct sc_pose pose;
};
