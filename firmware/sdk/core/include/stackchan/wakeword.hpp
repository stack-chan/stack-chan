#pragma once
#include "mod.hpp"
#include "stackchan/wakeword_abi.h"

namespace stackchan::voice {
class WakeNet {
    bool started_{};

  public:
    WakeNet() = default;
    WakeNet(const WakeNet&) = delete;
    WakeNet& operator=(const WakeNet&) = delete;
    Status start() {
        if (started_)
            return Status::ok({});
        auto n = stackchan_call(SC_WAKE_START, nullptr, 0);
        if (n < 1)
            return Status::err(n ? static_cast<sc_status>(n) : SC_IO);
        started_ = true;
        return Status::ok({});
    }
    Result<uint32_t> chunkSamples() const {
        if (!started_)
            return Result<uint32_t>::err(SC_UNAVAILABLE);
        auto n = stackchan_call(SC_WAKE_CHUNK, nullptr, 0);
        return n > 0 ? Result<uint32_t>::ok(n) : Result<uint32_t>::err(n ? static_cast<sc_status>(n) : SC_IO);
    }
    Result<bool> detect(Bytes pcm) const {
        if (!started_)
            return Result<bool>::err(SC_UNAVAILABLE);
        if (pcm.size > 8192 || (pcm.size & 1) || (pcm.size && !pcm.data))
            return Result<bool>::err(SC_INVALID);
        auto n = stackchan_call(SC_WAKE_DETECT, const_cast<uint8_t*>(pcm.data), pcm.size);
        return n < 0 ? Result<bool>::err(static_cast<sc_status>(n)) : Result<bool>::ok(n != 0);
    }
    Status reset() const {
        if (!started_)
            return Status::err(SC_UNAVAILABLE);
        return status(SC_WAKE_RESET);
    }
    Status close() {
        if (!started_)
            return Status::ok({});
        auto result = status(SC_WAKE_CLOSE);
        if (result.isOk())
            started_ = false;
        return result;
    }

  private:
    static Status status(int op) {
        auto code = stackchan_call(op, nullptr, 0);
        return code < 0 ? Status::err(static_cast<sc_status>(code)) : Status::ok({});
    }
};
} // namespace stackchan::voice
