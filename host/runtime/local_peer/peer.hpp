#pragma once
#include "../../../stackchan-idf/sdk/include/stackchan/peer_abi.h"
#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

namespace stackchan::peer {
using Address = std::array<uint8_t, 6>;
inline constexpr Address broadcast{255, 255, 255, 255, 255, 255};
class Radio {
  public:
    virtual ~Radio() = default;
    virtual bool add(Address) = 0;
    virtual void remove(Address) = 0;
    virtual bool send(Address, const uint8_t*, size_t) = 0;
};
void formatId(Address, char (&)[13]);
class Session {
  public:
    explicit Session(Radio& radio) : radio_(radio) {}
    int open(const sc_peer_open&, Address self, uint32_t seed);
    void close();
    int discover(sc_peer_list&);
    int send(sc_peer_message&, bool all);
    int next(sc_peer_message&);
    bool ready();
    void disconnected(Address);
    void receive(Address sender, const uint8_t* data, size_t size, bool secure, uint64_t now);

  private:
    struct Peer {
        Address address{};
        sc_peer_info info{};
        uint64_t last{};
    };
    struct Partial {
        Address sender{};
        uint32_t id{};
        uint64_t until{};
        uint16_t mask{}, lastSize{};
        uint8_t count{}, flags{};
        std::array<char, 2160> bytes{};
    };
    struct Delivery {
        Address sender{};
        uint32_t id{};
        uint64_t until{};
    };
    Radio& radio_;
    std::recursive_mutex lock_;
    std::condition_variable_any changed_;
    bool active_{}, keyed_{};
    Address self_{}, waitingPeer_{};
    char service_[65]{}, name_[33]{};
    uint32_t hash_{}, nextId_{}, waitingId_{};
    bool acked_{}, unavailable_{};
    std::array<Peer, 19> peers_{};
    std::array<Partial, 8> fragments_{};
    std::array<Delivery, 64> delivered_{};
    std::array<sc_peer_message, 4> inbox_{};
    unsigned head_{}, used_{};
    uint32_t allocate();
    bool discovery(uint8_t kind);
    bool transmit(Address, uint8_t, uint8_t, uint32_t, std::string_view);
    Peer* remember(Address, const char*, bool, uint64_t);
};
} // namespace stackchan::peer
