#include "../../../host/runtime/responses_text_host.hpp"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include "../../../host/runtime/mod_server_json.hpp"
#include "../../../host/runtime/stackchan_koe.hpp"
#include "../../../host/runtime/stackchan_mod_server.hpp"
#include "stackchan/balloon_abi.h"
#include "stackchan/drawer_abi.h"
#include "stackchan/effect_abi.h"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_abi.h"
#include "stackchan/server_abi.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <esp_http_server.h>
#include <fstream>
#include <functional>
#include <future>
#include <thread>
using namespace std::chrono_literals;
struct Host {
    ModServer server;
    KoeSynth synth;
    bool speakerOwned{};
    unsigned audibleBlocks{};
    std::string spoken;
    unsigned emotion{};
    std::string provider;
    std::function<void()> onProvider;
    bool failProvider{}, failSpeech{};
    std::vector<std::string> turns;
    static int32_t call(void* self, uint32_t op, uint8_t* data, uint32_t n) {
        auto& h = *static_cast<Host*>(self);
        if (op == SC_TEXT_RECEIVE)
            return stackchan::responses::receive(data, n, [&](uint8_t* buffer, uint32_t cap) {
                return call(self, SC_HTTP_READ, buffer, cap);
            });
        if (op >= SC_TEXT_PREPARE && op <= SC_TEXT_FINISH)
            return stackchan::responses::transform(op, data, n);
        if (op == SC_SERVER_JSON_SELECT)
            return modServerJson(data, n);
        if ((op >= SC_SERVER_OPEN && op <= SC_SERVER_ADDRESS) || op == SC_SERVER_ROUTE_RESERVE)
            return h.server.call(op, data, n);
        if (op == SC_PREF_GET) {
            auto* p = reinterpret_cast<sc_preference*>(data);
            std::string token = "wasm3-test";
            assert(n >= sizeof(*p) + token.size());
            p->kind = SC_PREF_TEXT;
            p->length = token.size();
            std::memcpy(data + sizeof(*p), token.data(), token.size());
            return SC_OK;
        }
        if (op == SC_INPUT_CAPS) {
            std::memset(data, 0, n);
            return SC_OK;
        }
        if (op == SC_EFFECT_IN_RECT || op == SC_EFFECT || op == SC_BALLOON_SHOW || op == SC_BALLOON_HIDE)
            return SC_OK;
        if (op == SC_HTTP_OPEN) {
            auto* r = reinterpret_cast<sc_http_open*>(data);
            auto* q = reinterpret_cast<const char*>(data + sizeof(*r));
            assert(std::string(q, r->url_size) == "https://api.openai.com/v1/responses");
            h.turns.emplace_back(q + r->url_size + r->content_type_size + r->authorization_size,
                                 r->body_size);
            if (h.onProvider)
                h.onProvider();
            if (h.failProvider)
                return SC_IO;
            r->status = 200;
            h.provider =
                R"(data: {"type":"response.completed","response":{"id":"reply1","status":"completed","output":[{"id":"m1","type":"message","role":"assistant","content":[{"type":"output_text","text":"こんにちは"}]}]}})"
                "\r\n\r\n";
            return SC_OK;
        }
        if (op == SC_HTTP_READ) {
            auto* r = reinterpret_cast<sc_http_read*>(data);
            r->count = std::min<size_t>(h.provider.size(), std::min<size_t>(7, n - sizeof(*r)));
            std::memcpy(data + sizeof(*r), h.provider.data(), r->count);
            h.provider.erase(0, r->count);
            return SC_OK;
        }
        if (op == SC_HTTP_CLOSE)
            return SC_OK;
        if (op == SC_KOE_TEXT) {
            h.spoken.assign(reinterpret_cast<char*>(data + sizeof(sc_koe_options)),
                            n - sizeof(sc_koe_options));
            return h.synth.start(data, n, true);
        }
        if (op == SC_KOE_READ24)
            return h.synth.read24(data, n);
        if (op == SC_KOE_CLOSE) {
            h.synth.close();
            return SC_OK;
        }
        if (op == SC_AUDIO_ACQUIRE) {
            if (h.speakerOwned)
                return SC_BUSY;
            h.speakerOwned = true;
            return SC_OK;
        }
        if (op == SC_AUDIO_RELEASE) {
            assert(h.speakerOwned);
            h.speakerOwned = false;
            return SC_OK;
        }
        if (op == SC_AUDIO_WRITE) {
            assert(h.speakerOwned && n > 4 && n <= 1540);
            uint32_t rate;
            std::memcpy(&rate, data, sizeof(rate));
            assert(rate == 24000);
            if (h.failSpeech && h.spoken == "こんにちは")
                return SC_IO;
            if (std::any_of(data + 4, data + n, [](uint8_t byte) { return byte != 0; }))
                ++h.audibleBlocks;
            return SC_OK;
        }
        if (op == SC_EMOTION) {
            std::memcpy(&h.emotion, data, n);
            return SC_OK;
        }
        if (op == SC_DRAWER_ITEM_ADD || op == SC_DRAWER_REMOVE || op == SC_SCHEDULE)
            return SC_OK;
        return SC_UNAVAILABLE;
    }
};
int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--transform") {
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::vector<uint8_t> data(sizeof(sc_text_parts) + SC_TEXT_PACKET_BYTES);
        auto count = std::fread(data.data(), 1, data.size(), stdin);
        if (std::stoul(argv[2]) == SC_TEXT_RECEIVE) {
            size_t at = 0;
            uint8_t result[SC_TEXT_EVENT_BYTES];
            int32_t n =
                stackchan::responses::receive(result, sizeof(result), [&](uint8_t* buffer, uint32_t cap) {
                    auto* header = reinterpret_cast<sc_http_read*>(buffer);
                    header->count = std::min({size_t(11), count - at, cap - sizeof(*header)});
                    std::memcpy(buffer + sizeof(*header), data.data() + at, header->count);
                    at += header->count;
                    return SC_OK;
                });
            std::fwrite(&n, 1, sizeof(n), stdout);
            if (n > 0)
                std::fwrite(result, 1, n, stdout);
            return 0;
        }
        if (stackchan::responses::transform(std::stoul(argv[2]), data.data(), count) != SC_OK)
            return 1;
        sc_text_parts h;
        std::memcpy(&h, data.data(), sizeof(h));
        std::fwrite(data.data(), 1, sizeof(h) + h.sizes[0] + h.sizes[1], stdout);
        return 0;
    }
    assert(argc == 3);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> contents{std::istreambuf_iterator<char>(file), {}};
    Host host;
    stackchan::mod_loader::Module guest;
    assert(contents.size() > 20 && guest.open(contents.data() + 20, contents.size() - 20, Host::call, &host));
    auto event = [&](uint32_t kind) {
        if (!guest.event(kind)) {
            std::fprintf(stderr, "%s\n", guest.error());
            std::abort();
        }
    };
    event(SC_CONTEXT_CREATED);
    assert(listeners.size() == 1);
    auto rpc = [&](const char* body, unsigned expected = 200, const char* token = "Bearer wasm3-test",
                   const char* path = nullptr) {
        auto method = body ? HTTP_POST : HTTP_GET;
        auto route = listeners[0]->routes.at(unsigned(method));
        auto future = std::async(std::launch::async, [=] {
            httpd_req_t request;
            request.uri = path ? path : (body ? "/mcp" : "/health");
            request.method = method;
            request.user_ctx = route.user_ctx;
            request.auth = token;
            request.body = body ? body : "";
            request.content_len = request.body.size();
            route.handler(&request);
            request.awaitResponse();
            return request;
        });
        auto until = std::chrono::steady_clock::now() + 3s;
        while (future.wait_for(1ms) != std::future_status::ready) {
            assert(std::chrono::steady_clock::now() < until);
            event(SC_TIMER);
        }
        auto response = future.get();
        assert(response.status == expected);
        return response.response;
    };
    assert(rpc(nullptr) == R"({"status":"ok"})");
    rpc("{}", 401, "");
    assert(rpc(R"({"jsonrpc":"2.0","id":1,"method":"initialize"})").find("2024-11-05") != std::string::npos);
    assert(rpc(R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})").find("set_emotion") != std::string::npos);
    assert(
        rpc(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"set_emotion","arguments":{"emotion":"HAPPY"}}})")
            .find("HAPPY") != std::string::npos);
    assert(host.emotion == 3);
    const char* speak = R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"say_message","arguments":{"message":"こんにちは"}}})";
    assert(rpc(speak).find("こんにちは") != std::string::npos);
    assert(host.spoken == "こんにちは" && host.audibleBlocks && !host.speakerOwned);
    host.speakerOwned = true;
    assert(rpc(speak).find("Error speaking message") != std::string::npos);
    assert(host.speakerOwned);
    host.speakerOwned = false;
    struct Phrase { sc_koe_options options; char text[sizeof("こんにちは")]; };
    Phrase owned{{100, 0, 0}, "こんにちは"};
    assert(host.synth.start(reinterpret_cast<uint8_t*>(&owned), sizeof(owned.options) + sizeof(owned.text) - 1, true) == SC_OK);
    assert(rpc(speak).find("Error speaking message") != std::string::npos);
    assert(!host.speakerOwned);
    int16_t sample;
    assert(host.synth.read24(reinterpret_cast<uint8_t*>(&sample), sizeof(sample)) == 1);
    host.synth.close();
    assert(rpc(speak).find("こんにちは") != std::string::npos);
    event(SC_CLOSE);
    assert(listeners.empty());
    guest.close();
    std::ifstream aiFile(argv[2], std::ios::binary);
    std::vector<uint8_t> ai{std::istreambuf_iterator<char>(aiFile), {}};
    assert(ai.size() > 20 && guest.open(ai.data() + 20, ai.size() - 20, Host::call, &host));
    event(SC_CONTEXT_CREATED);
    assert(rpc(nullptr, 200, "", "/") == "Hello! Stach-chan web server.");
    host.audibleBlocks = 0;
    assert(rpc("say=今日は晴れです。テストします。", 200, "", "/speech") == "OK");
    assert(host.spoken == "今日は晴れです。テストします。" && host.audibleBlocks && !host.speakerOwned);
    assert(rpc("expression=1", 200, "", "/face") == "OK" && host.emotion == 3);
    assert(rpc("text=hello", 200, "", "/chat") == "こんにちは");
    assert(rpc("text=again", 200, "", "/chat") == "こんにちは" && host.turns.size() == 2);
    assert(host.turns[1].find("previous_response_id") == std::string::npos);
    assert(host.turns[1].find("\"store\":false") != std::string::npos &&
           host.turns[1].find("\"stream\":true") != std::string::npos);
    assert(host.turns[1].find("\"id\":\"m1\"") != std::string::npos);
    for (unsigned failure : {0u, 1u, 2u}) {
        host.failProvider = failure == 1;
        host.failSpeech = failure == 2;
        const auto before = host.turns.size();
        std::promise<void> entered, duplicateFinished;
        auto enteredFuture = entered.get_future(), duplicateFuture = duplicateFinished.get_future();
        host.onProvider = [&] {
            entered.set_value();
            assert(duplicateFuture.wait_for(2s) == std::future_status::ready);
        };
        auto second = std::async(std::launch::async, [&] {
            assert(enteredFuture.wait_for(2s) == std::future_status::ready);
            auto route = listeners[0]->routes.at(HTTP_POST);
            httpd_req_t duplicate;
            duplicate.uri = "/chat?client=second";
            duplicate.method = HTTP_POST;
            duplicate.user_ctx = route.user_ctx;
            duplicate.body = "text=ignored";
            duplicate.content_len = duplicate.body.size();
            route.handler(&duplicate);
            assert(!duplicate.completion && duplicate.status == 200 && duplicate.response == "お話中です");
            duplicateFinished.set_value();
        });
        assert(rpc("text=first", 200, "", "/chat") == (failure ? "問題が発生しました" : "こんにちは"));
        second.get();
        assert(host.turns.size() == before + 1 && !host.speakerOwned);
        host.onProvider = {};
        host.failProvider = host.failSpeech = false;
        assert(rpc("text=after", 200, "", "/chat") == "こんにちは");
    }
    event(SC_CLOSE);
    assert(listeners.empty());
}
