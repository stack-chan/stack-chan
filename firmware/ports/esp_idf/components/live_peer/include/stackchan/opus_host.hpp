#pragma once
#include "stackchan/mod_abi.h"
#include "stackchan/opus_abi.h"
#include <cstring>

namespace stackchan::live {
template<class Codec> class ModOpus {
    Codec codec_;
    bool active_{};

  public:
    bool active() const { return active_; }

    void close() {
        if (active_)
            codec_.close();
        active_ = false;
    }

    int32_t request(uint32_t op, uint8_t* data, uint32_t size) {
        if (op == SC_OPUS_CLOSE && !size) {
            close();
            return SC_OK;
        }
        if (!data)
            return SC_INVALID;
        if (op == SC_OPUS_OPEN && size == sizeof(sc_opus_format)) {
            if (active_)
                return SC_BUSY;
            sc_opus_format format;
            std::memcpy(&format, data, size);
            active_ = codec_.openXiaozhi(format.sample_rate, format.frame_ms) == 0;
            return active_ ? SC_OK : SC_IO;
        }
        if (!active_)
            return SC_UNAVAILABLE;
        unsigned count{};
        if (op == SC_OPUS_ENCODE && size == sizeof(sc_opus_encode) &&
            uintptr_t(data) % alignof(sc_opus_encode) == 0) {
            auto& frame = *reinterpret_cast<sc_opus_encode*>(data);
            if (!codec_.encodeXiaozhi(frame.pcm, frame.packet, sizeof(frame.packet), count) &&
                count <= sizeof(frame.packet))
                return int32_t(count);
            return SC_IO;
        }
        if (op == SC_OPUS_DECODE && size == sizeof(sc_opus_decode) &&
            uintptr_t(data) % alignof(sc_opus_decode) == 0) {
            auto& frame = *reinterpret_cast<sc_opus_decode*>(data);
            if (!frame.length || frame.length > sizeof(frame.packet))
                return SC_INVALID;
            if (!codec_.decode(frame.packet, frame.length, frame.pcm, SC_OPUS_RENDER_SAMPLES, count) &&
                count <= SC_OPUS_RENDER_SAMPLES)
                return int32_t(count);
            return SC_IO;
        }
        return SC_INVALID;
    }
};
} // namespace stackchan::live
