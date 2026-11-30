#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <esp_http_client.h>
#include <cstdint>

class ModHttpStream {
    esp_http_client_handle_t client_{};
public:
#if CONFIG_STACKCHAN_TRACE_PLAYBACK_RENDER
    static bool receivingBody();
#endif
    int32_t open(uint8_t* data, uint32_t size);
    int32_t read(uint8_t* data, uint32_t size);
    void close();
    ~ModHttpStream() { close(); }
};
