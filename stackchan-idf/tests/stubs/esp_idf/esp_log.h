#pragma once
#include <cstdio>
#define ESP_LOGE(tag, format, ...) std::fprintf(stderr, "%s: " format "\n", tag, __VA_ARGS__)

#define ESP_LOGI ESP_LOGE
#define ESP_LOGW ESP_LOGE
