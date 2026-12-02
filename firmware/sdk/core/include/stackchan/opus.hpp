#pragma once
#include "mod.hpp"
#include "stackchan/opus_abi.h"
namespace stackchan::opus {
inline Status open(uint32_t sampleRate, uint32_t frameMs) {
    return detail::write(SC_OPUS_OPEN, sc_opus_format{sampleRate, frameMs});
}
inline Result<uint32_t> encode(sc_opus_encode& frame) {
    int32_t n = stackchan_call(SC_OPUS_ENCODE, &frame, sizeof(frame));
    return n < 0 ? Result<uint32_t>::err(static_cast<sc_status>(n)) : Result<uint32_t>::ok(n);
}
inline Result<uint32_t> decode(sc_opus_decode& frame) {
    int32_t n = stackchan_call(SC_OPUS_DECODE, &frame, sizeof(frame));
    return n < 0 ? Result<uint32_t>::err(static_cast<sc_status>(n)) : Result<uint32_t>::ok(n);
}
inline Status close() {
    return detail::call(SC_OPUS_CLOSE);
}
} // namespace stackchan::opus
