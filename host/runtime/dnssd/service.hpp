#pragma once
#include "../../../stackchan-idf/sdk/include/stackchan/dnssd_abi.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace stackchan::dnssd {
using Ip = std::array<uint8_t, 4>;
struct Datagram {
    std::array<uint8_t, 1460> bytes{};
    size_t used{};
};
class Service {
    char host_[64]{};
    sc_dns_service ad_{}, watch_{}, latest_{};
    Ip ip_{};
    bool claimed_{}, conflict_{}, fresh_{}, found_{};
    int64_t nextProbeMs_{};
    unsigned probesSent_{};

  public:
    bool beginClaim(const char* host, Ip, int64_t firstProbeMs);
    uint32_t claimState() const;
    bool probeDue(int64_t nowMs);
    bool advertise(const sc_dns_service&);
    bool update(const sc_dns_service&);
    bool discover(const sc_dns_service&);
    bool next(sc_dns_service&);
    bool published() const { return claimed_ && ad_.port; }
    Datagram probe() const;
    Datagram announce(uint32_t ttl = 120) const;
    Datagram query() const;
    bool receive(const uint8_t*, size_t);
};
} // namespace stackchan::dnssd
