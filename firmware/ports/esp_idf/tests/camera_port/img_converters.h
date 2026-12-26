#pragma once
#include "esp_camera.h"

bool fmt2jpg_cb(uint8_t*, size_t, uint16_t, uint16_t, pixformat_t, uint8_t,
                size_t (*)(void*, size_t, const void*, size_t), void*);
