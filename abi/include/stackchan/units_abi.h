#pragma once
#include <stdint.h>
enum {SC_SHT3X_SAMPLE=230};
struct sc_sht3x_sample {uint32_t valid;int32_t temperature_centi,humidity_centi;};
