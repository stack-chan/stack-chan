#include "../../../../host/targets/esp_idf/mdns_socket.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace stackchan::dnssd;
using namespace std::chrono_literals;
int main(int argc, char** argv) {
    assert(argc == 2);
    Socket socket;
    Service domain;
    assert(socket.open({127, 0, 0, 1}));
    sc_dns_service s{
        "stackchan",  "stackchan",
        "_http._tcp", 80,
        18,           {7, 'y', 'a', 'w', '=', '0', '.', '5', 9, 'p', 'i', 't', 'c', 'h', '=', '-', '.', '2'}};
    const bool wantConflict = !strcmp(argv[1], "conflict");
    bool advertising = wantConflict || !strcmp(argv[1], "publish");
    if (advertising) {
        assert(domain.beginClaim(s.host, {127, 0, 0, 1}, 0));
    } else {
        assert(domain.discover(s));
        assert(socket.send(domain.query()));
    }
    puts("ready");
    fflush(stdout);
    auto start = std::chrono::steady_clock::now();
    Datagram rx;
    unsigned probes = 0;
    while (std::chrono::steady_clock::now() - start < 4s) {
        auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                .count();
        if (domain.probeDue(ms)) {
            assert(domain.claimState() == SC_DNS_PENDING && socket.send(domain.probe()));
            ++probes;
        }
        if (wantConflict && domain.claimState() == SC_DNS_CONFLICT) {
            assert(!domain.published() && !domain.advertise(s));
            return 0;
        }
        if (advertising && !domain.published() && domain.claimState() == SC_DNS_READY) {
            assert(!wantConflict && probes == 3 && ms >= 750 && domain.advertise(s));
            assert(socket.send(domain.announce()));
        }
        if (socket.read(rx) > 0) {
            if (domain.receive(rx.bytes.data(), rx.used)) {
                assert(socket.send(domain.announce()));
                return 0;
            }
            if (!advertising && domain.next(s)) {
                assert(!strcmp(s.host, "other") && s.port == 80 && s.txt_size == 18 && s.txt[0] == 7);
                return 0;
            }
        }
        std::this_thread::sleep_for(5ms);
    }
    return 1;
}
