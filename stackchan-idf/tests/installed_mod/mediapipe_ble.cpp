#include "../../sdk/include/stackchan/hand_pose_abi.h"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/peer_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
struct Host {
    uint64_t time = 100;
    bool opened{}, closed{}, torque{};
    unsigned mood = 9, poseCount{}, handsCount{};
    sc_peer_message next{};
    sc_pose pose{};
    sc_hand_pair hands{};
    float eyes[2]{}, mouth{};
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t n) {
        auto& h = *static_cast<Host*>(self);
        switch (op) {
        case SC_PEER_OPEN: {
            sc_peer_open o;
            std::memcpy(&o, data, sizeof(o));
            assert(o.transport == 2 && !std::strcmp(o.service, "tech.stackchan.demos.mediapipe") &&
                   !std::strcmp(o.name, "stackchan-mediapipe"));
            h.opened = true;
            return 0;
        }
        case SC_PEER_NEXT:
            assert(n == sizeof(h.next));
            std::memcpy(data, &h.next, n);
            return 0;
        case SC_PEER_CLOSE:
            h.closed = true;
            return 0;
        case SC_VOICE_TIMING: {
            sc_voice_timing t{};
            t.now_us = h.time;
            std::memcpy(data, &t, sizeof(t));
            return 0;
        }
        case SC_TORQUE: {
            uint32_t v;
            std::memcpy(&v, data, sizeof(v));
            h.torque = v != 0;
            break;
        }
        case SC_POSE:
            std::memcpy(&h.pose, data, sizeof(h.pose));
            ++h.poseCount;
            break;
        case SC_EMOTION:
            std::memcpy(&h.mood, data, sizeof(h.mood));
            break;
        case SC_EYE: {
            sc_eye e;
            std::memcpy(&e, data, sizeof(e));
            assert(e.eye < 2);
            h.eyes[e.eye] = e.open;
            break;
        }
        case SC_MOUTH:
            std::memcpy(&h.mouth, data, sizeof(h.mouth));
            break;
        case SC_HAND_PAIR:
            std::memcpy(&h.hands, data, sizeof(h.hands));
            ++h.handsCount;
            break;
        case SC_SCHEDULE:
        case SC_MAIN_CURRENT:
            return SC_OK;
        default:
            return SC_UNAVAILABLE;
        }
        return SC_OK;
    }
    void packet(const char* json) {
        const size_t n = std::strlen(json);
        assert(n < sizeof(next.payload));
        next = {};
        std::memcpy(next.type, "tracking.update", sizeof("tracking.update"));
        std::memcpy(next.payload, json, n + 1);
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> wasm{std::istreambuf_iterator<char>(f), {}};
    Host h;
    stackchan::mod_loader::Module mod;
    assert(wasm.size() > 20 && mod.open(wasm.data() + 20, wasm.size() - 20, Host::call, &h));
    assert(mod.event(SC_CONTEXT_CREATED) && h.opened);
    auto send = [&](const char* p) {
        h.packet(p);
        auto ok = mod.event(SC_PEER_READY);
        if (!ok)
            std::fprintf(stderr, "tracking input %s: %s\n", p, mod.error());
        assert(ok);
    };
    auto tick = [&] { assert(mod.event(SC_TIMER)); };
    send("[4,7,500,-300,1,32,-32,2,7,-129,64,128,255]");
    send("[4,0,600,200]");
    tick();
    assert(h.torque && h.pose.yaw == .6f && h.pose.pitch == .2f && h.pose.seconds == .12f && h.mood == 3 &&
           h.mouth == 1);
    assert(h.hands.left.visible && !h.hands.right.visible && h.hands.left.x == 260 && h.hands.left.y == 60 &&
           h.hands.left.shape == 2 && h.hands.left.eighth_turns == 7);
    assert(std::abs(h.eyes[0] - 64.f / 255) < .001f && std::abs(h.eyes[1] - 128.f / 255) < .001f);
    auto calls = h.poseCount;
    send("[4,0,99999,0]");
    send("[2,4,0,0,0,0,0]");
    send("[3,2,0,0,-129]");
    tick();
    assert(calls == h.poseCount);
    send("[2,2,null,null,-1,255,255,3]");
    tick();
    assert(!h.hands.left.visible && h.hands.right.x == 276 && h.hands.right.y == 196);
    send("[3,2,50,-100,-128,128,0,1,-129]");
    tick();
    assert(h.hands.left.x == 44 && h.hands.left.y == 196 && h.hands.left.eighth_turns == 1);
    send("{\"version\":1,\"face\":{\"yaw\":9,\"pitch\":-4,\"emotion\":\"neutral\"},\"hands\":{\"left\":null,"
         "\"right\":{\"x\":0.5,\"y\":0.5,\"fingerCount\":1}}}");
    tick();
    assert(h.pose.yaw == .75f && h.pose.pitch < -1.57f && h.mood == 0 && h.hands.right.x == 160 &&
           h.hands.right.y == 120 && h.hands.right.shape == 1);
    send("{\"version\":1,\"face\":{\"yaw\":0.12345678901234567,\"pitch\":0.9876543210987654,\"emotion\":"
         "\"happy\"},\"hands\":{\"left\":{\"x\":0.4197343878146184,\"y\":0.2525889963989449,\"fingerCount\":"
         "2},\"right\":{\"x\":0.8523521325432123,\"y\":0.8413225343523205,\"fingerCount\":1}}}");
    tick();
    assert(h.hands.left.visible && h.hands.right.visible && h.mood == 3);
    send("[4,7,-750,-1571,1,-128,-128,3,7,128,128,3,7,255,255,255]");
    tick();
    assert(h.hands.left.x == 44 && h.hands.right.x == 276 && h.hands.left.eighth_turns == 7);
    h.time += 999999;
    tick();
    assert(h.torque);
    ++h.time;
    tick();
    assert(!h.torque && h.mood == 0 && !h.hands.right.visible && h.mouth == 0 && h.eyes[0] == 1 &&
           h.eyes[1] == 1);
    auto cleared = h.handsCount;
    tick();
    assert(h.handsCount == cleared);
    assert(mod.event(SC_CLOSE) && h.closed);
}
