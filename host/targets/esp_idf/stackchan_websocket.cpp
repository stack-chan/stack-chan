#include "stackchan_websocket.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../runtime/chat_audioio_stream.hpp"
#include "../../runtime/websocket_fifo.hpp"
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
    std::unique_ptr<WorkerInbox> worker_;
    std::unique_ptr<chat_audioio::OpenAiPcmStream> pcm_;
    std::unique_ptr<chat_audioio::DeepgramPcmStream> binary_;
    std::unique_ptr<char[]> headers_;
    char url_[SC_WS_URL_LIMIT + 1]{};
    static void event(void* context, esp_event_base_t, int32_t id, void* payload) {
        auto& client = *static_cast<Client*>(context);
        std::lock_guard lock(client.mutex_);
        if (client.worker_) {
            auto& inbox = *client.worker_;
            if (id == WEBSOCKET_EVENT_CONNECTED)
                inbox.connected();
            else if (id == WEBSOCKET_EVENT_CLOSED)
                inbox.finish(true);
            else if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_ERROR)
                inbox.finish(false);
            else if (id == WEBSOCKET_EVENT_DATA && payload) {
                const auto& e = *static_cast<esp_websocket_event_data_t*>(payload);
                if (e.op_code == 8 && e.payload_offset == 0 && e.payload_len <= e.data_len) {
                    const auto* bytes = reinterpret_cast<const uint8_t*>(e.data_ptr);
                    inbox.finish(e.data_len >= 2 && bytes && bytes[0] == 3 && bytes[1] == 232);
                } else if (e.payload_offset >= 0 && e.payload_len >= 0 && e.data_len >= 0)
                    inbox.fragment(e.op_code, e.fin, e.payload_offset, e.payload_len, e.data_ptr, e.data_len);
            }
            return;
        }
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
    bool start(std::string_view url, bool receiveMessages, bool worker = false, std::string_view headers = {},
               uint32_t pcm = 0) {
        if (worker) {
            constexpr size_t queueSize = 128 * 1024;
            auto* bytes = static_cast<uint8_t*>(
                heap_caps_malloc(queueSize + SC_WS_MESSAGE_LIMIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            storage_ = reinterpret_cast<char*>(bytes);
            if (!bytes)
                return false;
            worker_.reset(new (std::nothrow)
                              WorkerInbox(bytes, queueSize, bytes + queueSize, SC_WS_MESSAGE_LIMIT));
            if (!worker_)
                return false;
            if (pcm == SC_WS_DEEPGRAM_PCM) {
                binary_.reset(new (std::nothrow) chat_audioio::DeepgramPcmStream);
                if (!binary_)
                    return false;
                worker_->processText(chat_audioio::DeepgramPcmStream::text, binary_.get(),
                                     chat_audioio::DeepgramPcmStream::binary);
            }
            if (pcm == SC_WS_OPENAI_PCM) {
                pcm_.reset(new (std::nothrow) chat_audioio::OpenAiPcmStream);
                if (!pcm_)
                    return false;
                worker_->processText(chat_audioio::OpenAiPcmStream::visit, pcm_.get());
            }
            if (!headers.empty()) {
                headers_.reset(new (std::nothrow) char[headers.size() + 1]);
                if (!headers_)
                    return false;
                std::memcpy(headers_.get(), headers.data(), headers.size());
                headers_[headers.size()] = 0;
            }
        } else if (receiveMessages) {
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
        config.enable_close_reconnect = !worker;
        config.disable_auto_reconnect = worker;
        config.headers = headers_.get();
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
    int32_t next(void* data, size_t size) {
        {
            std::lock_guard lock(mutex_);
            if (!worker_)
                return SC_INVALID;
            if (!worker_->next(data, size))
                return SC_LIMIT;
        }
        sc_ws_worker_event frame{};
        std::memcpy(&frame, data, sizeof(frame));
        if (frame.kind == SC_WS_CONNECTED) {
            // A Pong wakes IDF's parent TCP poll when the upgrade already buffered the server greeting.
            if (esp_websocket_client_send_with_opcode(socket_, WS_TRANSPORT_OPCODES_PING, nullptr, 0,
                                                      pdMS_TO_TICKS(1000)) < 0)
                return SC_IO;
        }
        return SC_OK;
    }
    int32_t send(const char* data, size_t size, bool binary) {
        if (!esp_websocket_client_is_connected(socket_))
            return SC_UNAVAILABLE;
        const auto sendFrame = binary ? esp_websocket_client_send_bin : esp_websocket_client_send_text;
        const int sent = sendFrame(socket_, data, int(size), pdMS_TO_TICKS(1000));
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
    if (op == SC_WS_WORKER_OPEN) {
        sc_ws_worker_open request{};
        if (size < sizeof(request))
            return SC_INVALID;
        std::memcpy(&request, data, sizeof(request));
        auto pcm = request.url_size & (SC_WS_OPENAI_PCM | SC_WS_DEEPGRAM_PCM);
        if (pcm == (SC_WS_OPENAI_PCM | SC_WS_DEEPGRAM_PCM))
            return SC_INVALID;
        request.url_size &= ~(SC_WS_OPENAI_PCM | SC_WS_DEEPGRAM_PCM);
        if (!request.url_size || request.url_size > SC_WS_URL_LIMIT ||
            request.headers_size > SC_WS_WORKER_HEADER_LIMIT ||
            size != sizeof(request) + request.url_size + request.headers_size)
            return SC_INVALID;
        const auto* text = reinterpret_cast<const char*>(data + sizeof(request));
        std::string_view url(text, request.url_size), headers(text + request.url_size, request.headers_size);
        if (!validWorkerHeaders(url, headers))
            return SC_INVALID;
        if (active)
            return SC_BUSY;
        auto client = std::unique_ptr<Client>(new (std::nothrow) Client);
        if (!client || !client->start(url, false, true, headers, pcm))
            return SC_IO;
        active = std::move(client);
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
        ((op == SC_WS_WORKER_NEXT) &&
         (size < sizeof(sc_ws_worker_event) || size > sizeof(sc_ws_worker_event) + SC_WS_MESSAGE_LIMIT)) ||
        ((op == SC_WS_SEND_TEXT || op == SC_WS_SEND_BINARY) && size > SC_WS_MESSAGE_LIMIT))
        return SC_INVALID;
    if (!active)
        return SC_UNAVAILABLE;
    if (op == SC_WS_SNAPSHOT)
        return active->copy(data) ? SC_OK : SC_INVALID;
    if (op == SC_WS_READ_MESSAGE)
        return active->read(data, size) ? SC_OK : SC_LIMIT;
    if (op == SC_WS_WORKER_NEXT)
        return active->next(data, size);
    if (op == SC_WS_SEND_TEXT || op == SC_WS_SEND_BINARY)
        return active->send(size ? reinterpret_cast<const char*>(data) : "", size, op == SC_WS_SEND_BINARY);
    return SC_INVALID;
}
} // namespace stackchan::websocket
