#pragma once
#include "voice_contracts.hpp"
namespace stackchan::voice {
class HttpPcmBody {
    Http::Chunk<4096> chunk_{};
    uint32_t offset_{}, available_{};

  public:
    void reset() { offset_ = available_ = 0; }
    Result<uint32_t> read(Http& http, int16_t* samples, uint32_t capacity) {
        using Read = Result<uint32_t>;
        if (!samples || !capacity)
            return Read::err(SC_INVALID);
        auto* out = reinterpret_cast<uint8_t*>(samples);
        const uint32_t limit = (capacity > sizeof(chunk_.data) / 2 ? sizeof(chunk_.data) / 2 : capacity) * 2;
        uint32_t copied = 0;
        do {
            if (offset_ == available_) {
                auto bytes = http.read(chunk_);
                if (bytes.isErr())
                    return Read::err(bytes.error());
                available_ = bytes.value().size;
                offset_ = 0;
                if (!available_)
                    return copied ? Read::err(SC_IO) : Read::ok(0);
            }
            uint32_t take = available_ - offset_;
            if (take > limit - copied)
                take = limit - copied;
            if (take + copied > 1 && ((take + copied) & 1))
                --take;
            detail::copy(out + copied, chunk_.data + offset_, take);
            copied += take;
            offset_ += take;
        } while (copied < 2);
        return Read::ok(copied / 2);
    }
};
} // namespace stackchan::voice
