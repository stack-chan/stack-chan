#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace stackchan::conversation {
enum class RemoteState : uint8_t { standby, connecting, listening, recognizing, speaking, blocked };
enum class DockState : uint8_t { disconnected, ready, unsupported };
enum class Operation : uint8_t { none, start, stop };

struct Request {
    Operation operation{};
    uint32_t sequence{};
};

class RemoteSession {
    RemoteState state_ = RemoteState::standby;
    DockState transport_ = DockState::disconnected;
    Request pending_{};
    uint32_t sequence_{};
    uint64_t retry_{}, deadline_{};
    std::string error_;

    void fail(const char* reason) {
        error_ = pending_.operation == Operation::start ? "conversation.start " : "conversation.stop ";
        error_ += reason;
        pending_ = {};
        state_ = RemoteState::blocked;
    }
    Request available() {
        if (transport_ == DockState::unsupported && pending_.operation != Operation::none)
            fail("is unavailable because the connected Dock does not support EVENT");
        return transport_ == DockState::ready ? pending_ : Request{};
    }

  public:
    RemoteState state() const { return state_; }
    void observe(RemoteState state) {
        state_ = state;
        error_.clear();
    }
    DockState transport() const { return transport_; }
    const std::string& error() const { return error_; }
    uint32_t lastRequest() const { return sequence_; }
    bool pending() const { return pending_.operation != Operation::none; }
    Request request(Operation operation, uint64_t nowMs) {
        if (operation == Operation::none || pending_.operation == operation)
            return {};
        pending_ = {operation, ++sequence_};
        state_ = operation == Operation::start ? RemoteState::connecting : RemoteState::standby;
        error_.clear();
        retry_ = nowMs + 2000;
        deadline_ = nowMs + 10000;
        return available();
    }
    Request connect(DockState next) {
        if (next == transport_)
            return {};
        transport_ = next;
        return available();
    }
    Request tick(uint64_t nowMs) {
        if (pending_.operation == Operation::none)
            return {};
        if (nowMs >= deadline_) {
            fail("timed out after 10000 ms");
            return {};
        }
        if (nowMs < retry_)
            return {};
        retry_ = nowMs + 2000;
        return available();
    }
    void queueFull(uint32_t sequence) {
        if (pending_.operation != Operation::none && pending_.sequence == sequence)
            fail("send queue is full");
    }
    void result(uint32_t sequence, bool success, RemoteState state, std::optional<std::string_view> error) {
        if (pending_.operation == Operation::none || sequence != pending_.sequence)
            return;
        pending_ = {};
        state_ = success ? state : RemoteState::blocked;
        error_.assign(error.value_or(""));
        if (!success && !error) {
            constexpr const char* names[] = {"standby",     "connecting", "listening",
                                             "recognizing", "speaking",   "blocked"};
            error_ = "conversation request failed in state ";
            error_ += names[static_cast<unsigned>(state)];
        }
    }
};
} // namespace stackchan::conversation
