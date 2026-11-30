#include "../../host/runtime/beacon_packet.hpp"
#include <cassert>
using namespace stackchan::peer;
int main() {
    const uint8_t expected[]{0x4c, 0,    2,    0x15, 0xcf, 0xfd, 0x85, 0xbb, 0x67, 0xe0, 0x9c, 0xd4, 0xb2,
                             0xd0, 0xbe, 0x5a, 0x7e, 0xca, 0xc9, 0x15, 0x12, 0x34, 0,    2,    0xd8};
    sc_beacon p{0x4c, 0x1234, 2, {}, -40, 0};
    std::memcpy(p.uuid, expected + 4, 16);
    uint8_t actual[25];
    encodeBeacon(p, actual);
    assert(!std::memcmp(actual, expected, sizeof(actual)));
    sc_beacon decoded{};
    assert(decodeBeacon(actual, 25, decoded) && !std::memcmp(&p, &decoded, sizeof(p)));
    BeaconInbox inbox(p);
    inbox.offer(actual, 25);
    inbox.offer(actual, 25);
    actual[0] = 1;
    inbox.offer(actual, 25);
    actual[0] = 0x4c;
    actual[4] ^= 1;
    inbox.offer(actual, 25);
    actual[4] ^= 1;
    actual[21]++;
    inbox.offer(actual, 25);
    assert(inbox.next(decoded) && decoded.major == 0x1234);
    assert(inbox.next(decoded) && decoded.major == 0x1235 && !inbox.next(decoded));
    actual[3] = 22;
    assert(!decodeBeacon(actual, 25, decoded) && !decodeBeacon(actual, 24, decoded));
}
