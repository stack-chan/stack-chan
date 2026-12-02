#pragma once
#include "peer.hpp"
#include <cstring>
namespace stackchan::peer {
struct BleRecord {
    Address source, destination;
    uint8_t kind{}, length{};
    bool authenticated{};
    uint8_t payload[234]{}, tag[16]{};
};
size_t encodeRecord(const BleRecord&, uint8_t (&out)[272]);
class RecordDecoder {
    uint8_t buffer_[272]{};
    size_t used_{};

  public:
    void reset() { used_ = 0; }
    bool push(uint8_t byte, BleRecord& out);
};
} // namespace stackchan::peer
