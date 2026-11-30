#pragma once
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/opus_abi.h"
#include "stackchan/live_opus.hpp"
#include <cstring>
#include <esp_heap_caps.h>
#include <new>
namespace stackchan::live {
struct XiaozhiCodec {
    Opus codec;
    uint32_t frameSamples;
    union {
        sc_opus_encode encode;
        sc_opus_decode decode;
    } scratch;
};
inline XiaozhiCodec* xiaozhi{};
inline void releaseXiaozhiCodec() {
    if (xiaozhi) {
        xiaozhi->~XiaozhiCodec();
        heap_caps_free(xiaozhi);
        xiaozhi = nullptr;
    }
}
inline int32_t xiaozhiCodec(uint32_t op, uint8_t* data, uint32_t size, bool (*mediaReady)()) {
    if (op == SC_OPUS_CLOSE && !size) {
        releaseXiaozhiCodec();
        return SC_OK;
    }
    if (!data)
        return SC_INVALID;
    if (op == SC_OPUS_OPEN && size == sizeof(sc_opus_format)) {
        if (xiaozhi)
            return SC_BUSY;
        sc_opus_format fmt;
        std::memcpy(&fmt, data, sizeof(fmt));
        if (!mediaReady())
            return SC_IO;
        auto* slot = heap_caps_malloc(sizeof(XiaozhiCodec), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!slot)
            return SC_LIMIT;
        auto* state = new (slot) XiaozhiCodec;
        if (state->codec.openXiaozhi(fmt.sample_rate, fmt.frame_ms)) {
            state->~XiaozhiCodec();
            heap_caps_free(slot);
            return SC_INVALID;
        }
        state->frameSamples = fmt.sample_rate * fmt.frame_ms / 1000;
        xiaozhi = state;
        return SC_OK;
    }
    if (!xiaozhi)
        return SC_UNAVAILABLE;
    unsigned produced{};
    if (op == SC_OPUS_ENCODE && size == sizeof(sc_opus_encode)) {
        auto& b = *new (&xiaozhi->scratch.encode) sc_opus_encode;
        std::memcpy(b.pcm, data, sizeof(b.pcm));
        if (xiaozhi->codec.encodeXiaozhi(b.pcm, b.packet, sizeof(b.packet), produced) ||
            produced > sizeof(b.packet))
            return SC_IO;
        std::memcpy(data + offsetof(sc_opus_encode, packet), b.packet, produced);
        return produced;
    }
    if (op == SC_OPUS_DECODE && size == sizeof(sc_opus_decode)) {
        auto& b = *new (&xiaozhi->scratch.decode) sc_opus_decode;
        std::memcpy(&b.length, data, sizeof(b.length));
        if (!b.length || b.length > sizeof(b.packet))
            return SC_INVALID;
        std::memcpy(b.packet, data + offsetof(sc_opus_decode, packet), b.length);
        if (xiaozhi->codec.decode(b.packet, b.length, b.pcm, xiaozhi->frameSamples, produced) ||
            produced > xiaozhi->frameSamples)
            return SC_IO;
        std::memcpy(data + offsetof(sc_opus_decode, pcm), b.pcm, produced * 2);
        return produced;
    }
    return SC_INVALID;
}
} // namespace stackchan::live
