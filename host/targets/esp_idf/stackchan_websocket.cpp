#include "stackchan_websocket.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../runtime/websocket_messages.hpp"
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_websocket_client.h>
#include <memory>
#include <mutex>
#include <new>
#include <string_view>

namespace stackchan::websocket {
namespace {
class Client {
    esp_websocket_client_handle_t socket_{};
    std::mutex mutex_;
    Messages messages_;
    char* storage_{};
    char url_[SC_WS_URL_LIMIT + 1]{};
    static void event(void* context, esp_event_base_t, int32_t id, void* payload) {
        auto& client = *static_cast<Client*>(context);
        std::lock_guard lock(client.mutex_);
        if (id == WEBSOCKET_EVENT_CONNECTED)
            client.messages_.connected();
        else if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_CLOSED)
            client.messages_.disconnected();
        else if (id == WEBSOCKET_EVENT_DATA && payload) {
            auto& e = *static_cast<esp_websocket_event_data_t*>(payload);
            if (e.payload_offset >= 0 && e.payload_len >= 0 && e.data_len >= 0)
                client.messages_.fragment(e.op_code, e.fin, e.payload_offset, e.payload_len, e.data_ptr,
                                          e.data_len);
        }
    }

  public:
    bool start(std::string_view url, bool receiveMessages) {
        if (receiveMessages) {
            storage_ = static_cast<char*>(
                heap_caps_malloc(2 * SC_WS_MESSAGE_LIMIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!storage_)
                return false;
            messages_.useMessageStorage(storage_, SC_WS_MESSAGE_LIMIT);
        }
        std::memcpy(url_, url.data(), url.size());
        esp_websocket_client_config_t config{};
        config.uri = url_;
        config.buffer_size = 512;
        config.network_timeout_ms = 2000;
        config.reconnect_timeout_ms = 1000;
        config.enable_close_reconnect = true;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        socket_ = esp_websocket_client_init(&config);
        return socket_ &&
               esp_websocket_register_events(socket_, WEBSOCKET_EVENT_ANY, event, this) == ESP_OK &&
               esp_websocket_client_start(socket_) == ESP_OK;
    }
    bool copy(void* out) {
        std::lock_guard lock(mutex_);
        return messages_.copy(out);
    }
    bool read(void* out, size_t size) {
        std::lock_guard lock(mutex_);
        return messages_.read(out, size);
    }
    int32_t send(const char* data, size_t size) {
        if (!esp_websocket_client_is_connected(socket_))
            return SC_UNAVAILABLE;
        const int sent = esp_websocket_client_send_text(socket_, data, int(size), pdMS_TO_TICKS(1000));
        return sent == int(size) ? SC_OK : SC_IO;
    }
    ~Client() {
        if (socket_)
            esp_websocket_client_destroy(socket_);
        if (storage_)
            heap_caps_free(storage_);
    }
};
std::unique_ptr<Client> active;
} // namespace
void closeHost() {
    active.reset();
}
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_WS_CLOSE) {
        if (size)
            return SC_INVALID;
        closeHost();
        return SC_OK;
    }
    if (op == SC_WS_OPEN || op == SC_WS_OPEN_MESSAGES) {
        if (!size || size > SC_WS_URL_LIMIT || std::memchr(data, 0, size))
            return SC_INVALID;
        std::string_view url(reinterpret_cast<const char*>(data), size);
        if (!url.starts_with("ws://") && !url.starts_with("wss://"))
            return SC_INVALID;
        if (active)
            return SC_BUSY;
        auto client = std::unique_ptr<Client>(new (std::nothrow) Client);
        if (!client || !client->start(url, op == SC_WS_OPEN_MESSAGES))
            return SC_IO;
        active = std::move(client);
        return SC_OK;
    }
    if ((op == SC_WS_SNAPSHOT && size != sizeof(sc_ws_snapshot)) ||
        (op == SC_WS_READ_MESSAGE && size < sizeof(sc_ws_message)) ||
        (op == SC_WS_SEND_TEXT && size > SC_WS_MESSAGE_LIMIT))
        return SC_INVALID;
    if (!active)
        return SC_UNAVAILABLE;
    if (op == SC_WS_SNAPSHOT)
        return active->copy(data) ? SC_OK : SC_INVALID;
    if (op == SC_WS_READ_MESSAGE)
        return active->read(data, size) ? SC_OK : SC_LIMIT;
    if (op == SC_WS_SEND_TEXT)
        return active->send(size ? reinterpret_cast<char*>(data) : "", size);
    return SC_INVALID;
}
} // namespace stackchan::websocket
