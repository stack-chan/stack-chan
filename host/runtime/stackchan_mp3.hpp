#pragma once
#include "stackchan/media_abi.h"
#include "stackchan/mod_abi.h"
#include <cstddef>
#include <cstdint>

class ModMp3 {
    struct Decoder;
    Decoder* decoder_{};
    void* (*alloc_)(size_t){};
    void (*free_)(void*){};

  public:
    ModMp3() = default;
    ModMp3(void* (*alloc)(size_t), void (*dealloc)(void*)) : alloc_(alloc), free_(dealloc) {}
    ModMp3(const ModMp3&) = delete;
    ~ModMp3() { close(); }
    int32_t open();
    void close();
    int32_t feed(const uint8_t* input, uint32_t size);
    int32_t next(sc_media_frame& frame, const int16_t*& mono);
};
