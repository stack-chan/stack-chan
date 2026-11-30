#include "../../../sdk/include/stackchan/dnssd_abi.h"
#include "../../../sdk/include/stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
struct Host {
    bool sensed{}, claimed{}, advertised{}, torque{};
    uint32_t claimState{SC_DNS_PENDING};
    unsigned updates{}, poses{};
    sc_dns_service current{};
    static int32_t call(void* p, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(p);
        switch (op) {
        case SC_DNS_CLAIM: {
            assert(size == sizeof(sc_dns_claim));
            sc_dns_claim claim;
            std::memcpy(&claim, data, size);
            assert(std::strcmp(claim.host, "stackchan") == 0);
            h.claimed = h.claimState == SC_DNS_READY;
            claim.state = h.claimState;
            std::memcpy(data, &claim, size);
            break;
        }
        case SC_DNS_ADVERTISE:
            assert(h.claimed);
            h.advertised = true;
            break;
        case SC_DNS_UPDATE:
            assert(h.advertised && size == sizeof(h.current));
            ++h.updates;
            std::memcpy(&h.current, data, size);
            break;
        case SC_DNS_NEXT:
            assert(size == sizeof(h.current));
            std::memcpy(data, &h.current, size);
            break;
        case SC_MOTION_SENSE:
            h.sensed = true;
            break;
        case SC_MOTION_GET_POSE: {
            assert(h.sensed && size == sizeof(sc_pose));
            sc_pose pose{.5f, -.25f, 0, 0};
            std::memcpy(data, &pose, size);
            break;
        }
        case SC_TORQUE: {
            uint32_t n{};
            assert(size == sizeof(n));
            std::memcpy(&n, data, size);
            h.torque = n;
            break;
        }
        case SC_POSE: {
            sc_pose pose{};
            assert(h.torque && size == sizeof(pose));
            std::memcpy(&pose, data, size);
            assert(pose.yaw == .5f && pose.pitch == -.25f && pose.seconds == .1f);
            ++h.poses;
            break;
        }
        case SC_SCHEDULE:
        case SC_DNS_DISCOVER:
        case SC_DNS_CLOSE:
            break;
        default:
            std::fprintf(stderr, "Unknown operation %u\n", op);
            return SC_INVALID;
        }
        return SC_OK;
    }
};
struct Guest {
    std::vector<uint8_t> bytes;
    stackchan::mod_loader::Module mod;
    Guest(const char* path, Host& host) {
        std::ifstream file(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(file), {});
        assert(bytes.size() > 20 && mod.open(bytes.data() + 20, bytes.size() - 20, Host::call, &host));
        event(SC_CONTEXT_CREATED);
    }
    void event(unsigned id) {
        if (!mod.event(id)) {
            std::fprintf(stderr, "event %u: %s\n", id, mod.error());
            std::abort();
        }
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 3);
    Host host;
    Guest main(argv[1], host), follow(argv[2], host);
    main.event(SC_TIMER);
    assert(!host.advertised && !host.sensed);
    host.claimState = SC_DNS_READY;
    main.event(SC_TIMER);
    main.event(SC_TIMER);
    assert(host.updates == 1 && host.current.txt_size);
    follow.event(SC_TIMER);
    assert(host.poses == 1 && host.torque);
    host.current.name[0] = 'x';
    follow.event(SC_TIMER);
    assert(host.poses == 1);
    host.current.name[0] = 's';
    host.current.txt[5] = 'N';
    follow.event(SC_TIMER);
    assert(host.poses == 1);
    follow.event(SC_CLOSE);
    main.event(SC_CLOSE);
    assert(!host.torque);
    Host conflicted;
    conflicted.claimState = SC_DNS_CONFLICT;
    Guest conflictGuest(argv[1], conflicted);
    conflictGuest.event(SC_TIMER);
    assert(!conflicted.advertised && !conflicted.sensed);
    conflictGuest.event(SC_CLOSE);
    std::puts("PASS paired wasm3 mimic MODs, change-only pose TXT, invalid TXT, follower torque release");
}
