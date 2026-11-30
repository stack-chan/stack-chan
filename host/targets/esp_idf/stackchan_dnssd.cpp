#include "stackchan_dnssd.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "mdns_socket.hpp"
#include <cstring>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <memory>
#include <new>
namespace stackchan::dnssd {
namespace {
struct Runtime {
    Service service;
    Socket socket;
    Ip ip{};
    Datagram rx{};
    int64_t nextQuery{}, repeatAnnouncement{};
    bool probeFailed{};
    void poll() {
        for (int i = 0; i < 8 && socket.read(rx) > 0; ++i)
            if (service.receive(rx.bytes.data(), rx.used))
                socket.send(service.announce());
        auto now = esp_timer_get_time();
        if (!probeFailed && service.probeDue(now / 1000))
            probeFailed = !socket.send(service.probe());
        if (repeatAnnouncement && now >= repeatAnnouncement) {
            socket.send(service.announce());
            repeatAnnouncement = 0;
        }
        if (nextQuery && now >= nextQuery) {
            socket.send(service.query());
            nextQuery = now + 2000000;
        }
    }
};
std::unique_ptr<Runtime> runtime;
bool open() {
    if (runtime)
        return true;
    esp_netif_ip_info_t info{};
    auto net = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!net || esp_netif_get_ip_info(net, &info) != ESP_OK || !info.ip.addr)
        return false;
    auto r = std::unique_ptr<Runtime>(new (std::nothrow) Runtime);
    if (!r)
        return false;
    std::memcpy(r->ip.data(), &info.ip.addr, 4);
    if (!r->socket.open(r->ip))
        return false;
    runtime = std::move(r);
    return true;
}
} // namespace
bool active() {
    return bool(runtime);
}
void poll() {
    if (runtime)
        runtime->poll();
}
void closeHost() {
    if (runtime && runtime->service.published())
        runtime->socket.send(runtime->service.announce(0));
    runtime.reset();
}
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_DNS_CLOSE) {
        if (size)
            return SC_INVALID;
        closeHost();
        return SC_OK;
    }
    if (size != (op == SC_DNS_CLAIM ? sizeof(sc_dns_claim) : sizeof(sc_dns_service)))
        return SC_INVALID;
    if ((op == SC_DNS_CLAIM || op == SC_DNS_DISCOVER) && !open())
        return SC_UNAVAILABLE;
    if (!runtime)
        return SC_UNAVAILABLE;
    auto& r = *runtime;
    if (op == SC_DNS_CLAIM) {
        sc_dns_claim claim;
        std::memcpy(&claim, data, sizeof(claim));
        if (!std::memchr(claim.host, 0, sizeof(claim.host)) ||
            !r.service.beginClaim(claim.host, r.ip, esp_timer_get_time() / 1000 + esp_random() % 251))
            return SC_INVALID;
        if (r.probeFailed)
            return SC_IO;
        claim.state = r.service.claimState();
        std::memcpy(data, &claim, sizeof(claim));
        return SC_OK;
    }
    sc_dns_service s;
    std::memcpy(&s, data, size);
    switch (op) {
    case SC_DNS_ADVERTISE:
        if (!r.service.advertise(s))
            return SC_INVALID;
        r.repeatAnnouncement = esp_timer_get_time() + 1000000;
        return r.socket.send(r.service.announce()) ? SC_OK : SC_IO;
    case SC_DNS_UPDATE:
        if (!r.service.update(s))
            return SC_INVALID;
        return r.socket.send(r.service.announce()) ? SC_OK : SC_IO;
    case SC_DNS_DISCOVER:
        if (!r.service.discover(s))
            return SC_INVALID;
        r.nextQuery = esp_timer_get_time() + 1000000;
        return r.socket.send(r.service.query()) ? SC_OK : SC_IO;
    case SC_DNS_NEXT:
        r.poll();
        if (!r.service.next(s))
            return SC_BUSY;
        std::memcpy(data, &s, size);
        return SC_OK;
    default:
        return SC_INVALID;
    }
}
} // namespace stackchan::dnssd
