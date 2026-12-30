#pragma once
#include "stackchan/live_abi.h"
#include "stackchan/mod_abi.h"
#include <cstring>
#include <string_view>

namespace stackchan::live {
// The MOD and worker access one call's exchange under eventLock.
class Exchange {
    enum class Stage { creating, offered, awaitingAnswer, answered, active };
    Stage stage = Stage::creating;
    sc_live_offer local{};
    sc_live_answer remote{};
    struct Queue {
        static constexpr unsigned capacity = 8;
        sc_live_message items[capacity]{};
        unsigned head{}, count{};
        bool push(std::string_view text) {
            if (count == capacity || text.empty() || text.size() >= sizeof(items[0].text) ||
                text.find('\0') != text.npos)
                return false;
            auto& item = items[(head + count++) % capacity];
            memcpy(item.text, text.data(), text.size());
            item.text[text.size()] = 0;
            return true;
        }
        const char* front() const { return count ? items[head].text : nullptr; }
        void pop() {
            head = (head + 1) % capacity;
            --count;
        }
    } incoming, outgoing;
    bool channel{}, activated{};
    int capture = -1;

  public:
    const bool raw, deferAudio;
    explicit Exchange(uint32_t rawChannel)
        : raw(rawChannel != 0), deferAudio(rawChannel == SC_LIVE_RAW_PRECONNECT) {}
    bool publish(std::string_view sdp) {
        if (stage != Stage::creating || sdp.size() >= sizeof(local.sdp) || sdp.substr(0, 3) != "v=0" ||
            sdp.find('\0') != sdp.npos)
            return false;
        memcpy(local.sdp, sdp.data(), sdp.size());
        local.bytes = sdp.size();
        stage = Stage::offered;
        return true;
    }
    const sc_live_answer* takeAnswer() {
        if (stage != Stage::answered)
            return nullptr;
        stage = Stage::active;
        return &remote;
    }
    void channelOpened() { channel = true; }
    bool receive(std::string_view text) { return incoming.push(text); }
    const char* pending() const { return outgoing.front(); }
    void sent() { outgoing.pop(); }
    int takeCapture() {
        int result = capture;
        capture = -1;
        return result;
    }
    int32_t request(uint32_t op, void* data, uint32_t size) {
        if (!data)
            return SC_INVALID;
        if (op == SC_LIVE_OFFER && size == sizeof(local)) {
            if (stage != Stage::offered)
                return SC_LIMIT;
            memcpy(data, &local, sizeof(local));
            stage = Stage::awaitingAnswer;
            return SC_OK;
        }
        if (op == SC_LIVE_ANSWER && size == sizeof(remote)) {
            if (stage != Stage::awaitingAnswer)
                return SC_INVALID;
            memcpy(&remote, data, sizeof(remote));
            if (memcmp(remote.sdp, "v=0", 3) || !memchr(remote.sdp, 0, sizeof(remote.sdp)) ||
                !memchr(remote.session_id, 0, sizeof(remote.session_id)) || (!raw && !remote.session_id[0]))
                return SC_INVALID;
            stage = Stage::answered;
            return SC_OK;
        }
        if (!raw)
            return SC_INVALID;
        if (op == SC_LIVE_RECEIVE && size == sizeof(sc_live_message)) {
            auto* text = incoming.front();
            if (!text)
                return SC_LIMIT;
            memset(data, 0, size);
            memcpy(data, text, strlen(text));
            incoming.pop();
            return SC_OK;
        }
        if (op == SC_LIVE_SEND && size == sizeof(sc_live_message)) {
            auto* text = static_cast<const char*>(data);
            if (!*text || !memchr(text, 0, size))
                return SC_INVALID;
            return channel && outgoing.push(text) ? SC_OK : SC_LIMIT;
        }
        if (op == SC_LIVE_READY && size == sizeof(uint32_t)) {
            uint32_t value;
            memcpy(&value, data, sizeof(value));
            if (!channel || activated || value > 1)
                return SC_INVALID;
            activated = true;
            capture = int(value);
            return SC_OK;
        }
        return SC_INVALID;
    }
};
} // namespace stackchan::live
