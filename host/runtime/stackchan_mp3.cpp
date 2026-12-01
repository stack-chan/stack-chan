#include "stackchan_mp3.hpp"
#define DR_MP3_NO_STDIO
#define DR_MP3_NO_SIMD
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#include <algorithm>
#include <cstring>
#include <new>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#endif

struct ModMp3::Decoder {
    drmp3dec mp3{};
    int16_t pcm[DRMP3_MAX_SAMPLES_PER_FRAME];
    // A maximum Layer III frame plus the next entire HTTP chunk.
    uint8_t compressed[2048 + SC_MEDIA_CHUNK];
    uint32_t used{}, offset{}, tagLeft{};
    bool eof{}, heard{};
    uint32_t available() const { return used - offset; }
};
int32_t ModMp3::open() {
    if (decoder_) return SC_BUSY;
#ifdef ESP_PLATFORM
    void* storage = heap_caps_malloc(sizeof(Decoder), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (storage) decoder_ = new(storage) Decoder;
#else
    decoder_ = new(std::nothrow) Decoder;
#endif
    if (!decoder_) return SC_LIMIT;
    drmp3dec_init(&decoder_->mp3);
    return SC_OK;
}
void ModMp3::close() {
#ifdef ESP_PLATFORM
    if (decoder_) { decoder_->~Decoder(); heap_caps_free(decoder_); }
#else
    delete decoder_;
#endif
    decoder_ = nullptr;
}
int32_t ModMp3::feed(const uint8_t* input, uint32_t size) {
    if (!decoder_ || decoder_->eof) return SC_UNAVAILABLE;
    auto& d = *decoder_;
    if (size > SC_MEDIA_CHUNK || size > sizeof(d.compressed) - d.available()) return SC_LIMIT;
    if (!size) { d.eof = true; return SC_OK; }
    if (!input) return SC_INVALID;
    if (size > sizeof(d.compressed) - d.used) {
        std::memmove(d.compressed, d.compressed + d.offset, d.available());
        d.used -= d.offset;
        d.offset = 0;
    }
    std::memcpy(d.compressed + d.used, input, size);
    d.used += size;
    return SC_OK;
}
int32_t ModMp3::next(sc_media_frame& frame, const int16_t*& mono) {
    if (!decoder_) return SC_UNAVAILABLE;
    auto& d = *decoder_;
    mono = nullptr;
    frame.state = SC_MEDIA_NEED_INPUT;
    frame.frames = frame.sample_rate = 0;
    const auto skipped = std::min(d.tagLeft, d.available());
    d.tagLeft -= skipped;
    d.offset += skipped;
    const auto avail = d.available();
    const auto* bytes = d.compressed + d.offset;
    if (!avail && d.eof && !d.tagLeft && d.heard) {
        frame.state = SC_MEDIA_ENDED;
        return SC_OK;
    }
    if (avail < 4 || d.tagLeft) return d.eof ? SC_IO : SC_OK;
    if (!std::memcmp(bytes, "ID3", 3)) {
        if (avail < 10) return d.eof ? SC_IO : SC_OK;
        if (bytes[3] < 2 || bytes[3] > 4 || ((bytes[6]|bytes[7]|bytes[8]|bytes[9]) & 128))
            return SC_INVALID;
        d.tagLeft = (uint32_t(bytes[6])<<21) | (uint32_t(bytes[7])<<14) |
                    (uint32_t(bytes[8])<<7) | bytes[9];
        if (bytes[3] == 4 && (bytes[5] & 16)) d.tagLeft += 10;
        d.offset += 10;
        frame.state = SC_MEDIA_SKIPPED;
        return SC_OK;
    }
    if (d.heard && !std::memcmp(bytes, "TAG", 3)) {
        if (avail < 128) return d.eof ? SC_IO : SC_OK;
        d.offset += 128;
        frame.state = SC_MEDIA_SKIPPED;
        return SC_OK;
    }
    if (!drmp3_hdr_valid(bytes) || (bytes[1] & 6) != 2 || !(bytes[2] & 0xf0))
        return SC_INVALID;
    const auto length = uint32_t(drmp3_hdr_frame_bytes(bytes, 0) + drmp3_hdr_padding(bytes));
    if (length < 4 || length > 2048) return SC_INVALID;
    if (avail < length) return d.eof ? SC_IO : SC_OK;
    drmp3dec_frame_info info{};
    const int count = drmp3dec_decode_frame(&d.mp3, bytes, length, d.pcm, &info);
    if (info.frame_bytes != int(length) || info.layer != 3 ||
        (info.channels != 1 && info.channels != 2) || info.sample_rate < 8000 || info.sample_rate > 48000)
        return SC_INVALID;
    d.offset += length;
    if (!count) { frame.state = SC_MEDIA_SKIPPED; return SC_OK; }
    if (info.channels == 2)
        for (int i = 0; i < count; ++i)
            d.pcm[i] = int16_t((int32_t(d.pcm[i*2]) + d.pcm[i*2+1]) / 2);
    d.heard = true;
    mono = d.pcm;
    frame.state = SC_MEDIA_FRAME;
    frame.sample_rate = info.sample_rate;
    frame.frames = count;
    return SC_OK;
}
