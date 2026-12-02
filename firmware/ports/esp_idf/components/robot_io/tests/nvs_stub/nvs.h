#pragma once
#include <cstddef>
#include <cstdint>

using nvs_handle_t = uint32_t;
enum : uint8_t { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ESP_FAIL };
enum nvs_open_mode_t : uint8_t { NVS_READONLY };
int nvs_open(const char*, nvs_open_mode_t, nvs_handle_t*);
int nvs_get_u8(nvs_handle_t, const char*, uint8_t*);
int nvs_get_str(nvs_handle_t, const char*, char*, size_t*);
void nvs_close(nvs_handle_t);
