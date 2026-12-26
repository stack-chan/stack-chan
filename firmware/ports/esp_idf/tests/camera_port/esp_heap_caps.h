#pragma once
#include "../stubs/esp_idf/esp_heap_caps.h"

constexpr unsigned MALLOC_CAP_INTERNAL = 4;
size_t heap_caps_get_largest_free_block(unsigned);
