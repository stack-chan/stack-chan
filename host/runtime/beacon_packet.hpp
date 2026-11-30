#pragma once
#include "../../stackchan-idf/sdk/include/stackchan/beacon_abi.h"
#include <cstddef>
#include <cstring>
namespace stackchan::peer {
inline void encodeBeacon(const sc_beacon& b, uint8_t (&wire)[25]) {
    wire[0] = b.company;
    wire[1] = b.company >> 8;
    wire[2] = 2;
    wire[3] = 21;
    std::memcpy(wire + 4, b.uuid, 16);
    wire[20] = b.major >> 8;
    wire[21] = b.major;
    wire[22] = b.minor >> 8;
    wire[23] = b.minor;
    wire[24] = uint8_t(b.tx_power);
}
inline bool decodeBeacon(const uint8_t* data, size_t n, sc_beacon& b) {
    if (n != 25 || data[2] != 2 || data[3] != 21)
        return false;
    b.company = uint16_t(data[0]) | (uint16_t(data[1]) << 8);
    std::memcpy(b.uuid, data + 4, 16);
    b.major = (uint16_t(data[20]) << 8) | data[21];
    b.minor = (uint16_t(data[22]) << 8) | data[23];
    b.tx_power = int8_t(data[24]);
    b.reserved = 0;
    return true;
}
class BeaconInbox {
    sc_beacon target_, ring_[8]{};
    unsigned head_{}, used_{};
    bool seen_{};
    uint16_t previous_{};

  public:
    explicit BeaconInbox(sc_beacon filter) : target_(filter) {}
    void offer(const uint8_t* data, size_t size) {
        sc_beacon b;
        if (!data || !decodeBeacon(data, size, b) || b.company != target_.company ||
            std::memcmp(b.uuid, target_.uuid, 16) || (seen_ && previous_ == b.major) || used_ == 8)
            return;
        seen_ = true;
        previous_ = b.major;
        ring_[(head_ + used_) % 8] = b;
        ++used_;
    }
    bool next(sc_beacon& b) {
        if (!used_)
            return false;
        b = ring_[head_];
        head_ = (head_ + 1) % 8;
        --used_;
        return true;
    }
};
} // namespace stackchan::peer
