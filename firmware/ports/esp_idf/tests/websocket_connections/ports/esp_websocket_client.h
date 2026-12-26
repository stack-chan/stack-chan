#pragma once
#include <cassert>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

using esp_event_base_t = const char*;
using Handler = void (*)(void*, esp_event_base_t, int32_t, void*);
struct Socket {
    Handler handler{};
    void* context{};
    bool destroyed{};
    std::function<void()> drainCallback;
    std::string url;
    std::vector<std::pair<int, std::string>> sent;
    void emit(int kind, void* data = nullptr) { handler(context, nullptr, kind, data); }
};
using esp_websocket_client_handle_t = Socket*;
struct esp_websocket_client_config_t {
    const char *uri, *headers;
    int buffer_size, network_timeout_ms, reconnect_timeout_ms;
    bool enable_close_reconnect, disable_auto_reconnect;
    void* crt_bundle_attach;
};
struct esp_websocket_event_data_t {
    int op_code, payload_offset, payload_len, data_len;
    const char* data_ptr;
    bool fin;
};
enum : std::uint8_t {
    ESP_OK,
    WEBSOCKET_EVENT_ANY,
    WEBSOCKET_EVENT_CONNECTED,
    WEBSOCKET_EVENT_CLOSED,
    WEBSOCKET_EVENT_DISCONNECTED,
    WEBSOCKET_EVENT_ERROR,
    WEBSOCKET_EVENT_DATA
};
constexpr int WS_TRANSPORT_OPCODES_PING = 9;
#define pdMS_TO_TICKS(n) n
inline std::deque<Socket> sockets;
inline Socket* esp_websocket_client_init(const esp_websocket_client_config_t* config) {
    auto& socket = sockets.emplace_back();
    socket.url = config->uri;
    return &socket;
}
inline int esp_websocket_register_events(Socket* s, int, Handler handler, void* context) {
    s->handler = handler;
    s->context = context;
    return ESP_OK;
}
inline int esp_websocket_client_start(Socket* s) {
    s->emit(WEBSOCKET_EVENT_CONNECTED);
    return ESP_OK;
}
inline void esp_websocket_client_destroy(Socket* s) {
    assert(!s->destroyed);
    if (s->drainCallback)
        s->drainCallback();
    s->destroyed = true;
}
inline bool esp_websocket_client_is_connected(Socket* s) {
    return !s->destroyed;
}
inline int esp_websocket_client_send_with_opcode(Socket* s, int op, const char* data, int n, int) {
    assert(!s->destroyed);
    s->sent.emplace_back(op, std::string(data ? data : "", n));
    return n;
}
inline int esp_websocket_client_send_text(Socket* s, const char* data, int n, int timeout) {
    return esp_websocket_client_send_with_opcode(s, 1, data, n, timeout);
}
inline int esp_websocket_client_send_bin(Socket* s, const char* data, int n, int timeout) {
    return esp_websocket_client_send_with_opcode(s, 2, data, n, timeout);
}
