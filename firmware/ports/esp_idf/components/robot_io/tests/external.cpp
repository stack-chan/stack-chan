#include "../servo_drivers.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

using namespace stackchan::robot_io;
using namespace stackchan::robot_io::servo;
using Bytes = std::vector<uint8_t>;

struct FakeUart final : Wire {
    Bytes request, reply, incoming;
    size_t offset{};
    bool send(const uint8_t *data, size_t n) override {
        assert(Bytes(data, data + n) == request);
        incoming = {0x11, 0x22};
        incoming.insert(incoming.end(), request.begin(), request.end());
        incoming.insert(incoming.end(), reply.begin(), reply.end());
        offset = 0;
        return true;
    }
    bool next(uint8_t &b) override {
        if (offset == incoming.size())
            return false;
        b = incoming[offset++];
        return true;
    }
};
struct FakeRegisters final : Registers {
    struct Write {
        uint8_t id, address;
        Bytes data;
    };
    Driver driver;
    int pan{}, tilt{};
    uint8_t failWrite{};
    std::vector<Write> writes;
    explicit FakeRegisters(Driver type) : driver(type) {}
    bool write(uint8_t id, uint8_t address, const uint8_t *data, size_t n) override {
        writes.push_back({id, address, Bytes(data, data + n)});
        return address != failWrite;
    }
    bool read(uint8_t id, uint8_t address, uint8_t *out, size_t n) override {
        const uint32_t v = uint32_t(id == 1 ? pan : tilt);
        std::fill_n(out, n, 0);
        if (driver == Driver::scservo) {
            assert(address == 56 && n == 2);
            out[0] = uint8_t(v >> 8);
            out[1] = uint8_t(v);
        } else {
            assert((driver == Driver::rs30x && !address && n == 18) ||
                   (driver == Driver::dynamixel && address == 132 && n == 4));
            for (size_t i = 0; i < std::min(n, size_t(4)); ++i)
                out[i] = uint8_t(v >> (8 * i));
        }
        return true;
    }
    bool seen(uint8_t id, uint8_t address, Bytes value) const {
        return std::any_of(writes.begin(), writes.end(), [&](const Write &w) {
            return w.id == id && w.address == address && w.data == value;
        });
    }
};
void uartFrames() {
    FakeUart uart;
    PacketRegisters dx(Driver::dynamixel, uart);
    uart.request = {255, 255, 253, 0, 1, 6, 0, 3, 64, 0, 1, 0xdb, 0x66};
    uart.reply = {255, 255, 253, 0, 1, 4, 0, 0x55, 0, 0xa1, 0x0c};
    const uint8_t torque = 1;
    assert(dx.write(1, 64, &torque, 1));
    uart.reply.back() ^= 1;
    assert(!dx.write(1, 64, &torque, 1));
    uart.request = {255, 255, 253, 0, 1, 7, 0, 2, 132, 0, 4, 0, 0x1d, 0x15};
    uart.reply = {255, 255, 253, 0, 2, 8, 0,    0x55, 0,   1,   0,   0,   0, 0x1c, 0x26, 255,
                  255, 253, 0,   1, 9, 0, 0x55, 0,    255, 255, 253, 253, 0, 0xd8, 0x9c};
    uint8_t response[18]{};
    assert(dx.read(1, 132, response, 4) && Bytes(response, response + 4) == Bytes({255, 255, 253, 0}));
    uart.reply.pop_back();
    assert(!dx.read(1, 132, response, 4));
    PacketRegisters rs(Driver::rs30x, uart);
    uart.request = {0xfa, 0xaf, 1, 3, 36, 1, 1, 1, 0x27};
    uart.reply = {0xfd, 0xdf, 1, 0, 36, 0, 1, 36};
    assert(rs.write(1, 36, &torque, 1));
    uart.request = {0xfa, 0xaf, 1, 9, 0, 0, 1, 9};
    uart.reply = {0xfd, 0xdf, 1, 0, 42, 18, 1, 0x9c, 0xff};
    uart.reply.resize(25, 0);
    uint8_t check = 0;
    for (size_t i = 2; i < uart.reply.size(); ++i)
        check ^= uart.reply[i];
    uart.reply.push_back(check);
    assert(rs.read(1, 0, response, 18) && response[0] == 0x9c && response[1] == 255);
    uart.reply.back() ^= 1;
    assert(!rs.read(1, 0, response, 18));
}
void serialServos() {
    constexpr double rad = 3.14159265358979323846 / 180.;
    FakeRegisters rs(Driver::rs30x);
    SerialMotion futaba(Driver::rs30x, rs, 1, 2);
    assert(futaba.setTorque(true) && rs.seen(1, 36, {1}) && rs.seen(2, 36, {1}));
    assert(futaba.setPose({{90 * rad, 60 * rad, 0}}, .50));
    assert(rs.seen(1, 30, {0x7c, 0xfc, 50, 0}) && rs.seen(2, 30, {6, 255, 50, 0}));
    rs.pan = -100;
    rs.tilt = 250;
    auto pose = futaba.getPose();
    assert(pose && std::abs(pose->rotation.y - 10 * rad) < 1e-5 &&
           std::abs(pose->rotation.p + 25 * rad) < 1e-5);

    FakeRegisters scs(Driver::scservo);
    SerialMotion feetech(Driver::scservo, scs, 1, 2);
    assert(feetech.setPose({}, .5));
    assert(scs.seen(1, 42, {2, 0, 1, 244}) && scs.seen(2, 42, {2, 0, 1, 244}));
    assert(feetech.setPose({}, 0) && scs.seen(2, 42, {2, 0}));
    assert(!feetech.setPose({}, 66));
    scs.pan = 512;
    scs.tilt = 512;
    assert(std::abs(feetech.getPose()->rotation.y + 10 * rad) < 1e-5);

    FakeRegisters dx(Driver::dynamixel);
    dx.pan = 4096 + 2048;
    dx.tilt = 2050;
    SerialMotion robotis(Driver::dynamixel, dx, 1, 2);
    assert(robotis.setTorque(true) && dx.seen(1, 64, {0}) && dx.seen(2, 11, {5}) &&
           dx.seen(1, 108, {20, 0, 0, 0}) && dx.seen(1, 112, {100, 0, 0, 0}));
    assert(robotis.setPose({{0, 60 * rad, 0}}, .5));
    dx.failWrite = 116;
    assert(!robotis.tick());
    dx.failWrite = 0;
    assert(robotis.tick());
    assert(dx.seen(1, 116, {0, 24, 0, 0}) && dx.seen(2, 116, {0x71, 8, 0, 0}));
    assert(dx.seen(1, 102, {40, 0}) && dx.seen(2, 102, {188, 1}));
    assert(robotis.getPose()->rotation.y == 0);
    assert(robotis.setTorque(false));
    robotis.detach();
    assert(dx.seen(1, 64, {0}) && dx.seen(2, 64, {0}));
    auto count = dx.writes.size();
    assert(robotis.tick() && dx.writes.size() == count);
}
void pwm() {
    constexpr double rad = 3.14159265358979323846 / 180.;
    assert(pwmDuty(0) == 456 && pwmDuty(180) == 2184);
    assert(pwmDuty(-20) == pwmDuty(0) && pwmDuty(270) == pwmDuty(180));
    PwmTrajectory path;
    assert(path.aim({{90 * rad, -60 * rad, 0}}, .5, 100));
    assert(path.tick(250100));
    auto middle = path.degrees(2, -1);
    assert(std::abs(middle[0] - 137) < 1e-6 && middle[1] == 64);
    assert(path.aim({}, .5, 250100) && path.tick(750100));
    assert(path.degrees(0, 0)[0] == 90 && !path.tick(750101));
    assert(path.aim({{180 * rad, 90 * rad, 0}}, 0, 800000) && path.tick(800000));
    assert(path.degrees(0, 0)[0] == 170 && path.degrees(0, 0)[1] == 100);
    assert(path.aim({}, 1, 850000));
    path.cancel();
    assert(!path.tick(900000));
    assert(!path.aim({{NAN, 0, 0}}, 1, 900000));
}
int main() {
    assert(driverFor("m5stackchan") == Driver::board && driverFor("none") == Driver::none &&
           driverFor("dynamixel") == Driver::dynamixel && driverFor("rs30x") == Driver::rs30x &&
           driverFor("scservo") == Driver::scservo && driverFor("pwm") == Driver::pwm &&
           driverFor("other") == Driver::invalid);
    assert(selectDriver("board", "rs30x", true) == Driver::board);
    assert(selectDriver("board", "pwm", false) == Driver::none);
    assert(selectDriver("preferences", "dynamixel", true) == Driver::dynamixel);
    assert(selectDriver("preferences", std::nullopt, true) == Driver::board);
    assert(selectDriver("preferences", "missing", true) == Driver::invalid);
    assert(selectDriver("none", "pwm", true) == Driver::none);
    uartFrames();
    serialServos();
    pwm();
}
