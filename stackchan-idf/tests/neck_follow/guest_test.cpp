#include "../../sdk/include/stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

struct Host {
    bool torque{};
    unsigned reads{}, delay{}, fail{};
    sc_pose measurement{.02f, -.1f, 0, 0};
    std::vector<sc_pose> goals;
    static int32_t call(void* user, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(user);
        if (op == h.fail) {
            h.fail = 0;
            return SC_IO;
        }
        switch (op) {
        case SC_DRAWER_ADD:
        case SC_DRAWER_REMOVE:
            return SC_OK;
        case SC_TORQUE: {
            uint32_t value;
            assert(size == sizeof(value));
            std::memcpy(&value, data, size);
            h.torque = value;
            return SC_OK;
        }
        case SC_SCHEDULE:
            assert(size == sizeof(h.delay));
            std::memcpy(&h.delay, data, size);
            return SC_OK;
        case SC_MOTION_GET_POSE:
            assert(h.torque && size == sizeof(sc_pose));
            ++h.reads;
            std::memcpy(data, &h.measurement, size);
            return SC_OK;
        case SC_POSE: {
            sc_pose goal;
            assert(h.torque && size == sizeof(goal));
            std::memcpy(&goal, data, size);
            h.goals.push_back(goal);
            return SC_OK;
        }
        default:
            return SC_INVALID;
        }
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input), {}};
    for (unsigned scenario = 0; scenario < 6; ++scenario) {
        Host h;
        if (scenario == 1)
            h.measurement.pitch = -.6f;
        stackchan::mod_loader::Module mod;
        assert(bytes.size() > 20 && mod.open(bytes.data() + 20, bytes.size() - 20, Host::call, &h));
        assert(mod.event(SC_CONTEXT_CREATED) && !h.torque && !h.delay);
        auto press = [&] { return mod.event(SC_DRAWER_ACTION_BASE + 1); };
        assert(press() && !h.torque && h.goals.empty() && h.reads == 1);
        if (scenario == 2)
            h.fail = SC_POSE;
        if (scenario == 3)
            h.fail = SC_SCHEDULE;
        if (scenario == 2 || scenario == 3) {
            assert(!press() && !h.torque && !h.delay);
            continue;
        }
        assert(press() && h.torque && h.goals.size() == 1);
        if (scenario == 4) {
            h.fail = SC_MOTION_GET_POSE;
            assert(!mod.event(SC_TIMER) && !h.torque && !h.delay);
            continue;
        }
        if (scenario == 5) {
            assert(mod.event(SC_CLOSE) && !h.torque && !h.delay);
            continue;
        }
        for (unsigned i = 0; i < 20; ++i)
            assert(h.delay == 34 && mod.event(SC_TIMER));
        assert(!h.torque && !h.delay && h.reads == 22 && h.goals.size() == 2);
        assert(std::abs(h.goals[0].pitch - h.measurement.pitch - (scenario == 1 ? .16f : -.16f)) < 1e-6f);
        assert(h.goals[1].pitch == h.measurement.pitch && h.goals[1].yaw == h.measurement.yaw);
        assert(h.goals[0].seconds == .2f && h.goals[1].seconds == .2f);
    }
}
