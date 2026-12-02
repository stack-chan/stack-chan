#include "mdns_socket.hpp"
#ifdef ESP_PLATFORM
#include "lwip/inet.h"
#include "lwip/sockets.h"
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
namespace stackchan::dnssd {
Socket::~Socket() {
    if (fd_ >= 0)
        ::close(fd_);
}
bool Socket::open(Ip ip) {
    if (fd_ >= 0)
        return false;
    fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0)
        return false;
    int yes = 1;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(5353);
    ip_mreq channel{};
    channel.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
    std::memcpy(&channel.imr_interface, ip.data(), 4);
    unsigned char ttl = 255;
    return setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == 0 &&
           bind(fd_, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0 &&
           setsockopt(fd_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &channel, sizeof(channel)) == 0 &&
           setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_IF, &channel.imr_interface, sizeof(in_addr)) == 0 &&
           setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) == 0 &&
           fcntl(fd_, F_SETFL, O_NONBLOCK) == 0;
}
bool Socket::send(const Datagram& d) {
    if (!d.used)
        return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(5353);
    dst.sin_addr.s_addr = inet_addr("224.0.0.251");
    return sendto(fd_, d.bytes.data(), d.used, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) ==
           ssize_t(d.used);
}
int Socket::read(Datagram& d) {
    auto n = recv(fd_, d.bytes.data(), d.bytes.size(), 0);
    d.used = n > 0 ? size_t(n) : 0;
    return n;
}
} // namespace stackchan::dnssd
