#pragma once
#include "../../../runtime/dnssd/service.hpp"

namespace stackchan::dnssd {
class Socket {
    int fd_ = -1;

  public:
    Socket() = default;
    Socket(const Socket&) = delete;
    ~Socket();
    bool open(Ip address);
    bool send(const Datagram&);
    int read(Datagram&);
};
} // namespace stackchan::dnssd
