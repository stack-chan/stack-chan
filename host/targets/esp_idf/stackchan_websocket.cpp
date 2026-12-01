#include "stackchan_websocket.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../runtime/chat_audioio_fragments.hpp"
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
void dispatch(void*, esp_event_base_t, int32_t, void*);

class Client {
    esp_websocket_client_handle_t socket_{};
    std::mutex mutex_;
    Messages messages_;
    char* storage_{};
    std::unique_ptr<WorkerInbox> worker_;
    std::unique_ptr<chat_audioio::AudioFragments> fragments_;
    std::unique_ptr<char[]> headers_;
    char url_[SC_WS_URL_LIMIT + 1]{};

  public:
    void event(int32_t id, void* payload) {
        std::lock_guard lock(mutex_);
        if (worker_) {
            auto& inbox = *worker_;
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
            messages_.connected();
        else if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_CLOSED)
            messages_.disconnected();
        else if (id == WEBSOCKET_EVENT_DATA && payload) {
            auto& e = *static_cast<esp_websocket_event_data_t*>(payload);
            if (e.payload_offset >= 0 && e.payload_len >= 0 && e.data_len >= 0)
                messages_.fragment(e.op_code, e.fin, e.payload_offset, e.payload_len, e.data_ptr, e.data_len);
        }
    }

