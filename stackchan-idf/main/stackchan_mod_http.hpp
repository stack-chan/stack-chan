#pragma once
#include "../sdk/include/stackchan/media_url.hpp"
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>
#include <memory>

struct esp_http_client;
class ModHttpStream {
    esp_http_client* client_{};
    bool receiving_{};
    std::unique_ptr<stackchan::media::Url> redirect_;
    const char* openingUrl_{};
    int64_t deadlineUs_{};
    bool refreshDeadline();
    void noteReceiving(bool active);

  public:
    static bool receivingBody();
    int32_t open(uint8_t* data, uint32_t size);
    int32_t read(uint8_t* data, uint32_t size);
    int32_t redirectTarget(uint8_t* data, uint32_t size) const;
    void close();
    ~ModHttpStream() { close(); }
};
