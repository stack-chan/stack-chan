#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/websocket_abi.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace stackchan::websocket {
class WorkerInbox {
    using Fragments = bool (*)(void*, WorkerInbox&, unsigned, std::string_view, bool, bool);
    Fragments fragments_{};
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
    void stream(Fragments processor, void* context) {
        fragments_ = processor;
        context_ = context;
    }
    bool emit(uint32_t kind, std::string_view data) {
        if (!connected_ || data.size() > limit_)
            return false;
        queue(kind, const_cast<char*>(data.data()), data.size());
        return connected_;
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
            (!fragments_ && frameSize - offset > limit_ - used_) || (n && !data)) {
            finish(false);
            return;
        }
        if (fragments_) {
            offset_ += n;
            const bool complete = fin && offset_ == frameSize;
            if (!fragments_(context_, *this, opcode_, {n ? data : "", n}, complete, opcode && !offset))
                finish(false);
            if (complete)
                opcode_ = 0;
            return;
        }
        if (n)
            std::memcpy(incoming_ + used_, data, n);
        used_ += n;
        offset_ += n;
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

inline bool localXiaozhiHost(std::string_view host) {
    const auto asciiLower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; };
    constexpr std::string_view local = "localhost";
    if (host.size() == local.size() && std::equal(host.begin(), host.end(), local.begin(),
                                                  [&](char a, char b) { return asciiLower(a) == b; }))
        return true;
    unsigned parts[4]{};
    for (unsigned i = 0; i < 4; i++) {
        auto dot = host.find('.');
        auto group = host.substr(0, dot);
        if (group.empty() || group.size() > 3 || (group.size() > 1 && group.front() == '0') ||
            (i == 3) != (dot == host.npos))
            return false;
        for (char c : group) {
            if (c < '0' || c > '9')
                return false;
            parts[i] = parts[i] * 10 + unsigned(c - '0');
        }
        if (parts[i] > 255)
            return false;
        if (dot != host.npos)
            host.remove_prefix(dot + 1);
    }
    return parts[0] == 10 || parts[0] == 127 || (parts[0] == 169 && parts[1] == 254) ||
           (parts[0] == 172 && parts[1] >= 16 && parts[1] <= 31) || (parts[0] == 192 && parts[1] == 168);
}
inline bool validXiaozhiHeaders(std::string_view url, std::string_view headers) {
    const bool tls = url.substr(0, 6) == "wss://";
    if (!tls && url.substr(0, 5) != "ws://")
        return false;
    if (url.find_first_of("\r\n\0", 0, 3) != url.npos || url.find('#') != url.npos)
        return false;
    auto rest = url.substr(tls ? 6 : 5);
    auto authority = rest.substr(0, rest.find_first_of("/?"));
    if (authority.empty() || authority.find('@') != authority.npos)
        return false;
    auto host = authority.substr(0, authority.find(':'));
    if (host.empty())
        return false;
    if (!tls) {
        auto path = rest.substr(authority.size());
        auto hasSensitivePart = [](std::string_view part, bool query) {
            constexpr std::string_view names[] = {"accesstoken", "apikey",  "access_token",  "access-token",
                                                  "api_key",     "api-key", "authorization", "credential",
                                                  "key",         "secret",  "token",         "auth"};
            for (auto name : names) {
                if (part.size() != name.size())
                    continue;
                bool same = true;
                for (unsigned i = 0; i < name.size(); i++) {
                    auto c = part[i];
                    if (c >= 'A' && c <= 'Z')
                        c = char(c + ('a' - 'A'));
                    if (c != name[i]) {
                        same = false;
                        break;
                    }
                }
                if (same && (query ? name != "auth"
                                   : name == "credential" || name == "key" || name == "secret" ||
                                         name == "token" || name == "auth"))
                    return true;
            }
            return false;
        };
        bool query = false;
        while (!path.empty()) {
            auto first = path[0];
            path.remove_prefix(1);
            if (first == '?')
                query = true;
            auto end = path.find_first_of(query ? "&;" : "/?");
            auto part = path.substr(0, end);
            const auto eq = part.find('=');
            if ((!query || eq != part.npos) && hasSensitivePart(part.substr(0, eq), query))
                return false;
            if (end == path.npos)
                break;
            path.remove_prefix(end);
        }
    }
    unsigned flags = 0;
    while (!headers.empty()) {
        auto end = headers.find("\r\n");
        if (end == headers.npos)
            return false;
        auto line = headers.substr(0, end);
        headers.remove_prefix(end + 2);
        auto colon = line.find(": ");
        if (colon == line.npos)
            return false;
        auto name = line.substr(0, colon), value = line.substr(colon + 2);
        unsigned flag = name == "Protocol-Version" ? 1
                        : name == "Device-Id"      ? 2
                        : name == "Client-Id"      ? 4
                        : name == "Authorization"  ? 8
                                                   : 0;
        if (!flag || (flags & flag))
            return false;
        flags |= flag;
        if (flag == 1 && value != "1")
            return false;
        if (flag == 8) {
            if ((!tls && !localXiaozhiHost(host)) || value.substr(0, 7) != "Bearer ")
                return false;
            value.remove_prefix(7);
        }
        if (value.empty() || value.size() > (flag == 8 ? 4096u : 200u))
            return false;
        for (unsigned char c : value)
            if (c < 33 || c > 126)
                return false;
    }
    return (flags & 7) == 7;
}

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