    bool start(uint32_t id, std::string_view url, bool receiveMessages, bool worker, std::string_view headers,
               uint32_t pcm) {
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
            if (pcm) {
                fragments_.reset(new (std::nothrow) chat_audioio::AudioFragments(pcm));
                if (!fragments_)
                    return false;
                worker_->stream(chat_audioio::AudioFragments::ingest, fragments_.get());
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
        config.buffer_size = pcm == SC_WS_HUME_PCM ? 4096 : 512;
        config.network_timeout_ms = 2000;
        config.reconnect_timeout_ms = 1000;
        config.enable_close_reconnect = !worker;
        config.disable_auto_reconnect = worker;
        config.headers = headers_.get();
        config.crt_bundle_attach = esp_crt_bundle_attach;
        socket_ = esp_websocket_client_init(&config);
        // ESP-IDF echoes this opaque cookie. A pointer to a retired Client could be reused.
        // NOLINTNEXTLINE(performance-no-int-to-ptr)
        auto* cookie = reinterpret_cast<void*>(uintptr_t(id));
        return socket_ &&
               esp_websocket_register_events(socket_, WEBSOCKET_EVENT_ANY, dispatch, cookie) == ESP_OK &&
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
// Host calls and MOD teardown run on the MOD thread. Driver callbacks may arrive on another task.
struct Slot {
    std::mutex mutex;
    uint32_t id{};
    std::unique_ptr<Client> client;

    void close() {
        std::unique_ptr<Client> retired;
        {
            std::lock_guard lock(mutex);
            id = 0;
            retired = std::move(client);
        }
        // Destroy outside the lock: the driver can wait for a callback to finish.
    }
};
Slot slots[SC_WS_CONNECTION_LIMIT];
uint32_t nextId = 1;
uint32_t defaultId{};

void dispatch(void* context, esp_event_base_t, int32_t event, void* payload) {
    const auto id = reinterpret_cast<uintptr_t>(context);
    for (auto& slot : slots) {
        std::lock_guard lock(slot.mutex);
        if (slot.id == id && slot.client) {
            slot.client->event(event, payload);
            return;
        }
    }
}
Slot* find(uint32_t id) {
    for (auto& slot : slots)
        if (slot.id == id)
            return &slot;
    return nullptr;
}
int32_t open(uint32_t& id, std::string_view url, bool receiveMessages, bool worker,
             std::string_view headers = {}, uint32_t pcm = 0) {
    auto* slot = find(0);
    if (id || !slot)
        return SC_BUSY;
    if (!nextId)
        return SC_LIMIT;
    auto client = std::unique_ptr<Client>(new (std::nothrow) Client);
    if (!client)
        return SC_IO;
    {
        std::lock_guard lock(slot->mutex);
        slot->client = std::move(client);
        slot->id = nextId++;
    }
    if (!slot->client->start(slot->id, url, receiveMessages, worker, headers, pcm)) {
        slot->close();
        return SC_IO;
    }
    id = slot->id;
    return SC_OK;
}
} // namespace
void closeHost() {
    defaultId = 0;
    for (auto& slot : slots)
        slot.close();
}
int32_t hostCall(uint32_t op, uint8_t* data, uint32_t size) {
    const bool addressed = op == SC_WS_CONNECTION_CALL;
    sc_ws_connection_call call{};
    uint8_t* packet = data;
    if (addressed) {
        if (size < sizeof(call))
            return SC_INVALID;
        std::memcpy(&call, data, sizeof(call));
        op = call.operation;
        if (op != SC_WS_WORKER_OPEN && op != SC_WS_WORKER_NEXT && op != SC_WS_SEND_TEXT &&
            op != SC_WS_SEND_BINARY && op != SC_WS_CLOSE)
            return SC_INVALID;
        if (op == SC_WS_WORKER_OPEN && call.id)
            return SC_INVALID;
        // The default connection is accessible only through the original ABI.
        if (op != SC_WS_WORKER_OPEN && (!call.id || call.id == defaultId))
            return SC_UNAVAILABLE;
        data += sizeof(call);
        size -= sizeof(call);
    }
    auto& id = addressed ? call.id : defaultId;
    if (op == SC_WS_CLOSE) {
        if (size)
            return SC_INVALID;
        auto* slot = id ? find(id) : nullptr;
        if (!slot)
            return addressed ? SC_UNAVAILABLE : SC_OK;
        slot->close();
        id = 0;
        return SC_OK;
    }
    if (op == SC_WS_WORKER_OPEN) {
        sc_ws_worker_open request{};
        if (size < sizeof(request))
            return SC_INVALID;
        std::memcpy(&request, data, sizeof(request));
        auto pcm = request.url_size & SC_WS_CODEC_MASK;
        if (addressed && pcm)
            return SC_INVALID;
        if (pcm && pcm != SC_WS_OPENAI_PCM && pcm != SC_WS_DEEPGRAM_PCM && pcm != SC_WS_GEMINI_PCM &&
            pcm != SC_WS_HUME_PCM && pcm != SC_WS_ELEVEN_PCM && pcm != SC_WS_XIAOZHI_V1)
            return SC_INVALID;
        request.url_size &= ~SC_WS_CODEC_MASK;
        if (!request.url_size || request.url_size > SC_WS_URL_LIMIT ||
            request.headers_size >
                (pcm == SC_WS_XIAOZHI_V1 ? SC_WS_XIAOZHI_HEADER_LIMIT : SC_WS_WORKER_HEADER_LIMIT) ||
            size != sizeof(request) + request.url_size + request.headers_size)
            return SC_INVALID;
        const auto* text = reinterpret_cast<const char*>(data + sizeof(request));
        std::string_view url(text, request.url_size), headers(text + request.url_size, request.headers_size);
        if (!(pcm == SC_WS_XIAOZHI_V1 ? validXiaozhiHeaders(url, headers) : validWorkerHeaders(url, headers)))
            return SC_INVALID;
        const auto result = open(id, url, false, true, headers, pcm == SC_WS_XIAOZHI_V1 ? 0 : pcm);
        if (addressed && result == SC_OK)
            std::memcpy(packet, &call, sizeof(call));
        return result;
    }
    if (op == SC_WS_OPEN || op == SC_WS_OPEN_MESSAGES) {
        if (!size || size > SC_WS_URL_LIMIT || std::memchr(data, 0, size))
            return SC_INVALID;
        std::string_view url(reinterpret_cast<const char*>(data), size);
        if (!url.starts_with("ws://") && !url.starts_with("wss://"))
            return SC_INVALID;
        return open(id, url, op == SC_WS_OPEN_MESSAGES, false);
    }
    if ((op == SC_WS_SNAPSHOT && size != sizeof(sc_ws_snapshot)) ||
        (op == SC_WS_READ_MESSAGE && size < sizeof(sc_ws_message)) ||
        ((op == SC_WS_WORKER_NEXT) &&
         (size < sizeof(sc_ws_worker_event) || size > sizeof(sc_ws_worker_event) + SC_WS_MESSAGE_LIMIT)) ||
        ((op == SC_WS_SEND_TEXT || op == SC_WS_SEND_BINARY) && size > SC_WS_MESSAGE_LIMIT))
        return SC_INVALID;
    auto* slot = id ? find(id) : nullptr;
    if (!slot)
        return SC_UNAVAILABLE;
    if (op == SC_WS_SNAPSHOT)
        return slot->client->copy(data) ? SC_OK : SC_INVALID;
    if (op == SC_WS_READ_MESSAGE)
        return slot->client->read(data, size) ? SC_OK : SC_LIMIT;
    if (op == SC_WS_WORKER_NEXT)
        return slot->client->next(data, size);
    if (op == SC_WS_SEND_TEXT || op == SC_WS_SEND_BINARY)
        return slot->client->send(size ? reinterpret_cast<const char*>(data) : "", size,
                                  op == SC_WS_SEND_BINARY);
    return SC_INVALID;
}
} // namespace stackchan::websocket
