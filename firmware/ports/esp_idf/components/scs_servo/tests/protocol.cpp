#include "fake_uart.hpp"
#include "scs_servo/scs_servo.hpp"

#include <cassert>
#include <utility>
#include <vector>

using namespace stackchan::scs_servo;
using scs_hosttest::fake_uart;

namespace {
using Bytes = std::vector<std::uint8_t>;

Bytes packet(std::uint8_t id, std::uint8_t command, const Bytes& data = {}) {
    Bytes wire{0xff, 0xff, id, std::uint8_t(data.size() + 2), command};
    wire.insert(wire.end(), data.begin(), data.end());
    unsigned checksum = 0xff;
    for (std::size_t i = 2; i < wire.size(); ++i)
        checksum -= wire[i];
    wire.push_back(std::uint8_t(checksum));
    return wire;
}

void checkOwnership() {
    auto& uart = fake_uart();
    uart.reset();
    {
        auto first = ScsBus::create({1, 6, 7});
        auto second = ScsBus::create({2, 8, 9});
        assert(first && second && uart.released.empty());
        ScsBus moved(std::move(*first));
        moved = std::move(*second);
        assert(uart.released == std::vector<int>{1});
    }
    assert(uart.released == std::vector<int>({1, 2}));
}

void checkCommands() {
    auto& uart = fake_uart();
    uart.reset();
    auto bus = ScsBus::create({1, 6, 7});
    assert(bus);
    ScsServo servo{*bus, kPitchId};

    for (bool enabled : {true, false}) {
        uart.tx.clear();
        uart.push_rx(packet(kPitchId, 0));
        auto ack = servo.enable_torque(enabled);
        assert(ack && uart.tx == packet(kPitchId, 3, {0x28, std::uint8_t(enabled)}));
    }

    uart.tx.clear();
    uart.push_rx(packet(kPitchId, 0));
    auto ack = servo.write_goal_position(0x0123, 0x0234, 0x0345);
    assert(ack && uart.tx == packet(kPitchId, 3, {0x2a, 1, 0x23, 2, 0x34, 3, 0x45}));

    uart.tx.clear();
    uart.push_rx(packet(kPitchId, 0, {0x01, 0x23}));
    auto position = servo.read_present_position();
    assert(position && *position == 0x0123 && uart.tx == packet(kPitchId, 2, {0x38, 2}));
}

void checkResponses() {
    auto& uart = fake_uart();
    uart.reset();
    auto bus = ScsBus::create({1, 6, 7});
    assert(bus);
    ScsServo servo{*bus, kYawId};
    auto checkError = [&](const Bytes& response, ScsError expected) {
        uart.rx.clear();
        uart.push_rx(response);
        const auto position = servo.read_present_position();
        assert(!position && position.error() == expected);
    };
    checkError({}, ScsError::Timeout);
    checkError({0x00, 0xff, kYawId, 2}, ScsError::BadHeader);
    checkError({0xff, 0xff, kYawId, 1}, ScsError::BadLength);
    checkError(packet(kPitchId, 0), ScsError::IdMismatch);
    checkError(packet(kYawId, 0, {1}), ScsError::BadLength);
    checkError(packet(kYawId, 1), ScsError::ServoError);
    auto corrupt = packet(kYawId, 0, {1, 2});
    corrupt.back() ^= 1;
    checkError(corrupt, ScsError::ChecksumMismatch);
    corrupt.pop_back();
    checkError(corrupt, ScsError::Timeout);

    uart.tx_done_ok = false;
    checkError({}, ScsError::Timeout);
    uart.forced_write_return = 1;
    checkError({}, ScsError::UartInit);
}

void checkEcho() {
    auto& uart = fake_uart();
    uart.reset();
    auto bus = ScsBus::create({1, 6, 7, 1000000, 20, true});
    assert(bus);
    ScsServo servo{*bus, kYawId};
    auto echo = packet(kYawId, 1);
    uart.push_rx(echo);
    uart.push_rx(packet(kYawId, 0));
    const auto ping = servo.ping();
    assert(ping && uart.tx == echo && uart.rx.empty());
    uart.push_rx({0xff});
    const auto incomplete = servo.ping();
    assert(!incomplete && incomplete.error() == ScsError::Timeout);
}
} // namespace

int main() {
    checkOwnership();
    checkCommands();
    checkResponses();
    checkEcho();
}
