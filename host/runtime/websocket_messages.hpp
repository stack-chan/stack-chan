#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include <cstddef>
#include <cstring>

namespace stackchan::websocket {
class Messages {
    sc_ws_snapshot state_{};
    char pending_[SC_WS_TEXT_LIMIT]{};
    char* complete_ = state_.text;
    char* incoming_ = pending_;
    size_t capacity_ = sizeof(pending_);
    size_t used_{}, nextOffset_{};
    bool reading_{};

  public:
    Messages() = default;
    Messages(const Messages&) = delete;
    Messages& operator=(const Messages&) = delete;
    void useMessageStorage(char* storage, size_t capacity) {
        complete_ = storage;
        incoming_ = storage + capacity;
        capacity_ = capacity;
    }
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
                reading_ = opcode == 1 || (opcode == 2 && complete_ != state_.text);
                used_ = 0;
            }
        }
        if (!reading_)
            return;
        if (offset != nextOffset_ || offset > frameSize || size > frameSize - offset ||
            frameSize - offset > capacity_ - used_ || (size && !data)) {
            reading_ = false;
            return;
        }
        if (size)
            std::memcpy(incoming_ + used_, data, size);
        used_ += size;
        nextOffset_ += size;
        if (final && nextOffset_ == frameSize) {
            state_.length = used_;
            std::memcpy(complete_, incoming_, used_);
            if (!++state_.revision)
                ++state_.revision;
            reading_ = false;
        }
    }
    bool copy(void* out) const {
        if (complete_ != state_.text)
            return false;
        std::memcpy(out, &state_, sizeof(state_));
        return true;
    }
    bool read(void* out, size_t size) const {
        static_assert(offsetof(sc_ws_snapshot, text) == sizeof(sc_ws_message));
        if (size < sizeof(sc_ws_message))
            return false;
        sc_ws_message previous{};
        std::memcpy(&previous, out, sizeof(previous));
        const bool changed = previous.connection != state_.connection || previous.revision != state_.revision;
        if (size != sizeof(previous) && changed) {
            if (state_.length > size - sizeof(previous))
                return false;
            std::memcpy(static_cast<char*>(out) + sizeof(previous), complete_, state_.length);
        }
        std::memcpy(out, &state_, sizeof(previous));
        return true;
    }
};
} // namespace stackchan::websocket
