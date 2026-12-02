#include "local_peer/peer.hpp"
#include "cJSON.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>

namespace stackchan::peer {
namespace {
constexpr size_t header = 18, chunk = 216, maxBytes = 2048;
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
using Printed = std::unique_ptr<char, decltype(&cJSON_free)>;
template <size_t N> bool bounded(const char (&s)[N]) {
    return std::memchr(s, 0, N);
}
uint32_t read32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (p[2] << 8) | p[3];
}
void write32(uint8_t* p, uint32_t v) {
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}
Json parse(std::string_view s) {
    // Bound cJSON recursion before passing a packet to the parser on the radio task.
    int depth = 0;
    bool quoted = false, escape = false;
    for (unsigned char c : s) {
        if (!c)
            return {nullptr, cJSON_Delete};
        if (escape) {
            escape = false;
            continue;
        }
        if (quoted && c == '\\') {
            escape = true;
            continue;
        }
        if (c == '"')
            quoted = !quoted;
        else if (!quoted && (c == '{' || c == '[') && ++depth > 32)
            return {nullptr, cJSON_Delete};
        else if (!quoted && (c == '}' || c == ']'))
            --depth;
    }
    const char* end{};
    Json json{cJSON_ParseWithLengthOpts(s.data(), s.size(), &end, 0), cJSON_Delete};
    if (json) {
        while (end < s.data() + s.size() && (*end == ' ' || *end == '\n' || *end == '\r' || *end == '\t'))
            ++end;
        if (end != s.data() + s.size())
            json.reset();
    }
    return json;
}
const char* field(const cJSON* j, const char* k) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, k));
}
} // namespace
void formatId(Address a, char (&out)[13]) {
    constexpr char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < 6; ++i) {
        out[2 * i] = hex[a[i] >> 4];
        out[2 * i + 1] = hex[a[i] & 15];
    }
    out[12] = 0;
}
uint32_t Session::allocate() {
    if (!++nextId_)
        ++nextId_;
    return nextId_;
}
int Session::open(const sc_peer_open& o, Address self, uint32_t seed) {
    std::lock_guard guard(lock_);
    if (active_ || !bounded(o.service) || !*o.service || !bounded(o.name) || !bounded(o.key) ||
        (*o.key && std::strlen(o.key) < 16))
        return SC_PEER_INVALID;
    if (o.transport > 2)
        return SC_PEER_NOT_SUPPORTED;
    active_ = true;
    keyed_ = *o.key;
    self_ = self;
    nextId_ = seed;
    hash_ = 2166136261u;
    std::strcpy(service_, o.service);
    std::strcpy(name_, o.name);
    for (unsigned char c : std::string_view(service_))
        hash_ = (hash_ ^ c) * 16777619u;
    if (!radio_.add(broadcast) || !discovery(2)) {
        close();
        return SC_PEER_TRANSPORT;
    }
    return SC_PEER_RESULT_OK;
}
void Session::close() {
    std::lock_guard guard(lock_);
    if (!active_)
        return;
    active_ = false;
    waitingId_ = used_ = head_ = 0;
    acked_ = unavailable_ = false;
    for (auto& p : peers_)
        if (*p.info.id) {
            radio_.remove(p.address);
            p = {};
        }
    for (auto& f : fragments_)
        f.until = 0;
    for (auto& d : delivered_)
        d.until = 0;
    radio_.remove(broadcast);
    changed_.notify_all();
}
bool Session::transmit(Address dest, uint8_t kind, uint8_t flags, uint32_t id, std::string_view payload) {
    if (payload.size() > maxBytes)
        return false;
    auto count = std::max<size_t>(1, (payload.size() + chunk - 1) / chunk);
    uint8_t wire[header + chunk]{'S', 'L', 'P', '1', kind, flags};
    write32(wire + 6, id);
    wire[11] = count;
    write32(wire + 12, hash_);
    for (unsigned i = 0; i < count; ++i) {
        auto part = payload.substr(i * chunk, chunk);
        wire[10] = i;
        wire[17] = part.size();
        if (!part.empty())
            std::memcpy(wire + header, part.data(), part.size());
        if (!radio_.send(dest, wire, header + part.size()))
            return false;
    }
    return true;
}
bool Session::discovery(uint8_t kind) {
    Json j{cJSON_CreateObject(), cJSON_Delete};
    if (!j || !cJSON_AddStringToObject(j.get(), "service", service_) ||
        (*name_ && !cJSON_AddStringToObject(j.get(), "name", name_)))
        return false;
    Printed text{cJSON_PrintUnformatted(j.get()), cJSON_free};
    return text && std::strlen(text.get()) <= chunk && transmit(broadcast, kind, 2, allocate(), text.get());
}
int Session::discover(sc_peer_list& list) {
    std::unique_lock lock(lock_);
    if (!active_)
        return SC_PEER_CLOSED;
    if (list.timeout_ms > 60000)
        return SC_PEER_INVALID;
    if (!discovery(1))
        return SC_PEER_TRANSPORT;
    changed_.wait_for(lock, std::chrono::milliseconds(list.timeout_ms), [&] { return !active_; });
    if (!active_)
        return SC_PEER_CLOSED;
    list.count = 0;
    for (auto& p : peers_)
        if (*p.info.id)
            list.peers[list.count++] = p.info;
    return SC_PEER_RESULT_OK;
}
Session::Peer* Session::remember(Address address, const char* name, bool secure, uint64_t now) {
    auto end = peers_.begin() + (keyed_ ? 6 : 19);
    auto p = std::find_if(peers_.begin(), end, [&](auto& v) { return *v.info.id && v.address == address; });
    if (p == end) {
        p = std::min_element(peers_.begin(), end, [](auto& a, auto& b) { return a.last < b.last; });
        if (*p->info.id)
            radio_.remove(p->address);
        *p = {};
        if (!radio_.add(address))
            return nullptr;
        p->address = address;
        formatId(address, p->info.id);
    }
    if (name && std::strlen(name) <= 32)
        std::strcpy(p->info.name, name);
    p->info.secure |= secure;
    p->last = std::max<uint64_t>(1, now);
    return &*p;
}
int Session::send(sc_peer_message& m, bool all) {
    std::unique_lock lock(lock_);
    if (!active_)
        return SC_PEER_CLOSED;
    if (!bounded(m.type) || !*m.type || !std::strcmp(m.type, "*") || !bounded(m.payload) ||
        (!all && !bounded(m.peer.id)))
        return SC_PEER_INVALID;
    auto body = parse(m.payload);
    Json j{cJSON_CreateObject(), cJSON_Delete};
    if (!body)
        return SC_PEER_INVALID;
    if (!j || !cJSON_AddStringToObject(j.get(), "service", service_) ||
        !cJSON_AddStringToObject(j.get(), "type", m.type) ||
        !cJSON_AddItemToObject(j.get(), "payload", body.get()))
        return SC_PEER_TRANSPORT;
    body.release();
    Printed text{cJSON_PrintUnformatted(j.get()), cJSON_free};
    if (!text)
        return SC_PEER_TRANSPORT;
    if (std::strlen(text.get()) > maxBytes)
        return SC_PEER_TOO_LARGE;
    uint32_t id = allocate();
    std::snprintf(m.message_id, sizeof(m.message_id), "%08lx", static_cast<unsigned long>(id));
    if (all)
        return transmit(broadcast, 3, 2, id, text.get()) ? SC_PEER_RESULT_OK : SC_PEER_TRANSPORT;
    if (std::strlen(m.peer.id) != 12 || waitingId_)
        return SC_PEER_INVALID;
    for (char* c = m.peer.id; *c; ++c) {
        if (*c >= 'a' && *c <= 'f')
            *c -= 32;
        if (!((*c >= '0' && *c <= '9') || (*c >= 'A' && *c <= 'F')))
            return SC_PEER_INVALID;
    }
    char own[13];
    formatId(self_, own);
    if (!std::strcmp(own, m.peer.id))
        return SC_PEER_INVALID;
    auto locate = [&] {
        return std::find_if(peers_.begin(), peers_.end(),
                            [&](auto& p) { return !std::strcmp(p.info.id, m.peer.id); });
    };
    auto p = locate();
    if (p == peers_.end()) {
        discovery(1);
        changed_.wait_for(lock, std::chrono::milliseconds(750),
                          [&] { return !active_ || locate() != peers_.end(); });
        p = locate();
        if (!active_)
            return SC_PEER_CLOSED;
        if (p == peers_.end())
            return SC_PEER_UNAVAILABLE;
    }
    waitingId_ = id;
    waitingPeer_ = p->address;
    acked_ = unavailable_ = false;
    for (m.attempts = 1; m.attempts <= 3; ++m.attempts) {
        transmit(waitingPeer_, 3, 1, id, text.get());
        changed_.wait_for(lock, std::chrono::milliseconds(250),
                          [&] { return !active_ || acked_ || unavailable_; });
        if (!active_ || acked_ || unavailable_)
            break;
    }
    waitingId_ = 0;
    return !active_       ? SC_PEER_CLOSED
           : unavailable_ ? SC_PEER_UNAVAILABLE
           : acked_       ? SC_PEER_RESULT_OK
                          : SC_PEER_TIMEOUT;
}
int Session::next(sc_peer_message& out) {
    std::lock_guard guard(lock_);
    if (!active_)
        return SC_PEER_CLOSED;
    if (!used_)
        return SC_PEER_UNAVAILABLE;
    out = inbox_[head_];
    head_ = (head_ + 1) % inbox_.size();
    --used_;
    return SC_PEER_RESULT_OK;
}
void Session::disconnected(Address address) {
    std::lock_guard guard(lock_);
    for (auto& p : peers_)
        if (p.address == address)
            p = {};
    for (auto& f : fragments_)
        if (f.sender == address)
            f.until = 0;
    for (auto& d : delivered_)
        if (d.sender == address)
            d.until = 0;
    if (waitingId_ && waitingPeer_ == address)
        unavailable_ = true;
    changed_.notify_all();
}
bool Session::ready() {
    std::lock_guard guard(lock_);
    return used_ != 0;
}
void Session::receive(Address sender, const uint8_t* d, size_t n, bool secure, uint64_t now) {
    std::lock_guard guard(lock_);
    if (!active_ || sender == self_ || !d || n < header || n > header + chunk || memcmp(d, "SLP1", 4) ||
        read32(d + 12) != hash_ || d[16] || n != header + d[17] || !d[11] || d[10] >= d[11])
        return;
    auto id = read32(d + 6);
    auto kind = d[4], flags = d[5], i = d[10], count = d[11];
    const char* payload = reinterpret_cast<const char*>(d + header);
    if (kind == 1 || kind == 2) {
        if (flags != 2 || count != 1)
            return;
        auto j = parse({payload, n - header});
        auto service = field(j.get(), "service");
        if (!service || std::strcmp(service, service_))
            return;
        if (!remember(sender, field(j.get(), "name"), false, now))
            return;
        changed_.notify_all();
        if (kind == 1)
            discovery(2);
        return;
    }
    if (kind == 4) {
        if (flags || count != 1 || n != header || !waitingId_ || id != waitingId_ || sender != waitingPeer_ ||
            (keyed_ && !secure))
            return;
        acked_ = true;
        remember(sender, nullptr, secure, now);
        changed_.notify_all();
        return;
    }
    if (kind != 3 || (flags != 1 && flags != 2) || (flags == 1 && keyed_ && !secure) || count > 10 ||
        (i + 1 < count && n != header + chunk) || i * chunk + n - header > maxBytes)
        return;
    auto f = std::find_if(fragments_.begin(), fragments_.end(),
                          [&](auto& e) { return e.until > now && e.sender == sender && e.id == id; });
    if (f == fragments_.end()) {
        f = std::min_element(fragments_.begin(), fragments_.end(),
                             [](auto& a, auto& b) { return a.until < b.until; });
        f->sender = sender;
        f->id = id;
        f->mask = 0;
        f->count = count;
        f->flags = flags;
        f->until = now + 2000;
    }
    if (count != f->count || flags != f->flags) {
        f->until = 0;
        return;
    }
    std::memcpy(f->bytes.data() + i * chunk, payload, n - header);
    f->mask |= 1u << i;
    if (i + 1 == count)
        f->lastSize = n - header;
    if (f->mask != (1u << count) - 1)
        return;
    f->until = 0;
    auto j = parse({f->bytes.data(), (count - 1) * chunk + f->lastSize});
    auto service = field(j.get(), "service"), type = field(j.get(), "type");
    auto body = cJSON_GetObjectItemCaseSensitive(j.get(), "payload");
    if (!service || std::strcmp(service, service_) || !type || !*type || !std::strcmp(type, "*") ||
        std::strlen(type) > 64 || !body)
        return;
    auto* p = remember(sender, nullptr, secure, now);
    if (!p)
        return;
    auto duplicate = std::any_of(delivered_.begin(), delivered_.end(),
                                 [&](auto& e) { return e.until > now && e.id == id && e.sender == sender; });
    if (!duplicate && used_ == inbox_.size())
        return;
    Printed json{duplicate ? nullptr : cJSON_PrintUnformatted(body), cJSON_free};
    if (!duplicate && (!json || std::strlen(json.get()) > maxBytes))
        return;
    if (flags == 1 && !transmit(sender, 4, 0, id, {}))
        return;
    if (duplicate)
        return;
    auto& out = inbox_[(head_ + used_) % inbox_.size()];
    out.peer = p->info;
    std::strcpy(out.type, type);
    std::strcpy(out.payload, json.get());
    std::snprintf(out.message_id, sizeof(out.message_id), "%08lx", static_cast<unsigned long>(id));
    auto slot = std::min_element(delivered_.begin(), delivered_.end(),
                                 [](auto& a, auto& b) { return a.until < b.until; });
    *slot = {sender, id, now + 30000};
    ++used_;
}
} // namespace stackchan::peer
