#include "../../../host/runtime/websocket_messages.hpp"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/preference_abi.h"
#include "stackchan/mod_loader.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

struct Host {
    stackchan::websocket::Messages messages;
    std::string url;
    bool socket{}, torque{}, audio{}, servoAvailable{true};
    unsigned opens{}, closes{}, torqueOn{}, torqueOff{}, poses{}, emotion{}, acquires{}, writes{}, aborts{},
        delay{};
    float yaw{}, pitch{};
    uint32_t submitted{}, played{};
    static int32_t dispatch(void* context, uint32_t op, uint8_t* data, uint32_t size) {
        auto& h = *static_cast<Host*>(context);
        uint32_t n{};
        if (size == 4)
            std::memcpy(&n, data, 4);
        switch (op) {
        case SC_PREF_GET: {
            sc_preference pref{};
            assert(size >= sizeof(pref) + h.url.size());
            std::memcpy(&pref, data, sizeof(pref));
            assert(std::string(pref.domain) == "cheerup" && std::string(pref.key) == "wsUrl");
            pref.kind = SC_PREF_TEXT;
            pref.length = h.url.size();
            std::memcpy(data, &pref, sizeof(pref));
            std::memcpy(data + sizeof(pref), h.url.data(), h.url.size());
            break;
        }
        case SC_WS_OPEN:
            assert(!h.socket && std::string(reinterpret_cast<char*>(data), size) == h.url);
            h.socket = true;
            ++h.opens;
            break;
        case SC_WS_SNAPSHOT:
            assert(size == sizeof(sc_ws_snapshot) && h.socket);
            h.messages.copy(data);
            break;
        case SC_WS_CLOSE:
            h.socket = false;
            ++h.closes;
            break;
        case SC_SCHEDULE:
            h.delay = n;
            break;
        case SC_TORQUE:
            if (!h.servoAvailable && n)
                return SC_UNAVAILABLE;
            h.torque = n;
            n ? ++h.torqueOn : ++h.torqueOff;
            break;
        case SC_POSE: {
            assert(h.torque && size == sizeof(sc_pose));
            sc_pose p{};
            std::memcpy(&p, data, size);
            assert(p.seconds == .1f && p.roll == 0);
            h.yaw = p.yaw;
            h.pitch = p.pitch;
            ++h.poses;
            break;
        }
        case SC_EMOTION:
            h.emotion = n;
            break;
        case SC_VOICE_TIMING: {
            sc_voice_timing ts{};
            assert(size == sizeof(ts));
            std::memcpy(data, &ts, size);
            break;
        }
        case SC_AUDIO_STATS: {
            sc_audio_stats stats{};
            stats.submitted_frames = h.submitted;
            stats.output_frames = h.played;
            stats.output_sample_rate = 44100;
            assert(size == sizeof(stats));
            std::memcpy(data, &stats, size);
            break;
        }
        case SC_AUDIO_ACQUIRE:
            h.submitted = h.played = 0;
            assert(!h.audio);
            h.audio = true;
            ++h.acquires;
            break;
        case SC_AUDIO_WRITE:
            assert(h.audio && size > 4);
            h.submitted += (size - 4) / 2;
            ++h.writes;
            break;
        case SC_AUDIO_ABORT:
            assert(h.audio);
            ++h.aborts;
            break;
        case SC_AUDIO_DRAIN:
            assert(h.audio);
            break;
        case SC_AUDIO_RELEASE:
            assert(h.audio);
            h.audio = false;
            break;
        default:
            std::fprintf(stderr, "unexpected call %u\n", op);
            return SC_INVALID;
        }
        return SC_OK;
    }
    void report() {
        std::printf("{\"opens\":%u,\"closes\":%u,\"torqueOn\":%u,\"torqueOff\":%u,\"poses\":%u,"
                    "\"yaw\":%.8g,\"pitch\":%.8g,\"emotion\":%u,\"acquires\":%u,\"writes\":%u,"
                    "\"aborts\":%u,\"audio\":%d,\"torque\":%d,\"delay\":%u,\"leadFrames\":%u}\n",
                    opens, closes, torqueOn, torqueOff, poses, yaw, pitch, emotion, acquires, writes, aborts,
                    audio, torque, delay, audio ? submitted - played : 0);
        std::fflush(stdout);
    }
};
int main(int argc, char** argv) {
    assert(argc == 3);
    Host host;
    host.url = argv[2];
    std::ifstream stream(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(stream), {}};
    stackchan::mod_loader::Module mod;
    assert(bytes.size() > 20 && mod.open(bytes.data() + 20, bytes.size() - 20, Host::dispatch, &host));
    auto event = [&](unsigned kind) {
        if (!mod.event(kind)) {
            std::fprintf(stderr, "event %u: %s\n", kind, mod.error());
            std::exit(1);
        }
    };
    event(SC_CONTEXT_CREATED);
    host.report();
    for (std::string cmd; std::getline(std::cin, cmd); host.report()) {
        if (cmd == "open")
            host.messages.connected();
        else if (cmd == "lost")
            host.messages.disconnected();
        else if (cmd == "no-servo")
            host.servoAvailable = false;
        else if (cmd == "stop")
            event(SC_CLOSE);
        else if (cmd.rfind("advance ", 0) == 0) {
            auto count = std::stoi(cmd.substr(8));
            while (count-- > 0) {
                host.played = std::min(host.submitted, host.played + 882);
                event(SC_TIMER);
            }
        } else if (cmd.rfind("text ", 0) == 0 || cmd.rfind("binary ", 0) == 0) {
            auto start = cmd.find(' ') + 1;
            const auto s = cmd.substr(start);
            const bool text = cmd[0] == 't';
            auto first = s.size() / 2, chunk = first / 2;
            host.messages.fragment(text ? 1 : 2, false, 0, first, s.data(), chunk);
            host.messages.fragment(text ? 1 : 2, false, chunk, first, s.data() + chunk, first - chunk);
            host.messages.fragment(9, true, 0, 0, nullptr, 0);
            host.messages.fragment(0, true, 0, s.size() - first, s.data() + first, s.size() - first);
        } else if (cmd == "end")
            break;
        else
            return 1;
    }
}
