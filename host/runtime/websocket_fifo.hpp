#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace stackchan::websocket {
struct ProcessedText {
    uint32_t kind{};
    std::string_view bytes{};
};
class WorkerInbox {
    using Processor = ProcessedText (*)(void*, std::string_view, bool, bool);
    Processor processor_{}, binaryProcessor_{};
    void* context_{};
    uint8_t* ring_;
    uint8_t* incoming_;
    size_t capacity_, limit_, head_{}, queued_{}, used_{}, offset_{};
    uint32_t opcode_{}, terminal_{};
    bool connected_{};

    void transfer(size_t position, void* buffer, size_t n, bool write) {
        position %= capacity_;
        auto* p = static_cast<uint8_t*>(buffer);
        size_t first = std::min(n, capacity_ - position);
        if (write) {
            std::memcpy(ring_ + position, p, first);
            std::memcpy(ring_, p + first, n - first);
        } else {
            std::memcpy(p, ring_ + position, first);
            std::memcpy(p + first, ring_, n - first);
        }
    }
    void queue(uint32_t kind, void* data, uint32_t n) {
        sc_ws_worker_event event{kind, n};
        if (capacity_ - queued_ < sizeof(event) + n) {
            finish(false);
            return;
        }
        transfer(head_ + queued_, &event, sizeof(event), true);
        queued_ += sizeof(event);
        if (n) {
            transfer(head_ + queued_, data, n, true);
            queued_ += n;
        }
    }

  public:
    WorkerInbox(uint8_t* ring, size_t capacity, uint8_t* incoming, size_t limit)
        : ring_(ring), incoming_(incoming), capacity_(capacity), limit_(limit) {}
    void processText(Processor processor, void* context, Processor binary = nullptr) {
        processor_ = processor;
        context_ = context;
        binaryProcessor_ = binary;
    }
    void connected() {
        if (!terminal_ && !connected_) {
            connected_ = true;
            queue(SC_WS_CONNECTED, nullptr, 0);
        }
    }
    void finish(bool clean) {
        if (!terminal_)
            terminal_ = clean ? SC_WS_CLOSED : SC_WS_FAILED;
        connected_ = false;
        opcode_ = 0;
    }
    void fragment(unsigned opcode, bool fin, size_t offset, size_t frameSize, const char* data, size_t n) {
        if (!connected_ || opcode >= 8)
            return;
        if (!offset) {
            offset_ = 0;
            if (opcode) {
                if (opcode_ || (opcode != 1 && opcode != 2)) {
                    finish(false);
                    return;
                }
                opcode_ = opcode;
                used_ = 0;
            }
        }
        if (!opcode_ || offset != offset_ || offset > frameSize || n > frameSize - offset ||
            frameSize - offset > limit_ - used_ || (n && !data)) {
            finish(false);
            return;
        }
        if (n)
            std::memcpy(incoming_ + used_, data, n);
        used_ += n;
        offset_ += n;
        auto processor = opcode_ == 1 ? processor_ : binaryProcessor_;
        if (processor) {
            const bool final = fin && offset_ == frameSize;
            const auto part = processor(context_, {reinterpret_cast<const char*>(incoming_), used_}, final,
                                        opcode != 0 && !offset);
            if (part.kind == SC_WS_FAILED) {
                finish(false);
                return;
            }
            if (part.kind == SC_WS_PCM || !part.bytes.empty()) {
                auto bytes = part.bytes;
                while (connected_ && !bytes.empty()) {
                    auto count = std::min(bytes.size(), limit_ & ~size_t(1));
                    if (!count) {
                        finish(false);
                        return;
                    }
                    queue(SC_WS_PCM, const_cast<char*>(bytes.data()), count);
                    bytes.remove_prefix(count);
                }
                if (part.kind == SC_WS_PCM) {
                    if (final)
                        opcode_ = 0;
                    return;
                }
            }
        }
        if (fin && offset_ == frameSize) {
            queue(opcode_ == 1 ? SC_WS_TEXT : SC_WS_BINARY, incoming_, used_);
            opcode_ = 0;
        }
    }
    bool next(void* out, size_t n) {
        if (n < sizeof(sc_ws_worker_event))
            return false;
        sc_ws_worker_event result{terminal_, 0};
        if (queued_) {
            transfer(head_, &result, sizeof(result), false);
            if (result.length > n - sizeof(result))
                return false;
            if (result.length)
                transfer(head_ + sizeof(result), static_cast<uint8_t*>(out) + sizeof(result), result.length,
                         false);
            head_ = (head_ + sizeof(result) + result.length) % capacity_;
            queued_ -= sizeof(result) + result.length;
        }
        std::memcpy(out, &result, sizeof(result));
        return true;
    }
};

inline bool validWorkerHeaders(std::string_view url, std::string_view headers) {
    if (url.find_first_of("\r\n\0", 0, 3) != url.npos ||
        (url.substr(0, 6) != "wss://" && url.substr(0, 5) != "ws://"))
        return false;
    if (headers.empty())
        return true;
    if (url.substr(0, 6) != "wss://")
        return false;
    while (!headers.empty()) {
        auto end = headers.find("\r\n");
        if (end == headers.npos)
            return false;
        auto line = headers.substr(0, end);
        auto split = line.find(':');
        if (!split || split == line.npos)
            return false;
        for (char c : line.substr(0, split))
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
                return false;
        for (unsigned char c : line.substr(split + 1))
            if (c < 32 || c == 127)
                return false;
        headers.remove_prefix(end + 2);
    }
    return true;
}
} // namespace stackchan::websocket
