#include "../../components/robot_io/servo_drivers.hpp"
#include "installed_mod.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <deque>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace stackchan::robot_io::servo;
struct Exchange {
    std::string tx, rx;
};

class Peer final : public Wire {
  public:
    std::vector<Exchange> script;
    size_t sent{}, drop{};
    bool send(const uint8_t* bytes, size_t size) override {
        const auto& exchange = script.at(sent++);
        std::string packet;
        for (size_t i = 0; i < size; ++i) {
            char hex[3];
            std::snprintf(hex, sizeof(hex), "%02x", unsigned(bytes[i]));
            packet += hex;
        }
        assert(packet == exchange.tx && reply.empty());
        if (sent != drop)
            for (size_t i = 0; i < exchange.rx.size(); i += 2)
                reply.push_back(uint8_t(std::stoul(exchange.rx.substr(i, 2), nullptr, 16)));
        return true;
    }
    bool next(uint8_t& byte) override {
        if (reply.empty())
            return false;
        byte = reply.front();
        reply.pop_front();
        return true;
    }

  private:
    std::deque<uint8_t> reply;
};
} // namespace

void dynamixelRelease(InstalledMod& mod, stackchan::StackchanContext& context, bool partial) {
    using namespace stackchan::robot_io::servo;
    std::ifstream oracle(DYNAMIXEL_ORACLE);
    std::vector<Exchange> trace;
    for (Exchange e; oracle >> e.tx >> e.rx;)
        trace.push_back(e);
    assert(trace.size() == 34);
    Peer peer;
    peer.script.assign(trace.begin(), trace.begin() + (partial ? 9 : 18));
    peer.script.push_back(trace[0]); // pan torque off
    if (!partial)
        peer.script.push_back(trace[18]); // pan LED off after first tick
    peer.script.push_back(trace[2]);      // tilt torque off, even after a lost enable ACK
    peer.drop = partial ? 9 : 0;
    PacketRegisters registers(Driver::dynamixel, peer);
    SerialMotion motion(Driver::dynamixel, registers, 1, 2);
    context.motion = &motion;
    context.servoMaintenance = &motion;
    const auto startup = mod.start();
    std::fprintf(stderr, "startup=%s UART frames=%zu timer=%s\n",
                 startup == stackchan::mod_loader::Installed::loaded ? "loaded" : "rejected", peer.sent,
                 mod.timerDelayMs() ? "armed" : "none");
    if (partial) {
        assert(startup == stackchan::mod_loader::Installed::invalid);
    } else {
        assert(startup == stackchan::mod_loader::Installed::loaded && peer.sent == 11);
        auto delay = mod.timerDelayMs();
        assert(delay && *delay <= 1000);
        std::this_thread::sleep_for(std::chrono::milliseconds(*delay + 2));
        mod.fireTimer();
        assert(peer.sent == 18 && mod.timerDelayMs());
        mod.close();
    }
    assert(peer.sent == peer.script.size() && !mod.timerDelayMs());
    std::this_thread::sleep_for(std::chrono::milliseconds(1010));
    mod.fireTimer();
    mod.close();
    assert(peer.sent == peer.script.size() && !mod.timerDelayMs());
    std::printf("DYNAMIXEL %s: %zu frames including release, no additional TX after 1010 ms\n",
                partial ? "lost ACK 9" : "normal", peer.sent);
    context.motion = nullptr;
    context.servoMaintenance = nullptr;
}
