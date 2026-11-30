#include "../../../host/runtime/websocket_fifo.hpp"
#include "../../main/mod_server_json.hpp"
#include "../../sdk/include/stackchan/mod_abi.h"
#include "../../sdk/include/stackchan/opus_abi.h"
#include "../../sdk/include/stackchan/websocket_abi.h"
#include "stackchan/mod_loader.hpp"
#include <cassert>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
using namespace std::string_literals;
struct Trial {
    struct In {
        unsigned kind;
        std::string data;
    };
    std::deque<In> frames;
    std::vector<std::string> text;
    bool audio{}, input{}, codec{}, ws{};
    unsigned capture{}, played{}, drains{}, sent{};
    int fail{};
    static int32_t dispatch(void* p, uint32_t op, uint8_t* data, uint32_t size) {
        return static_cast<Trial*>(p)->call(op, data, size);
    }
    int32_t call(uint32_t op, uint8_t* data, uint32_t size) {
        auto word = [&](uint32_t n) {
            assert(size >= 4);
            std::memcpy(data, &n, 4);
        };
        switch (op) {
        case SC_SERVER_JSON_SELECT:
            return modServerJson(data, size);
        case SC_NETWORK:
            word(1);
            break;
        case SC_VOICE_TIMING: {
            sc_voice_timing time{};
            time.now_us = 110000;
            std::memcpy(data, &time, sizeof(time));
            break;
        }
        case SC_AUDIO_ACQUIRE:
            assert(!audio);
            audio = true;
            break;
        case SC_AUDIO_RELEASE:
            assert(audio);
            audio = false;
            break;
        case SC_AUDIO_INPUT: {
            uint32_t x;
            std::memcpy(&x, data, 4);
            input = x;
            break;
        }
        case SC_AUDIO_READ:
            assert(audio && input && size == 1924);
            std::memset(data + 4, 1, 1920);
            ++capture;
            break;
        case SC_AUDIO_WRITE:
            assert(audio && !input && size == 2884);
            ++played;
            break;
        case SC_AUDIO_DRAIN:
            ++drains;
            break;
        case SC_WS_WORKER_OPEN: {
            sc_ws_worker_open h;
            std::memcpy(&h, data, sizeof(h));
            assert((h.url_size & SC_WS_CODEC_MASK) == SC_WS_XIAOZHI_V1);
            unsigned len = h.url_size & ~SC_WS_CODEC_MASK;
            std::string_view url(reinterpret_cast<char*>(data + sizeof(h)), len);
            std::string_view headers(reinterpret_cast<char*>(data + sizeof(h) + len), h.headers_size);
            assert(stackchan::websocket::validXiaozhiHeaders(url, headers));
            assert(headers.find("Bearer fixture") != headers.npos);
            if (fail == 1)
                return SC_IO;
            assert(!ws);
            ws = true;
            break;
        }
        case SC_WS_WORKER_NEXT: {
            assert(ws);
            sc_ws_worker_event e{};
            if (!frames.empty()) {
                auto f = frames.front();
                frames.pop_front();
                e = {f.kind, uint32_t(f.data.size())};
                assert(sizeof(e) + e.length <= size);
                std::memcpy(data + sizeof(e), f.data.data(), e.length);
            }
            std::memcpy(data, &e, sizeof(e));
            break;
        }
        case SC_WS_SEND_TEXT:
            text.emplace_back(reinterpret_cast<char*>(data), size);
            break;
        case SC_WS_SEND_BINARY:
            assert(codec && input && size == 2 && data[0] == 9);
            ++sent;
            break;
        case SC_WS_CLOSE:
            assert(ws);
            ws = false;
            break;
        case SC_OPUS_OPEN: {
            sc_opus_format f;
            std::memcpy(&f, data, sizeof(f));
            assert(!codec && f.sample_rate == 24000 && f.frame_ms == 60);
            if (fail == 2)
                return SC_IO;
            codec = true;
            break;
        }
        case SC_OPUS_ENCODE:
            assert(codec && size == sizeof(sc_opus_encode));
            data[offsetof(sc_opus_encode, packet)] = 9;
            return 2;
        case SC_OPUS_DECODE:
            assert(codec && !input && size == sizeof(sc_opus_decode));
            if (fail == 3)
                return SC_IO;
            std::memset(data + offsetof(sc_opus_decode, pcm), 4, 2880);
            return 1440;
        case SC_OPUS_CLOSE:
            assert(codec);
            codec = false;
            break;
        default:
            break;
        }
        return SC_OK;
    }
};
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string headers =
        "Protocol-Version: 1\r\nDevice-Id: d\r\nClient-Id: c\r\nAuthorization: Bearer fixture\r\n";
    auto valid = [&](std::string_view u) { return stackchan::websocket::validXiaozhiHeaders(u, headers); };
    assert(valid("ws://192.168.1.4:80/x") && valid("ws://localhost:333/a") &&
           valid("wss://remote.test/path"));
    assert(valid("ws://LOCALHOST/x"));
    assert(!valid("ws://010.0.0.1/x") && !valid("ws://127.0.0.1/x?accessToken=x") &&
           !valid("ws://127.0.0.1/x?apiKey=x"));
    assert(!valid("ws://192.168.1.4.evil.com/x") && !valid("ws://external.test") &&
           !valid("ws://localhost@remote.test") && !valid("ws://localhost/x?Api_Key=s"));
    assert(!stackchan::websocket::validXiaozhiHeaders("ws://localhost", headers + "X-T: bad\r\n"));
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
    assert(bytes.size() > 20);
    for (int mode = 0; mode < 4; mode++) {
        Trial t;
        t.fail = mode;
        stackchan::mod_loader::Module m;
        assert(m.open(bytes.data() + 20, bytes.size() - 20, Trial::dispatch, &t));
        auto event = [&](unsigned id) {
            if (!m.event(id)) {
                std::cerr << m.error() << '\n';
                std::abort();
            }
        };
        event(3);
        event(65537);
        event(4);
        if (mode == 1) {
            assert(!t.audio && !t.ws);
            continue;
        }
        t.frames.push_back({SC_WS_CONNECTED, {}});
        event(4);
        assert(t.text.size() == 1 && t.text[0].find("\"sample_rate\":16000") != t.text[0].npos);
        t.frames.push_back({SC_WS_TEXT, R"({"type":"hello","transport":"websocket","session_id":"test"})"});
        event(4);
        if (mode == 2) {
            assert(!t.audio && !t.codec && !t.ws);
            continue;
        }
        assert(t.sent && t.input);
        t.frames.push_back({SC_WS_BINARY, "ignore"});
        t.frames.push_back({SC_WS_TEXT, R"({"type":"tts","state":"start","session_id":"bad"})"});
        event(4);
        assert(t.input && !t.played);
        t.frames.push_back({SC_WS_TEXT, R"({"type":"tts","state":"start","session_id":"test"})"});
        t.frames.push_back({SC_WS_BINARY, "opus"});
        event(4);
        if (mode == 3) {
            assert(!t.audio && !t.codec && !t.ws);
            continue;
        }
        assert(t.played == 1 && !t.input);
        t.frames.push_back(
            {SC_WS_TEXT, R"({"type":"mcp","payload":{"id":"12","jsonrpc":"2.0","method":"initialize"}})"});
        event(4);
        assert(t.text.back().find("2024-11-05") != t.text.back().npos);
        t.frames.push_back({SC_WS_TEXT, R"({"type":"tts","state":"stop"})"});
        event(4);
        assert(t.played == 2 && t.input && t.drains == 1);
        event(65538);
        event(2);
        assert(!t.audio && !t.codec && !t.ws);
    }
}
