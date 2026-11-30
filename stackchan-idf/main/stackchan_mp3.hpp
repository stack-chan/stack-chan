#pragma once
#include "../sdk/include/stackchan/media_abi.h"
#include "../sdk/include/stackchan/mod_abi.h"
#include <cstdint>

class ModMp3 {
    struct Decoder;
    Decoder* decoder_{};
public:
    ModMp3() = default;
    ModMp3(const ModMp3&) = delete;
    ~ModMp3() { close(); }
    int32_t open();
    void close();
    int32_t feed(const uint8_t* input, uint32_t size);
    int32_t next(sc_media_frame& frame, const int16_t*& mono);
};
