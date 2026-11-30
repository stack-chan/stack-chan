#include "../../host/runtime/websocket_messages.hpp"
#include <array>
#include <cassert>
#include <cstring>

int main() {
    using stackchan::websocket::Messages;
    std::array<char, SC_WS_MESSAGE_LIMIT * 2> storage{};
    std::array<char, SC_WS_MESSAGE_LIMIT> payload{};
    payload.fill('a');
    payload.back() = 'z';
    Messages messages;
    messages.useMessageStorage(storage.data(), payload.size());
    messages.connected();
    messages.fragment(2, false, 0, 128, payload.data(), 128);
    messages.fragment(9, true, 0, 0, nullptr, 0);
    sc_ws_message cursor{};
    assert(messages.read(&cursor, sizeof(cursor)) && cursor.connected && !cursor.revision);
    messages.fragment(0, true, 0, payload.size() - 128, payload.data() + 128, payload.size() - 128);
    struct {
        sc_ws_message header;
        char text[SC_WS_MESSAGE_LIMIT];
    } received{};
    assert(!messages.read(&received, sizeof(received) - 1) && !received.header.revision);
    assert(messages.read(&received, sizeof(received)) && received.header.length == payload.size());
    assert(!std::memcmp(received.text, payload.data(), payload.size()));
    const auto revision = received.header.revision;
    received.text[0] = '!';
    assert(messages.read(&received, sizeof(received)) && received.text[0] == '!');
    messages.fragment(1, true, 0, payload.size() + 1, payload.data(), 1);
    assert(messages.read(&cursor, sizeof(cursor)) && cursor.revision == revision);
    messages.fragment(1, false, 0, 1, "x", 1);
    messages.disconnected();
    assert(messages.read(&cursor, sizeof(cursor)) && !cursor.connected && !cursor.length);
    messages.connected();
    messages.fragment(0, true, 0, 1, "y", 1);
    assert(messages.read(&cursor, sizeof(cursor)) && !cursor.revision &&
           cursor.connection != received.header.connection);
    messages.fragment(1, true, 0, 3, "new", 3);
    assert(messages.read(&received, sizeof(received)) && received.header.length == 3 &&
           !std::memcmp(received.text, "new", 3));
    sc_ws_snapshot small{};
    assert(!messages.copy(&small));
}
