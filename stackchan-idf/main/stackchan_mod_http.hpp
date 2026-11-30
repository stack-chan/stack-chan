#pragma once
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>

struct esp_http_client;
class ModHttpStream {
    esp_http_client* client_{};
    bool receiving_{};
    void noteReceiving(bool active);

  public:
    static bool receivingBody();
    int32_t open(uint8_t* data, uint32_t size);
    int32_t read(uint8_t* data, uint32_t size);
    void close();
    ~ModHttpStream() { close(); }
};
