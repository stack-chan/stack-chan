#include "stackchan/mod_loader.hpp"
#include "stackchan_websocket.hpp"
#include <cstdio>
#include <cstdlib>
#include <esp_heap_caps.h>
#include <esp_websocket_client.h>
#include <fstream>
#include <iterator>

static void frame(Socket& socket, int op, char value) {
    esp_websocket_event_data_t event{op, 0, 1, 1, &value, true};
    socket.emit(WEBSOCKET_EVENT_DATA, &event);
}
int main(int argc, char** argv) {
    assert(argc == 2);
    std::ifstream stream(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(stream), {}};
    stackchan::mod_loader::Module module;
    auto dispatch = [](void*, uint32_t op, uint8_t* p, uint32_t n) {
        return stackchan::websocket::hostCall(op, p, n);
    };
    for (bool fail : {false, true}) {
        assert(bytes.size() > 20 && module.open(bytes.data() + 20, bytes.size() - 20, dispatch, nullptr));
        auto phase = [&](unsigned n) {
            if (!module.event(n)) {
                std::fprintf(stderr, "phase %u: %s\n", n, module.error());
                std::exit(1);
            }
        };
        phase(0);
        assert(sockets.size() == 2 && allocations == 2);
        auto& a = sockets[0];
        auto& b = sockets[1];
        assert(a.url == "ws://fixture/control" && b.url == "ws://fixture/playback");
        frame(b, 2, char(0xfe));
        frame(a, 1, 'c');
        frame(b, 1, 'p');
        frame(a, 2, char(0xfc));
        phase(1);
        assert(a.sent.size() == 2 && b.sent.size() == 2);
        assert(a.sent.back().first == 1 && a.sent.back().second == "x");
        assert(b.sent.back().first == 2 && b.sent.back().second == std::string(1, char(0xf1)));
        a.emit(WEBSOCKET_EVENT_CLOSED);
        phase(2);
        assert(a.destroyed && !b.destroyed && sockets.size() == 3);
        frame(a, 1, '!');
        a.emit(WEBSOCKET_EVENT_DISCONNECTED);
        frame(b, 1, 's');
        phase(3);
        phase(4);
        if (fail)
            assert(!module.event(5));
        module.close();
        stackchan::websocket::closeHost();
        stackchan::websocket::closeHost();
        assert(allocations == 0);
        for (auto& socket : sockets)
            assert(socket.destroyed);
        sockets.clear();
    }
}
