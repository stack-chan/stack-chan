#pragma once
#include "../../core/conversation/approval_queue.hpp"
#include "../../core/conversation/remote_session.hpp"
#include "../../stackchan-idf/components/usb_audio/include/stackchan/usb_audio_wire.hpp"
#include "../../stackchan-idf/sdk/include/stackchan/json_view.hpp"
#include "json_string.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace stackchan::usb {
class RemoteControl final : public EventPort {
    using Operation = conversation::Operation;
    using State = conversation::RemoteState;
    using Transport = conversation::DockState;
    struct Message {
        uint16_t id{};
        unsigned next{}, size{}, capacity{};
        uint8_t* data{};
        ~Message() { std::free(data); }
        bool append(const uint8_t* bytes, unsigned n) {
            if (n > 65536 - size)
                return false;
            if (size + n > capacity) {
                auto needed = std::max(2u * capacity, size + n);
                needed = std::min(needed, 65536u);
                auto* buffer = static_cast<uint8_t*>(std::realloc(data, needed));
                if (!buffer)
                    return false;
                data = buffer;
                capacity = needed;
            }
            if (n)
                std::memcpy(data + size, bytes, n);
            size += n;
            return true;
        }
    };
    Message slots_[4];
    conversation::RemoteSession session_;
    conversation::Request outbound_{};
    uint32_t token_;
    uint16_t frameId_{};
    bool taskRunning_{};
    bool acceptApprovals_{true};
    conversation::ApprovalQueue approvals_;
    std::string approvalReply_;
    uint32_t replyRevision_{}, replySequence_{};
    uint16_t replyFrame_{};
    conversation::ApprovalDecision replyDecision_{};
    bool pumpApproval(Dock& dock, uint64_t now) {
        if (!approvals_.due(now) || session_.transport() != Transport::ready)
            return false;
        const auto& entry = *approvals_.active();
        if (approvalReply_.empty() || replyRevision_ != approvals_.revision() ||
            replyDecision_ != entry.decision) {
            replyRevision_ = approvals_.revision();
            replyDecision_ = entry.decision;
            replySequence_ = 0;
            replyFrame_ = frameId_ == UINT16_MAX ? 1 : frameId_ + 1;
            frameId_ = replyFrame_;
            using Decision = conversation::ApprovalDecision;
            approvalReply_ = R"({"schema":"stackchan.event.v1","type":")";
            approvalReply_ +=
                entry.decision == Decision::undecided ? "approval.presented" : "approval.response";
            approvalReply_ += R"(","requestId":)";
            stackchan::json::quote(approvalReply_, entry.request.id);
            if (entry.decision != Decision::undecided)
                approvalReply_ += entry.decision == Decision::approve ? R"(,"decision":"approve")"
                                                                      : R"(,"decision":"decline")";
            approvalReply_ += '}';
        }
        const size_t offset = replySequence_ * Dock::micBytes;
        const unsigned count = std::min<size_t>(approvalReply_.size() - offset, Dock::micBytes);
        const bool last = count + offset == approvalReply_.size();
        if (dock.sendEventChunk(replyFrame_, replySequence_, (!offset ? 1 : 0) | (last ? 2 : 0),
                                reinterpret_cast<const uint8_t*>(approvalReply_.data() + offset), count)) {
            ++replySequence_;
            if (last) {
                approvals_.sent(now);
                approvalReply_.clear();
            }
        }
        return true;
    }
    static bool stringField(JsonView json, const char* key, std::string& value) {
        auto raw = json.field(key);
        return raw.valid() && stackchan::json::decode({raw.data(), raw.size()}, value);
    }
    void approval(JsonView json, JsonView type) {
        conversation::ApprovalRequest request;
        if (!stringField(json, "requestId", request.id) || request.id.empty())
            return;
        if (type.identifierEquals("approval.suspended")) {
            approvals_.suspend(request.id);
        } else if (type.identifierEquals("approval.resolved")) {
            auto message = json.field("message");
            if (!message.valid() || message.data()[0] == '"')
                approvals_.resolve(request.id);
        } else {
            auto kind = json.field("kind"), truncated = json.field("truncated");
            request.fileChange = kind.identifierEquals("fileChange");
            request.truncated = truncated.equals("true");
            if ((!request.fileChange && !kind.identifierEquals("command")) ||
                (!request.truncated && !truncated.equals("false")) ||
                !stringField(json, "title", request.title) ||
                !stringField(json, "summary", request.summary) ||
                !stringField(json, "detail", request.detail))
                return;
            approvals_.request(std::move(request));
        }
    }
    void key(char (&buffer)[40], uint32_t sequence) const {
        std::snprintf(buffer, sizeof(buffer), "conversation-%08lx-%lu", static_cast<unsigned long>(token_),
                      static_cast<unsigned long>(sequence));
    }
    void handle(const Message& message) {
        auto json = JsonView::parse(reinterpret_cast<const char*>(message.data), message.size);
        if (!json.field("schema").identifierEquals("stackchan.event.v1"))
            return;
        const auto type = json.field("type");
        if (type.identifierEquals("approval.request") || type.identifierEquals("approval.suspended") ||
            type.identifierEquals("approval.resolved")) {
            if (acceptApprovals_)
                approval(json, type);
            return;
        }
        if (type.identifierEquals("task.status")) {
            const auto id = json.field("requestId");
            if (id.size() <= 2 || id.data()[0] != '"')
                return;
            auto state = json.field("state");
            if (state.identifierEquals("running"))
                taskRunning_ = true;
            else if (state.identifierEquals("idle"))
                taskRunning_ = false;
            return;
        }
        char expected[40];
        key(expected, session_.lastRequest());
        if (!type.identifierEquals("conversation.result") ||
            !json.field("requestId").identifierEquals(expected))
            return;
        auto success = json.field("success");
        if (!success.equals("true") && !success.equals("false"))
            return;
        std::string error;
        auto rawError = json.field("error");
        if (rawError.valid() && !stackchan::json::decode({rawError.data(), rawError.size()}, error))
            return;
        auto state = json.field("state");
        constexpr const char* names[] = {"standby",     "connecting", "listening",
                                         "recognizing", "speaking",   "blocked"};
        for (unsigned i = 0; i < sizeof(names) / sizeof(*names); ++i) {
            if (state.identifierEquals(names[i])) {
                session_.result(session_.lastRequest(), success.equals("true"), static_cast<State>(i),
                                rawError.valid() ? std::optional<std::string_view>(error) : std::nullopt);
                outbound_ = {};
                break;
            }
        }
    }

  public:
    explicit RemoteControl(uint32_t token) : token_(token) {}
    RemoteControl(const RemoteControl&) = delete;
    const conversation::RemoteSession& session() const { return session_; }
    bool taskRunning() const { return taskRunning_; }
    conversation::ApprovalQueue& approvals() { return approvals_; }
    void closeApprovals() {
        approvals_ = {};
        approvalReply_.clear();
        acceptApprovals_ = false;
    }
    void requestId(char (&id)[40]) const { key(id, session_.lastRequest()); }
    void request(Operation operation, uint64_t nowMs) {
        auto previous = session_.lastRequest();
        auto send = session_.request(operation, nowMs);
        if (previous != session_.lastRequest())
            outbound_ = send;
    }
    void connection(bool connected, bool supportsEvents) override {
        approvalReply_.clear();
        if (!connected || !supportsEvents)
            taskRunning_ = false;
        for (auto& slot : slots_)
            slot.id = 0;
        auto transport = !connected       ? Transport::disconnected
                         : supportsEvents ? Transport::ready
                                          : Transport::unsupported;
        if (transport != session_.transport())
            outbound_ = session_.connect(transport);
    }
    void mediaStatusChanged(MediaStatus status) override {
        using conversation::RemoteState;
        constexpr RemoteState states[]{RemoteState::standby, RemoteState::recognizing,
                                       RemoteState::speaking, RemoteState::listening,
                                       RemoteState::connecting, RemoteState::blocked};
        session_.observe(states[static_cast<unsigned>(status)]);
    }
    void receive(uint16_t id, uint32_t sequence, uint16_t flags, const uint8_t* bytes,
                 unsigned count) override {
        Message* slot = nullptr;
        for (auto& candidate : slots_) {
            if (candidate.id == id) {
                slot = &candidate;
                break;
            }
            if (!candidate.id && !slot && (flags & 1))
                slot = &candidate;
        }
        if (!slot || !id)
            return;
        if (flags & 1) {
            slot->id = id;
            slot->next = slot->size = 0;
        }
        if (slot->next != sequence || !slot->append(bytes, count)) {
            slot->id = 0;
            return;
        }
        ++slot->next;
        if (flags & 2) {
            handle(*slot);
            slot->id = 0;
        }
    }
    void pump(Dock& dock, uint64_t nowMs) {
        auto retry = session_.tick(nowMs);
        if (retry.operation != Operation::none)
            outbound_ = retry;
        if (dock.pending() || pumpApproval(dock, nowMs) || outbound_.operation == Operation::none ||
            session_.state() == State::blocked)
            return;
        char id[40], message[180];
        key(id, outbound_.sequence);
        const bool start = outbound_.operation == Operation::start;
        const int length = std::snprintf(
            message, sizeof(message),
            R"({"schema":"stackchan.event.v1","type":"conversation.%s","requestId":"%s","source":"headTouch","gesture":"%sSwipe"})",
            start ? "start" : "stop", id, start ? "forward" : "backward");
        const uint16_t frame = frameId_ == UINT16_MAX ? 1 : frameId_ + 1;
        if (length > 0 && size_t(length) < sizeof(message) &&
            dock.sendEventChunk(frame, 0, 3, reinterpret_cast<const uint8_t*>(message),
                                static_cast<unsigned>(length))) {
            frameId_ = frame;
            outbound_ = {};
        }
    }
};
} // namespace stackchan::usb
