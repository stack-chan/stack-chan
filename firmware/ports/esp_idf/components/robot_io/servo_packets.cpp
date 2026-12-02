#include "servo_drivers.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace stackchan::robot_io::servo {
namespace {
using Frame = std::array<uint8_t, 80>;
uint16_t crc(const uint8_t *data, size_t n) {
    uint16_t value = 0;
    while (n--) {
        value ^= uint16_t(*data++) << 8;
        for (int bit = 0; bit < 8; ++bit)
            value = uint16_t((value << 1) ^ ((value & 0x8000) ? 0x8005 : 0));
    }
    return value;
}
uint8_t parity(const uint8_t *data, size_t n) {
    uint8_t result = 0;
    while (n--)
        result ^= *data++;
    return result;
}
bool bytes(Wire &wire, uint8_t *data, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (!wire.next(data[i]))
            return false;
    return true;
}
bool seek(Wire &wire, const uint8_t *header, size_t n) {
    size_t matched = 0;
    for (uint8_t b; wire.next(b);) {
        if (b == header[matched]) {
            if (++matched == n)
                return true;
        } else if (b == header[0]) {
            matched = n == 4 && matched == 2 ? 2 : 1;
        } else
            matched = 0;
    }
    return false;
}
size_t packDxl(Frame &out, uint8_t id, uint8_t address, const uint8_t *src, size_t n) {
    out = {0xff, 0xff, 0xfd, 0, id, 0, 0};
    Frame body{uint8_t(src ? 3 : 2), address, 0};
    if (src)
        std::memcpy(body.data() + 3, src, n);
    else {
        body[3] = uint8_t(n);
        body[4] = 0;
    }
    size_t size = 7;
    for (size_t i = 0; i < (src ? n + 3 : 5); ++i) {
        out[size++] = body[i];
        if (i >= 2 && body[i] == 0xfd && body[i - 1] == 0xff && body[i - 2] == 0xff)
            out[size++] = 0xfd;
    }
    out[5] = uint8_t(size - 5);
    auto sum = crc(out.data(), size);
    out[size++] = uint8_t(sum);
    out[size++] = uint8_t(sum >> 8);
    return size;
}
bool receiveDxl(Wire &wire, uint8_t id, uint8_t *data, size_t count) {
    const uint8_t header[]{0xff, 0xff, 0xfd, 0};
    Frame frame{};
    std::copy_n(header, 4, frame.begin());
    while (seek(wire, header, 4)) {
        if (!bytes(wire, frame.data() + 4, 3))
            return false;
        const size_t length = frame[5] + (size_t(frame[6]) << 8);
        if (length < 3 || length > frame.size() - 7)
            continue;
        if (!bytes(wire, frame.data() + 7, length))
            return false;
        const size_t end = 7 + length - 2;
        if (frame[4] != id || frame[7] != 0x55 || length < 4 ||
            crc(frame.data(), end) != (frame[end] | (uint16_t(frame[end + 1]) << 8)))
            continue;
        if (frame[8])
            return false;
        size_t size = 0;
        for (size_t i = 9; i < end; ++i) {
            if (size < count)
                data[size] = frame[i];
            ++size;
            if (i >= 9 && frame[i - 2] == 0xff && frame[i - 1] == 0xff && frame[i] == 0xfd && i + 1 < end &&
                frame[i + 1] == 0xfd)
                ++i;
        }
        return size == count;
    }
    return false;
}
bool receiveRs(Wire &wire, uint8_t id, uint8_t *target, size_t count) {
    const uint8_t header[]{0xfd, 0xdf};
    Frame frame{};
    while (seek(wire, header, 2)) {
        if (!bytes(wire, frame.data(), 5))
            return false;
        const size_t size = size_t(frame[3]) * frame[4];
        if (size + 6 > frame.size())
            continue;
        if (!bytes(wire, frame.data() + 5, size + 1))
            return false;
        if (frame[0] != id || parity(frame.data(), size + 5) != frame[5 + size])
            continue;
        if (size < count)
            return false;
        if (count)
            std::memcpy(target, frame.data() + 5, count);
        return true;
    }
    return false;
}
} // namespace
bool PacketRegisters::exchange(uint8_t id, uint8_t address, const uint8_t *source, uint8_t *target,
                               size_t size) {
    if (id > 252 || !size || size > 32 || (!source && !target))
        return false;
    Frame frame{};
    if (protocol_ == Driver::dynamixel) {
        const auto n = packDxl(frame, id, address, source, size);
        return wire_.send(frame.data(), n) && receiveDxl(wire_, id, target, source ? 0 : size);
    }
    if (protocol_ != Driver::rs30x)
        return false;
    frame = {
        0xfa, 0xaf, id, uint8_t(source ? 3 : 9), uint8_t(source ? address : 0), uint8_t(source ? size : 0),
        1};
    const size_t end = 7 + (source ? size : 0);
    if (source)
        std::memcpy(frame.data() + 7, source, size);
    frame[end] = parity(frame.data() + 2, end - 2);
    return wire_.send(frame.data(), end + 1) && receiveRs(wire_, id, target, source ? 0 : size);
}
} // namespace stackchan::robot_io::servo
