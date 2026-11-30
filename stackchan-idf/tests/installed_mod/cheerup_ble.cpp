#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/stk_ble_abi.h"
#include "stackchan/mod_loader.hpp"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
struct Host {
    sc_stk_sample latest{};
    std::vector<uint8_t> played;
    std::vector<sc_pose> poses;
    unsigned emotions{}, acquired{}, drained{}, released{}, torque{}, closed{};
    static int32_t call(void* self, uint32_t op, uint8_t* bytes, uint32_t len) {
        auto& h = *static_cast<Host*>(self);
        uint32_t value{};
        if (len >= sizeof(value))
            std::memcpy(&value, bytes, sizeof(value));
        switch (op) {
        case SC_STK_BLE_OPEN:
        case SC_SCHEDULE:
            return SC_OK;
        case SC_STK_BLE_READ:
            assert(len == sizeof(h.latest));
            std::memcpy(bytes, &h.latest, len);
            return SC_OK;
        case SC_TORQUE:
            h.torque = value;
            return SC_OK;
        case SC_POSE: {
            sc_pose p;
            std::memcpy(&p, bytes, sizeof(p));
            h.poses.push_back(p);
            return SC_OK;
        }
        case SC_EMOTION:
            h.emotions = value;
            return SC_OK;
        case SC_VOICE_TIMING:
            std::memset(bytes, 0, len);
            return SC_OK;
        case SC_AUDIO_ACQUIRE:
            ++h.acquired;
            return SC_OK;
        case SC_AUDIO_WRITE:
            assert(value == 44100);
            h.played.insert(h.played.end(), bytes + 4, bytes + len);
            return SC_OK;
        case SC_AUDIO_DRAIN:
            ++h.drained;
            return SC_OK;
        case SC_AUDIO_RELEASE:
            ++h.released;
            return SC_OK;
        case SC_STK_BLE_CLOSE:
            ++h.closed;
            return SC_OK;
        case SC_MAIN_CURRENT:
            std::memset(bytes, 0, len);
            return SC_OK;
        default:
            return SC_UNAVAILABLE;
        }
    }
    void pose(const char* json) {
        ++latest.revision;
        latest.length = std::strlen(json);
        assert(latest.length < sizeof(latest.json));
        std::memcpy(latest.json, json, latest.length + 1);
    }
};
static std::vector<uint8_t> readFile(const char* path) {
    std::ifstream stream(path, std::ios::binary);
    assert(stream);
    return {std::istreambuf_iterator<char>(stream), {}};
}
int main(int argc, char** argv) {
    assert(argc == 3);
    auto guest = readFile(argv[1]);
    auto wave = readFile(argv[2]);
    Host h;
    stackchan::mod_loader::Module mod;
    assert(mod.open(guest.data() + 20, guest.size() - 20, Host::call, &h));
    assert(mod.event(SC_CONTEXT_CREATED));
    h.latest.connection = 1;
    h.pose("{\"yaw\":0.5,\"pitch\":-0.25,\"emotion\":\"happy\",\"hooray\":true}");
    assert(mod.event(SC_TIMER));
    assert(h.torque == 1 && h.emotions == 3 && h.poses.front().yaw == .25f &&
           h.poses.front().pitch == -.125f);
    for (unsigned i = 0; i < 100; ++i)
        assert(mod.event(SC_TIMER));
    assert(h.acquired == 1 && h.released == 1 && h.drained == 1 && h.played.size() == 55296u * 2);
    assert(h.played.size() <= wave.size() &&
           std::search(wave.begin(), wave.end(), h.played.begin(), h.played.end()) != wave.end());
    h.latest = {};
    assert(mod.event(SC_TIMER));
    assert(h.torque == 0);
    assert(mod.event(SC_CLOSE));
    assert(h.closed == 1);
}
