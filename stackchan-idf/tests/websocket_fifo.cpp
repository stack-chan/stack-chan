#include "../../host/runtime/websocket_fifo.hpp"
#include <array>
#include <cassert>
#include <string>
int main() {
    using namespace stackchan::websocket;
    std::array<uint8_t, 98> ring{};
    std::array<uint8_t, 13> frame{};
    WorkerInbox inbox(ring.data(), ring.size(), frame.data(), frame.size());
    struct Event {
        sc_ws_worker_event meta{};
        char text[13]{};
    } e;
    auto take = [&](unsigned kind, std::string_view value = {}) {
        assert(inbox.next(&e, sizeof(e)) && e.meta.kind == kind && e.meta.length == value.size());
        assert(std::string_view(e.text, e.meta.length) == value);
    };
    take(SC_WS_IDLE);
    inbox.connected();
    take(SC_WS_CONNECTED);
    for (int n = 0; n < 9; n++) {
        inbox.fragment(1, false, 0, 4, "ab", 2);
        inbox.fragment(1, false, 2, 4, "cd", 2);
        inbox.fragment(9, true, 0, 0, nullptr, 0);
        inbox.fragment(0, true, 0, 2, "ef", 2);
        inbox.fragment(2, true, 0, 3, "abc", 3);
        assert(!inbox.next(&e, sizeof(e.meta)));
        take(SC_WS_TEXT, "abcdef");
        take(SC_WS_BINARY, "abc");
        take(SC_WS_IDLE);
    }
    for (int i = 0; i < 5; i++)
        inbox.fragment(1, true, 0, 13, "abcdefghijklm", 13);
    for (int i = 0; i < 4; i++)
        take(SC_WS_TEXT, "abcdefghijklm");
    take(SC_WS_FAILED);
    inbox.connected();
    take(SC_WS_FAILED);
    WorkerInbox closed(ring.data(), ring.size(), frame.data(), frame.size());
    closed.connected();
    closed.finish(true);
    closed.finish(false);
    assert(closed.next(&e, sizeof(e)) && e.meta.kind == SC_WS_CONNECTED);
    assert(closed.next(&e, sizeof(e)) && e.meta.kind == SC_WS_CLOSED);
    assert(validWorkerHeaders("ws://localhost:8080", ""));
    assert(!validWorkerHeaders("ws://localhost:8080", "Authorization: Bearer demo\r\n"));
    assert(validWorkerHeaders("wss://example.test/api", "Authorization: Bearer demo\r\nX-Device: abc\r\n"));
    assert(!validWorkerHeaders("wss://example.test/api", "Bad Header: invalid\r\n"));
    assert(!validWorkerHeaders("wss://example.test/api", "X-Test: hello\nHost: xxx\r\n"));
}
