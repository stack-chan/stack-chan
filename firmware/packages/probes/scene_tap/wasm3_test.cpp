#include "stackchan/balloon_abi.h"
#include "stackchan/mod_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {
struct Host {
    uint64_t now = 1'700'000'000'000;
    uint32_t delay{}, color{}, mood{};
    float left = 1, gaze{};
    std::string label, hand, prop, effect;
    std::set<uint32_t> colors;
    bool hasLed = true, sawWink{}, sawLeft{}, sawRight{}, failTimer{};

    template <class T> static T parse(const uint8_t* bytes, size_t size) {
        T result{};
        assert(sizeof(T) == size);
        std::memcpy(&result, bytes, size);
        return result;
    }

    static int32_t call(void* user, uint32_t op, uint8_t* bytes, uint32_t size) {
        auto& h = *static_cast<Host*>(user);
        auto text = [&] { return std::string(reinterpret_cast<const char*>(bytes), size); };
        switch (op) {
        case SC_EPOCH_MILLISECONDS:
            assert(size == sizeof(h.now));
            std::memcpy(bytes, &h.now, size);
            break;
        case SC_SCHEDULE: {
            const auto ms = parse<uint32_t>(bytes, size);
            if (h.failTimer && ms)
                return SC_IO;
            h.delay = ms;
            break;
        }
        case SC_BALLOON_SHOW: {
            assert(size > sizeof(sc_balloon_header));
            sc_balloon_header header{};
            std::memcpy(&header, bytes, sizeof(header));
            assert(header.rows == 0);
            h.label.assign(reinterpret_cast<char*>(bytes + sizeof(header)), size - sizeof(header));
            break;
        }
        case SC_BALLOON_HIDE:
            h.label.clear();
            break;
        case SC_HAND:
            h.hand = text();
            break;
        case SC_EFFECT:
            h.effect = text();
            break;
        case SC_PROP:
            h.prop = text();
            break;
        case SC_EMOTION:
            h.mood = parse<uint32_t>(bytes, size);
            break;
        case SC_FACE_GAZE:
            h.gaze = parse<sc_gaze>(bytes, size).x;
            h.sawLeft |= h.gaze < -.4f;
            h.sawRight |= h.gaze > .4f;
            break;
        case SC_EYE:
            h.left = parse<sc_eye>(bytes, size).open;
            h.sawWink |= h.left < .2f;
            break;
        case SC_LIGHT_PRESENT: {
            const uint32_t present = h.hasLed;
            assert(size == sizeof(present));
            std::memcpy(bytes, &present, size);
            break;
        }
        case SC_LIGHT_ON: {
            assert(h.hasLed);
            const auto v = parse<sc_light>(bytes, size);
            assert(v.duration_ms > 0);
            h.color = (uint32_t(v.r) << 16) | (uint32_t(v.g) << 8) | v.b;
            h.colors.insert(h.color);
            break;
        }
        case SC_LIGHT_OFF:
            assert(h.hasLed);
            h.color = 0;
            h.colors.insert(0);
            break;
        default:
            std::fprintf(stderr, "Unexpected host operation %u\n", unsigned(op));
            std::abort();
        }
        return SC_OK;
    }

    void rest() const {
        assert(!delay && !color && !mood && left == 1 && gaze == 0 && label.empty() && hand.empty() &&
               prop.empty() && effect.empty());
    }
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream stream(argv[1], std::ios::binary);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(stream), {}};
    assert(bytes.size() > stackchan::package::headerBytes && std::memcmp(bytes.data(), "SCM1", 4) == 0);

    for (const bool led : {true, false}) {
        Host host;
        host.hasLed = led;
        stackchan::mod_loader::Module mod;
        auto event = [&](unsigned id) {
            if (!mod.event(id)) {
                std::fprintf(stderr, "%s\n", mod.error());
                std::abort();
            }
        };
        auto tap = [&](const char* label) {
            event(SC_TOUCH_ENDED);
            assert(host.delay && host.label == label);
            host.colors.clear();
            if (host.color)
                host.colors.insert(host.color);
        };
        auto advance = [&](unsigned elapsed) {
            const auto until = host.now + elapsed;
            for (unsigned frames = 0; host.delay && host.now + host.delay <= until; ++frames) {
                assert(frames < 150);
                host.now += host.delay;
                host.delay = 0;
                event(SC_TIMER);
            }
        };
        if (!mod.open(bytes.data() + stackchan::package::headerBytes,
                      bytes.size() - stackchan::package::headerBytes, Host::call, &host)) {
            std::fprintf(stderr, "%s\n", mod.error());
            return 1;
        }
        event(SC_LAUNCH);
        event(SC_CONTEXT_CREATED);
        assert(host.label == "Tap the face to play");
        tap("1/4  Wink");
        advance(1000);
        assert(host.sawLeft && host.sawRight && host.sawWink && host.effect == "heart");
        advance(3000);
        host.rest();
        tap("2/4  Clap");
        assert(host.hand == "clap" && (host.color != 0) == led);
        advance(700);
        assert(host.effect == "heart");
        assert(!led || (host.colors.size() == 2 && host.colors.count(0)));
        tap("3/4  Idea"); // Interrupt clap and verify its resources are cleaned before applying the next cue.
        assert(host.hand == "thinking" && host.prop == "read-book" && !host.color && host.effect.empty());
        advance(1800);
        assert(host.prop.empty() && host.effect == "idea" && host.mood != 0);
        tap("4/4  Guitar");
        assert(host.hand.empty() && host.prop == "play-guitar" && host.effect.empty());
        advance(1000);
        assert(host.effect == "surprised" && (!led || host.colors.size() > 5));
        advance(3000);
        host.rest();
        tap("1/4  Wink"); // Wrap after the fourth cue.
        host.now -= 1000;
        event(SC_TIMER);
        host.rest();
        host.failTimer = true;
        assert(!mod.event(SC_TOUCH_ENDED)); // Schedule failure must clean up and not skip a scene.
        host.rest();
        host.failTimer = false;
        tap("2/4  Clap");
        event(SC_CLOSE);
        host.rest();
        event(SC_TIMER);
        host.rest();
    }
    std::puts("PASS: 4 scenes, wrap, normal finish, rapid replacement, close, unavailable LED, clock and "
              "timer cleanup");
}
