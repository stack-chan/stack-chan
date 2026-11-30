#include "../../sdk/include/stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
struct Command {
    unsigned op, when;
    sc_pose pose{};
    sc_light light{};
    bool on{};
};
struct Host {
    unsigned now{}, due{}, fail{};
    bool torque{}, light{};
    std::vector<Command> commands;
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(self);
        bool failed = op == h.fail;
        if (failed) h.fail = 0;
        Command command{op, h.now};
        switch (op) {
        case SC_SCHEDULE: {
            uint32_t ms{};
            assert(size == sizeof(ms));
            std::memcpy(&ms, data, size);
            if (!failed) h.due = ms ? h.now + ms : 0;
            return failed ? SC_IO : SC_OK;
        }
        case SC_TORQUE: {
            uint32_t on{};
            assert(size == sizeof(on));
            std::memcpy(&on, data, size);
            command.on = on != 0;
            if (!failed) h.torque = command.on;
            break;
        }
        case SC_POSE:
            assert(size == sizeof(sc_pose) && h.torque);
            std::memcpy(&command.pose, data, size);
            break;
        case SC_LIGHT_ON: case SC_LIGHT_BLINK: case SC_LIGHT_RAINBOW: case SC_LIGHT_OFF:
            assert(size == sizeof(sc_light));
            std::memcpy(&command.light, data, size);
            assert(command.light.index == 0 && command.light.count == 12);
            if (!failed) h.light = op != SC_LIGHT_OFF;
            break;
        default: std::fprintf(stderr, "Unexpected operation %u\n", op); return SC_INVALID;
        }
        h.commands.push_back(command);
        return failed ? SC_IO : SC_OK;
    }
};
struct Guest {
    Host h;
    stackchan::mod_loader::Module mod;
    explicit Guest(const std::vector<uint8_t>& bytes) {
        assert(bytes.size() > 20 && mod.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
        assert(mod.event(SC_CONTEXT_CREATED));
    }
    bool fire() {
        assert(h.due > h.now);
        h.now = h.due;
        h.due = 0;
        return mod.event(SC_TIMER);
    }
    void close() {
        assert(mod.event(SC_CLOSE));
        assert(!h.due && !h.light && !h.torque);
        auto n = h.commands.size();
        assert(mod.event(SC_TIMER) && h.commands.size() == n && !h.due);
    }
};
}

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    Guest g(bytes);
    assert(!g.h.light && !g.h.torque && g.h.due == 1000);
    while (g.h.due) assert(g.fire());
    const auto& calls = g.h.commands;
    constexpr unsigned times[]{1000,1000,2200,3400,3400,3400,4600,7000,9400};
    constexpr unsigned ops[]{SC_TORQUE,SC_POSE,SC_POSE,SC_POSE,SC_TORQUE,SC_LIGHT_ON,
                             SC_LIGHT_BLINK,SC_LIGHT_RAINBOW,SC_LIGHT_OFF};
    assert(calls.size() == sizeof(times) / sizeof(times[0]));
    for (unsigned i = 0; i < calls.size(); ++i) {
        assert(calls[i].when == times[i] && calls[i].op == ops[i]);
        if (ops[i] == SC_POSE) assert(!calls[i].pose.roll && calls[i].pose.seconds == .5f);
    }
    assert(calls[0].on && !calls[4].on);
    assert(!calls[1].pose.yaw && !calls[1].pose.pitch && !calls[3].pose.yaw && !calls[3].pose.pitch);
    assert(calls[2].pose.yaw == .08f && calls[2].pose.pitch == -.06f);
    const auto& red = calls[5].light;
    const auto& green = calls[6].light;
    assert(red.r == 24 && !red.g && !red.b && !red.duration_ms);
    assert(!green.r && green.g == 24 && !green.b && green.duration_ms == 250);
    g.close();

    for (unsigned stage = 0; stage <= 6; ++stage) {
        Guest interrupted(bytes);
        for (unsigned i = 0; i < stage; ++i) assert(interrupted.fire());
        interrupted.close();
    }
    Guest servoError(bytes);
    servoError.h.fail = SC_POSE;
    assert(servoError.fire() && !servoError.h.torque && servoError.h.light && servoError.h.due == 2200);
    servoError.close();

    Guest timerError(bytes);
    timerError.h.fail = SC_SCHEDULE;
    assert(!timerError.fire() && !timerError.h.torque && !timerError.h.due);
    timerError.close();

    Guest lightError(bytes);
    for (int i = 0; i < 3; ++i) assert(lightError.fire());
    lightError.h.fail = SC_LIGHT_BLINK;
    assert(!lightError.fire() && !lightError.h.light && !lightError.h.torque);
    lightError.close();
    std::puts("PASS smoke timing, all seven interruption points, pose/timer/LED failures and stale events");
}
