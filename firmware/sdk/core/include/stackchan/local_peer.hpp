#pragma once
#include "stackchan/peer_abi.h"
namespace stackchan {
using PeerError = decltype(SC_PEER_INVALID);
template <class T> using PeerResult = Result<T, PeerError>;
using PeerStatus = PeerResult<Unit>;
using PeerHandler = void (*)(const sc_peer_message&, void*);
namespace peer_detail {
inline uint32_t generation{}, nextSubscription{};
inline bool opened{};
struct Entry {
    char type[65]{};
    PeerHandler fn{};
    void* context{};
    uint32_t id{};
};
inline Entry subscribers[8]{};
inline sc_peer_message received{};
inline PeerStatus call(unsigned op, void* buffer = nullptr, uint32_t size = 0) {
    auto code = stackchan_call(op, buffer, size);
    return code == 0 ? PeerStatus::ok({})
                     : PeerStatus::err(static_cast<PeerError>(code < 0 ? int(SC_PEER_TRANSPORT) : code));
}
inline bool equal(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
inline void receive() {
    if (!opened || !call(SC_PEER_NEXT, &received, sizeof(received)).isOk())
        return;
    auto initial = generation;
    uint32_t ids[8];
    for (unsigned i = 0; i < 8; ++i)
        ids[i] = subscribers[i].id;
    for (unsigned i = 0; i < 8 && opened && initial == generation; ++i) {
        const auto& e = subscribers[i];
        if (ids[i] && e.id == ids[i] && (equal(e.type, "*") || equal(e.type, received.type)))
            e.fn(received, e.context);
    }
}
} // namespace peer_detail
struct LocalPeerSession {
    uint32_t generation{};
    bool active() const { return peer_detail::opened && generation == peer_detail::generation; }
    PeerStatus discover(sc_peer_list& list, uint32_t timeoutMs = 750) const {
        if (!active())
            return PeerStatus::err(SC_PEER_CLOSED);
        list.timeout_ms = timeoutMs;
        return peer_detail::call(SC_PEER_DISCOVER, &list, sizeof(list));
    }
    PeerStatus send(sc_peer_message& m) const {
        return active() ? peer_detail::call(SC_PEER_SEND, &m, sizeof(m)) : PeerStatus::err(SC_PEER_CLOSED);
    }
    PeerStatus broadcast(sc_peer_message& m) const {
        return active() ? peer_detail::call(SC_PEER_BROADCAST, &m, sizeof(m))
                        : PeerStatus::err(SC_PEER_CLOSED);
    }
    PeerResult<uint32_t> subscribe(Text type, PeerHandler fn, void* ctx = nullptr) const {
        if (!active())
            return PeerResult<uint32_t>::err(SC_PEER_CLOSED);
        if (!fn || !type.data || !type.size || type.size > 64)
            return PeerResult<uint32_t>::err(SC_PEER_INVALID);
        for (auto& e : peer_detail::subscribers)
            if (!e.id) {
                if (!++peer_detail::nextSubscription)
                    ++peer_detail::nextSubscription;
                detail::copy(e.type, type.data, type.size);
                e.type[type.size] = 0;
                e.id = peer_detail::nextSubscription;
                e.fn = fn;
                e.context = ctx;
                return PeerResult<uint32_t>::ok(e.id);
            }
        return PeerResult<uint32_t>::err(SC_PEER_TRANSPORT);
    }
    void unsubscribe(uint32_t id) const {
        if (active())
            for (auto& e : peer_detail::subscribers)
                if (e.id == id)
                    e.id = 0;
    }
    PeerStatus close() const {
        if (!active())
            return PeerStatus::ok({});
        auto result = peer_detail::call(SC_PEER_CLOSE);
        peer_detail::opened = false;
        for (auto& e : peer_detail::subscribers)
            e.id = 0;
        return result;
    }
};
struct LocalPeer {
    PeerStatus id(char (&id)[13]) const { return peer_detail::call(SC_PEER_ID, id, sizeof(id)); }
    PeerResult<LocalPeerSession> open(const sc_peer_open& options) const {
        auto r = peer_detail::call(SC_PEER_OPEN, const_cast<sc_peer_open*>(&options), sizeof(options));
        if (r.isErr())
            return PeerResult<LocalPeerSession>::err(r.error());
        if (!++peer_detail::generation)
            ++peer_detail::generation;
        peer_detail::opened = true;
        return PeerResult<LocalPeerSession>::ok({peer_detail::generation});
    }
};
} // namespace stackchan
