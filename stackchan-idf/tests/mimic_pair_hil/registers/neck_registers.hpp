#pragma once
#include <array>
#include <cstdint>
#include <scs_servo/scs_bus.hpp>
#include <span>

namespace neck_probe {
using stackchan::scs_servo::ScsBus;
using stackchan::scs_servo::ScsError;
template <std::size_t N>
tl::expected<std::array<uint8_t, N>, ScsError> read(ScsBus& bus, uint8_t id, uint8_t start) {
    const std::array<uint8_t, 2> request{start, uint8_t(N)};
    std::array<uint8_t, N> bytes{};
    auto response = bus.transact(id, 0x02, request, bytes);
    if (!response)
        return tl::unexpected{response.error()};
    if (response->size() != N)
        return tl::unexpected{ScsError::BadLength};
    return bytes;
}
constexpr unsigned word(uint8_t hi, uint8_t lo) {
    return (unsigned(hi) << 8) | lo;
}
struct Snapshot {
    unsigned min, max, positiveDeadband, negativeDeadband, maxTorque, position, rawLoad, decivolts, celsius;
};
inline tl::expected<Snapshot, ScsError> sample(ScsBus& bus, uint8_t id) {
    auto limits = read<4>(bus, id, 9);
    if (!limits)
        return tl::unexpected{limits.error()};
    auto dead = read<2>(bus, id, 26);
    if (!dead)
        return tl::unexpected{dead.error()};
    auto torque = read<2>(bus, id, 16);
    if (!torque)
        return tl::unexpected{torque.error()};
    auto state = read<8>(bus, id, 56);
    if (!state)
        return tl::unexpected{state.error()};
    return Snapshot{word((*limits)[0], (*limits)[1]),
                    word((*limits)[2], (*limits)[3]),
                    (*dead)[0],
                    (*dead)[1],
                    word((*torque)[0], (*torque)[1]),
                    word((*state)[0], (*state)[1]),
                    word((*state)[4], (*state)[5]),
                    (*state)[6],
                    (*state)[7]};
}
} // namespace neck_probe
