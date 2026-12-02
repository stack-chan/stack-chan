#include "../../../host/runtime/responses_text_host.hpp"
#include "../../main/http_deadline.hpp"
#include "stackchan/mod_loader.hpp"
#include "stackchan/preference_abi.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace stackchan;
struct Trial {
    std::string text, stream, answer, request;
    size_t at{};
    uint32_t httpStatus{}, stride{};
    int32_t outcome{};
    static int32_t call(void* obj, uint32_t op, uint8_t* data, uint32_t n) {
        auto& t = *static_cast<Trial*>(obj);
        if (op == SC_TEXT_PREPARE || op == SC_TEXT_FINISH)
            return responses::transform(op, data, n);
        if (op == SC_TEXT_RECEIVE)
            return responses::receive(data, n, [&](uint8_t* buf, uint32_t cap) {
                auto left = t.stream.size() - t.at;
                auto count = uint32_t(std::min({left, size_t(t.stride), cap - sizeof(sc_http_read)}));
                std::memcpy(buf, &count, 4);
                std::memcpy(buf + 4, t.stream.data() + t.at, count);
                t.at += count;
                return SC_OK;
            });
        if (op == 5000) {
            assert(t.text.size() <= n);
            std::memcpy(data, t.text.data(), t.text.size());
            return t.text.size();
        }
        if (op == 5001) {
            t.answer.assign(reinterpret_cast<char*>(data), n);
            return SC_OK;
        }
        if (op == 5002) {
            assert(n == 4);
            std::memcpy(&t.outcome, data, 4);
            return SC_OK;
        }
        if (op == SC_PREF_GET) {
            auto* h = reinterpret_cast<sc_preference*>(data);
            auto v = std::string(h->key) == "token" ? "fixture" : "oracle-model";
            h->kind = SC_PREF_TEXT;
            h->length = std::strlen(v);
            std::memcpy(data + sizeof(*h), v, h->length);
            return SC_OK;
        }
        if (op == SC_HTTP_OPEN) {
            sc_http_open h;
            std::memcpy(&h, data, sizeof(h));
            assert(h.method == (1u | SC_HTTP_DEADLINE_45S));
            auto* p = reinterpret_cast<const char*>(data + sizeof(h));
            assert(std::string_view(p, h.url_size) == "https://api.openai.com/v1/responses");
            assert(std::string_view(p + h.url_size + h.content_type_size, h.authorization_size) ==
                   "Bearer fixture");
            t.request.assign(p + h.url_size + h.content_type_size + h.authorization_size, h.body_size);
            h.status = t.httpStatus;
            std::memcpy(data, &h, sizeof(h));
            return SC_OK;
        }
        if (op == SC_HTTP_CLOSE)
            return SC_OK;
        return SC_UNAVAILABLE;
    }
};
int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const int64_t end = 45000000;
    assert(http::remainingMs(end, 0) == 45000);
    assert(http::remainingMs(end, 44999001) == 1);
    assert(http::remainingMs(end, end) == 0 && http::remainingMs(end, end + 1) == 0);
    unsigned reads = 0;
    uint8_t terminal[SC_TEXT_EVENT_BYTES];
    auto timed = responses::receive(terminal, sizeof(terminal), [&](uint8_t* buffer, uint32_t) {
        int64_t now = int64_t(++reads) * 9000000;
        if (!http::remainingMs(end, now))
            return SC_IO;
        constexpr char heartbeat[] = ": ping\n\n";
        sc_http_read h{sizeof(heartbeat) - 1};
        std::memcpy(buffer, &h, sizeof(h));
        std::memcpy(buffer + sizeof(h), heartbeat, h.count);
        return SC_OK;
    });
    assert(timed == SC_IO && reads == 5);
    sc_chat_reply chat{};
    auto collect = [&](std::string_view wire, size_t stride) {
        return responses::receiveChat(
            reinterpret_cast<uint8_t*>(&chat), sizeof(chat), [&](uint8_t* buffer, uint32_t cap) {
                sc_http_read h{uint32_t(std::min({stride, size_t(cap - sizeof(sc_http_read)), wire.size()}))};
                memcpy(buffer, &h, sizeof(h));
                memcpy(buffer + sizeof(h), wire.data(), h.count);
                wire.remove_prefix(h.count);
                return SC_OK;
            });
    };
    const std::string delta =
        "data: {\"id\":\"r\",\"choices\":[{\"delta\":{\"content\":\"one 🎵\"}}]}\r\n\r\n";
    const std::string stop = "data: {\"choices\":[{\"delta\":{},\n"
                             "data: \"finish_reason\":\"stop\"}]}\n\n";
    const std::string done = "data: [DONE]\n\n";
    std::string wire = ":keepalive\r\n\r\n";
    wire.append(delta).append(stop).append(done);
    for (unsigned stride : {1, 13, 1024}) {
        assert(collect(wire, stride) == SC_OK);
        assert(std::string_view(chat.text, chat.text_bytes) == "one 🎵");
        assert(std::string_view(chat.id, chat.id_bytes) == "r");
    }
    assert(collect(delta + done, 1024) == SC_IO);
    assert(collect(delta + stop, 1024) == SC_IO);
    assert(collect("data: {\"error\":{}}\n\n", 1) == SC_IO);
    assert(argc == 2);
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> contents{std::istreambuf_iterator<char>(f), {}};
    Trial t;
    mod_loader::Module guest;
    assert(contents.size() > 20 && guest.open(contents.data() + 20, contents.size() - 20, Trial::call, &t));
    assert(guest.event(SC_CONTEXT_CREATED));
    uint32_t header[4];
    while (std::cin.read(reinterpret_cast<char*>(header), sizeof(header))) {
        t = {};
        t.text.resize(header[0]);
        t.stream.resize(header[1]);
        t.httpStatus = header[2];
        t.stride = header[3];
        assert(t.stride);
        std::cin.read(t.text.data(), t.text.size());
        std::cin.read(t.stream.data(), t.stream.size());
        assert(std::cin);
        if (!guest.event(SC_TOUCH_ENDED)) {
            std::cerr << guest.error() << "\n";
            return 1;
        }
        int32_t out[]{t.outcome, int32_t(t.answer.size()), int32_t(t.request.size())};
        std::cout.write(reinterpret_cast<const char*>(out), sizeof(out));
        std::cout << t.answer << t.request;
    }
}
