#include "ble_record.hpp"
namespace stackchan::peer {
size_t encodeRecord(const BleRecord& r, uint8_t (&out)[272]) {
    if ((r.kind != 1 && r.kind != 2) || r.length > 234)
        return 0;
    std::memcpy(out, "SLB1", 4);
    out[4] = 1;
    out[5] = r.kind;
    out[6] = r.authenticated;
    out[7] = 0;
    std::memcpy(out + 8, r.source.data(), 6);
    std::memcpy(out + 14, r.destination.data(), 6);
    out[20] = 0;
    out[21] = r.length;
    std::memcpy(out + 22, r.payload, r.length);
    if (r.authenticated)
        std::memcpy(out + 22 + r.length, r.tag, 16);
    return 22 + r.length + (r.authenticated ? 16 : 0);
}
bool RecordDecoder::push(uint8_t byte, BleRecord& r) {
    buffer_[used_++] = byte;
    while (used_) {
        bool header = std::memcmp(buffer_, "SLB1", used_ < 4 ? used_ : 4) == 0;
        if (header && used_ >= 22)
            header = buffer_[4] == 1 && (buffer_[5] == 1 || buffer_[5] == 2) && buffer_[6] <= 1 &&
                     !buffer_[7] && !buffer_[20] && buffer_[21] <= 234;
        if (header)
            break;
        --used_;
        std::memmove(buffer_, buffer_ + 1, used_);
    }
    if (used_ < 22 || used_ < 22u + buffer_[21] + (buffer_[6] ? 16u : 0u))
        return false;
    r.kind = buffer_[5];
    r.authenticated = buffer_[6];
    r.length = buffer_[21];
    std::memcpy(r.source.data(), buffer_ + 8, 6);
    std::memcpy(r.destination.data(), buffer_ + 14, 6);
    std::memcpy(r.payload, buffer_ + 22, r.length);
    if (r.authenticated)
        std::memcpy(r.tag, buffer_ + 22 + r.length, 16);
    used_ = 0;
    return true;
}
} // namespace stackchan::peer
