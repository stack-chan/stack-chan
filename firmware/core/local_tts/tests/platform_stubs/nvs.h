#pragma once
#include <cstddef>
#include <cstdint>
using nvs_handle_t = int;
inline constexpr int NVS_READONLY=0, ESP_OK=0;
inline int nvs_open(const char*,int,nvs_handle_t*) {return -1;}
inline int nvs_get_str(nvs_handle_t,const char*,char*,size_t*) {return -1;}
inline int nvs_get_i32(nvs_handle_t,const char*,int32_t*) {return -1;}
inline void nvs_close(nvs_handle_t) {}
