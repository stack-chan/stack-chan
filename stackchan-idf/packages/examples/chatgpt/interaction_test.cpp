#include "../../../../host/runtime/responses_text_host.hpp"
#include "../../../../host/runtime/stackchan_koe.hpp"
#include "stackchan/input_abi.h"
#include "stackchan/koe_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_abi.h"
#include "stackchan/websocket_abi.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
using namespace stackchan;
namespace {
struct Peer {
    KoeSynth synth;
    unsigned audible{};
    uint64_t now{};
    std::string incoming, stream;
    std::vector<std::string> turns, output;
    uint32_t revision{}, timer{};
    int pressed = -1, listeners{}, looks{}, away{};
    uint32_t lastOperation{};
    bool socket{}, owned{}, fail{};
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t n) {
        auto& p = *static_cast<Peer*>(self);
        p.lastOperation = op;
        switch (op) {
        case SC_WS_OPEN_MESSAGES:
            assert(std::string(reinterpret_cast<char*>(data), n) == "ws://stackchan-base.local:8080");
            p.socket = true;
            break;
        case SC_WS_READ_MESSAGE: {
            assert(p.socket && n >= sizeof(sc_ws_message));
            auto* h = reinterpret_cast<sc_ws_message*>(data);
            bool changed = h->revision != p.revision;
            *h = {1, p.revision, 1, uint32_t(p.incoming.size())};
            if (changed && n > sizeof(*h)) {
                assert(p.incoming.size() <= n - sizeof(*h));
                std::memcpy(data + sizeof(*h), p.incoming.data(), p.incoming.size());
            }
            break;
        }
        case SC_WS_SEND_TEXT:
            p.output.emplace_back(reinterpret_cast<char*>(data), n);
            break;
        case SC_WS_CLOSE:
            p.socket = false;
            break;
        case SC_PREF_GET: {
            auto* h = reinterpret_cast<sc_preference*>(data);
            if (std::string_view(h->key) != "token")
                return SC_UNAVAILABLE;
            h->kind = SC_PREF_TEXT;
            h->length = 4;
            std::memcpy(data + sizeof(*h), "demo", 4);
            break;
        }
        case SC_INPUT_CAPS:
            *reinterpret_cast<sc_input_caps*>(data) = {SC_BUTTON, 7};
            break;
        case SC_INPUT_LISTEN:
            p.listeners += reinterpret_cast<sc_input_command*>(data)->enabled ? 1 : -1;
            break;
        case SC_INPUT_NEXT: {
            auto* e = reinterpret_cast<sc_input_event*>(data);
            *e = {};
            if (p.pressed >= 0) {
                e->kind = SC_BUTTON;
                e->code = p.pressed;
                e->pressed = 1;
                p.pressed = -1;
            }
            break;
        }
        case SC_VOICE_TIMING:
            reinterpret_cast<sc_voice_timing*>(data)->now_us = p.now;
            break;
        case SC_SCHEDULE:
            std::memcpy(&p.timer, data, sizeof(p.timer));
            break;
        case SC_MOTION_LOOK_AWAY:
            ++p.away;
            break;
        case SC_MOTION_LOOK_AT: {
            auto v = *reinterpret_cast<sc_point*>(data);
            assert(v.x >= .4f && v.x <= 1.f && v.y >= -.4f && v.y <= .4f && v.z >= -.02f && v.z <= .2f);
            ++p.looks;
            break;
        }
        case SC_TEXT_PREPARE:
        case SC_TEXT_FINISH:
            return responses::transform(op, data, n);
        case SC_HTTP_OPEN: {
            auto* h = reinterpret_cast<sc_http_open*>(data);
            auto* body = reinterpret_cast<char*>(data + sizeof(*h) + h->url_size + h->content_type_size +
                                                 h->authorization_size);
            p.turns.emplace_back(body, h->body_size);
            h->status = p.fail ? 503 : 200;
            p.stream =
                R"(data: {"type":"response.completed","response":{"id":"r1","status":"completed","output":[{"id":"m1","type":"message","role":"assistant","content":[{"type":"output_text","text":"こんにちは。元気！？はい"}]}]}})"
                "\n\n";
            break;
        }
        case SC_TEXT_RECEIVE:
            return responses::receive(data, n, [&](uint8_t* buffer, uint32_t cap) {
                auto* h = reinterpret_cast<sc_http_read*>(buffer);
                h->count = std::min({p.stream.size(), size_t(7), cap - sizeof(*h)});
                std::memcpy(buffer + sizeof(*h), p.stream.data(), h->count);
                p.stream.erase(0, h->count);
                return SC_OK;
            });
        case SC_HTTP_CLOSE:
            break;
        case SC_AUDIO_ACQUIRE:
            assert(!p.owned);
            p.owned = true;
            break;
        case SC_AUDIO_RELEASE:
            assert(p.owned);
            p.owned = false;
            break;
        case SC_KOE_TEXT:
            assert(p.owned);
            p.output.emplace_back(reinterpret_cast<char*>(data + sizeof(sc_koe_options)),
                                  n - sizeof(sc_koe_options));
            return p.synth.start(data, n, true);
        case SC_AUDIO_WRITE:
            assert(p.owned && n > 4);
            if (std::any_of(data + 4, data + n, [](uint8_t v) { return v != 0; }))
                ++p.audible;
            break;
        case SC_KOE_READ24:
            return p.synth.read24(data, n);
        case SC_KOE_CLOSE:
            p.synth.close();
            break;
        default:
            return SC_UNAVAILABLE;
        }
        return SC_OK;
    }
};
} // namespace
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
    Peer p;
    mod_loader::Module guest;
    assert(bytes.size() > 20 && guest.open(bytes.data() + 20, bytes.size() - 20, Peer::call, &p));
    assert(guest.event(SC_CONTEXT_CREATED) && p.socket && p.listeners == 3);
    auto deliver = [&](std::string packet) {
        ++p.revision;
        p.incoming = std::move(packet);
        if (!guest.event(SC_TIMER)) {
            std::cerr << guest.error() << " after operation " << p.lastOperation << " and " << p.output.size()
                      << " outputs\n";
            std::abort();
        }
    };
    deliver(R"({"role":"User","message":"ignore"})");
    assert(p.turns.empty());
    deliver(R"({"role":"other","r\u006fle":"\u0075ser","message":"さかな"})");
    assert(p.turns.size() == 1 && p.turns[0].find("さかな") != std::string::npos);
    std::vector<std::string> expected;
    for (const std::string sentence : {"こんにちは", "元気", "はい"}) {
        expected.push_back("{\"role\":\"assistant\",\"message\":\"" + sentence + "\"}");
        expected.push_back(sentence);
    }
    auto finishAnswer = [&] {
        for (int i = 0; i < 4; ++i)
            assert(guest.event(SC_TIMER));
    };
    finishAnswer();
    assert(p.output == expected && !p.owned && p.audible);
    assert(guest.event(SC_TIMER) && p.turns.size() == 1);
    p.now = 5000000;
    assert(guest.event(SC_TIMER) && p.away == 1);
    auto press = [&](int code) {
        p.pressed = code;
        assert(guest.event(SC_INPUT_CHANGED));
    };
    press(SC_BUTTON_A);
    p.now += 5000000;
    assert(guest.event(SC_TIMER) && p.looks == 1);
    p.fail = true;
    press(SC_BUTTON_B);
    assert(p.turns.size() == 2 && p.turns.back().find("おはようございます") != std::string::npos &&
           p.output == expected);
    p.fail = false;
    press(SC_BUTTON_B);
    finishAnswer();
    assert(p.output.size() == 2 * expected.size());
    press(SC_BUTTON_C);
    assert(p.output[p.output.size() - 2] == "こんにちは。ぼくｽﾀｯｸﾁｬﾝ！" && p.output.back() == "よろしくね。");
    deliver(R"({"role":"user","message":"一度閉じます"})");
    const auto beforeClose = p.output.size();
    assert(guest.event(SC_TIMER) && p.output.size() == beforeClose + 2);
    assert(guest.event(SC_CLOSE) && !p.socket && !p.timer && !p.listeners && !p.owned);
}
