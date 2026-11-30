#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include <cstring>

namespace stackchan::websocket {
class Messages {
    sc_ws_snapshot state_{};
    char pending_[SC_WS_TEXT_LIMIT]{};
    size_t used_{}, nextOffset_{};
    bool reading_{};

  public:
    void connected() {
        if (!++state_.connection)
            ++state_.connection;
        state_.connected = 1;
        state_.revision = state_.length = 0;
        reading_ = false;
    }
    void disconnected() {
        state_.connected = state_.length = state_.revision = 0;
        reading_ = false;
    }
    void fragment(unsigned opcode, bool final, size_t offset, size_t frameSize, const char* data,
                  size_t size) {
        if (!state_.connected || opcode >= 8)
            return;
        if (!offset) {
            nextOffset_ = 0;
            if (opcode != 0) {
                reading_ = opcode == 1;
                used_ = 0;
            }
        }
        if (!reading_)
            return;
        if (offset != nextOffset_ || offset > frameSize || size > frameSize - offset ||
            frameSize - offset > sizeof(pending_) - used_ || (size && !data)) {
            reading_ = false;
            return;
        }
        if (size)
            std::memcpy(pending_ + used_, data, size);
        used_ += size;
        nextOffset_ += size;
        if (final && nextOffset_ == frameSize) {
            state_.length = used_;
            std::memcpy(state_.text, pending_, used_);
            if (!++state_.revision)
                ++state_.revision;
            reading_ = false;
        }
    }
    void copy(void* out) const { std::memcpy(out, &state_, sizeof(state_)); }
};
} // namespace stackchan::websocket
