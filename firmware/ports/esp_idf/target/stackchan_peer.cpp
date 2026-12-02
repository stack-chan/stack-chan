#include "stackchan_peer.hpp"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "peer_endpoint.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <new>

bool stackchan_peer_radio(bool acquire);
namespace stackchan::peer {
namespace {
struct Packet {
    Address src, dst;
    uint16_t n;
    uint8_t bytes[250];
};
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
QueueHandle_t receiving{};
void enqueue(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (!info || !info->src_addr || !info->des_addr || !data || len < 18 || len > 250)
        return;
    Packet packet;
    std::memcpy(packet.src.data(), info->src_addr, 6);
    std::memcpy(packet.dst.data(), info->des_addr, 6);
    packet.n = len;
    std::memcpy(packet.bytes, data, len);
    portENTER_CRITICAL(&mux);
    if (receiving)
        xQueueSend(receiving, &packet, 0);
    portEXIT_CRITICAL(&mux);
}
bool derive(const char* domain, const char* pass, uint8_t (&out)[32]) {
    uint8_t input[112];
    size_t prefix = std::strlen(domain), length = std::strlen(pass);
    std::memcpy(input, domain, prefix);
    std::memcpy(input + prefix, pass, length);
    int error = mbedtls_sha256(input, prefix + length, out, 0);
    explicit_bzero(input, sizeof(input));
    return !error;
}
class EspNow final : public Endpoint {
    uint8_t lmk_[32]{}, auth_[32]{};
    bool keyed_{}, nowInit_{}, radioHeld_{};
    QueueHandle_t queue_{};
    SemaphoreHandle_t done_{};
    std::atomic<bool> running_{};
    Address self_{};
    bool tag(Address from, Address to, const uint8_t* bytes, size_t n, uint8_t (&out)[32]) {
        if (n > 234)
            return false;
        uint8_t message[246];
        std::memcpy(message, from.data(), 6);
        std::memcpy(message + 6, to.data(), 6);
        std::memcpy(message + 12, bytes, n);
        auto md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
        return md && !mbedtls_md_hmac(md, auth_, sizeof(auth_), message, 12 + n, out);
    }
    void work() {
        Packet p;
        while (running_.load()) {
            if (!xQueueReceive(queue_, &p, pdMS_TO_TICKS(20)))
                continue;
            bool secure = false;
            if (keyed_ && p.dst != broadcast) {
                if (p.n < 34 || p.dst != self_)
                    continue;
                uint8_t check[32], diff = 0;
                if (!tag(p.src, self_, p.bytes, p.n - 16, check))
                    continue;
                for (int i = 0; i < 16; ++i)
                    diff |= check[i] ^ p.bytes[p.n - 16 + i];
                if (diff)
                    continue;
                p.n -= 16;
                secure = true;
            }
            session.receive(p.src, p.bytes, p.n, secure, esp_timer_get_time() / 1000);
        }
        xSemaphoreGive(done_);
        vTaskDelete(nullptr);
    }

  public:
    bool add(Address address) override {
        if (esp_now_is_peer_exist(address.data()))
            return true;
        esp_now_peer_info_t p{};
        std::memcpy(p.peer_addr, address.data(), 6);
        p.ifidx = WIFI_IF_STA;
        if ((p.encrypt = keyed_ && address != broadcast))
            std::memcpy(p.lmk, lmk_, 16);
        return esp_now_add_peer(&p) == ESP_OK;
    }
    void remove(Address a) override { esp_now_del_peer(a.data()); }
    bool send(Address a, const uint8_t* data, size_t length) override {
        if (!keyed_ || a == broadcast)
            return esp_now_send(a.data(), data, length) == ESP_OK;
        uint8_t frame[250], digest[32];
        if (!tag(self_, a, data, length, digest))
            return false;
        std::memcpy(frame, data, length);
        std::memcpy(frame + length, digest, 16);
        return esp_now_send(a.data(), frame, length + 16) == ESP_OK;
    }
    int start(const sc_peer_open& o) override {
        if (o.transport > 1)
            return SC_PEER_NOT_SUPPORTED;
        if (!std::memchr(o.service, 0, sizeof(o.service)) || !*o.service ||
            !std::memchr(o.name, 0, sizeof(o.name)) || !std::memchr(o.key, 0, sizeof(o.key)) ||
            (*o.key && std::strlen(o.key) < 16))
            return SC_PEER_INVALID;
        radioHeld_ = stackchan_peer_radio(true);
        if (!radioHeld_)
            return SC_PEER_UNAVAILABLE;
        if (esp_wifi_get_mac(WIFI_IF_STA, self_.data()) != ESP_OK || esp_now_init() != ESP_OK)
            return SC_PEER_TRANSPORT;
        nowInit_ = true;
        keyed_ = *o.key;
        if (keyed_ &&
            (!derive("stackchan-local-peer-v1:", o.key, lmk_) ||
             !derive("stackchan-local-peer-auth-v1:", o.key, auth_) || esp_now_set_pmk(lmk_) != ESP_OK))
            return SC_PEER_TRANSPORT;
        queue_ = xQueueCreate(12, sizeof(Packet));
        done_ = xSemaphoreCreateBinary();
        if (!queue_ || !done_)
            return SC_PEER_TRANSPORT;
        portENTER_CRITICAL(&mux);
        receiving = queue_;
        portEXIT_CRITICAL(&mux);
        if (esp_now_register_recv_cb(enqueue) != ESP_OK)
            return SC_PEER_TRANSPORT;
        int code = session.open(o, self_, esp_random());
        if (code)
            return code;
        running_ = true;
        if (xTaskCreate([](void* arg) { static_cast<EspNow*>(arg)->work(); }, "local-peer", 8192, this, 4,
                        nullptr) != pdPASS) {
            running_ = false;
            return SC_PEER_TRANSPORT;
        }
        return SC_PEER_RESULT_OK;
    }
    ~EspNow() {
        portENTER_CRITICAL(&mux);
        receiving = nullptr;
        portEXIT_CRITICAL(&mux);
        if (running_.exchange(false))
            xSemaphoreTake(done_, portMAX_DELAY);
        if (nowInit_) {
            esp_now_unregister_recv_cb();
            session.close();
            esp_now_deinit();
        }
        if (done_)
            vSemaphoreDelete(done_);
        if (queue_)
            vQueueDelete(queue_);
        if (radioHeld_)
            stackchan_peer_radio(false);
        explicit_bzero(lmk_, sizeof(lmk_));
        explicit_bzero(auth_, sizeof(auth_));
    }
};
std::unique_ptr<Endpoint> active;
} // namespace
bool hostOpen() {
    return bool(active);
}
bool hostReady() {
    return active && active->session.ready();
}
void hostClose() {
    active.reset();
}
int32_t hostCall(uint32_t op, uint8_t* bytes, uint32_t size) {
    if (op == SC_PEER_ID) {
        Address own{};
        char id[13];
        if (size != sizeof(id))
            return SC_PEER_INVALID;
        if (esp_read_mac(own.data(), ESP_MAC_WIFI_STA) != ESP_OK)
            return SC_PEER_TRANSPORT;
        formatId(own, id);
        std::memcpy(bytes, id, sizeof(id));
        return 0;
    }
    if (op == SC_PEER_OPEN) {
        if (active || size != sizeof(sc_peer_open))
            return SC_PEER_INVALID;
        sc_peer_open options;
        std::memcpy(&options, bytes, size);
        auto obj =
            options.transport == 2 ? makeBleEndpoint() : std::unique_ptr<Endpoint>(new (std::nothrow) EspNow);
        int result = obj ? obj->start(options) : SC_PEER_TRANSPORT;
        explicit_bzero(&options, sizeof(options));
        if (!result)
            active = std::move(obj);
        return result;
    }
    if (op == SC_PEER_CLOSE) {
        if (size)
            return SC_PEER_INVALID;
        hostClose();
        return 0;
    }
    if (!active)
        return SC_PEER_CLOSED;
    if (op == SC_PEER_DISCOVER) {
        if (size != sizeof(sc_peer_list))
            return SC_PEER_INVALID;
        sc_peer_list list;
        std::memcpy(&list, bytes, size);
        auto result = active->session.discover(list);
        if (!result)
            std::memcpy(bytes, &list, size);
        return result;
    }
    if (size != sizeof(sc_peer_message))
        return SC_PEER_INVALID;
    // All message members are byte-aligned, including their guest address.
    static_assert(alignof(sc_peer_message) == 1);
    sc_peer_message message;
    std::memcpy(&message, bytes, size);
    int result = op == SC_PEER_NEXT ? active->session.next(message)
                                    : active->session.send(message, op == SC_PEER_BROADCAST);
    if (!result)
        std::memcpy(bytes, &message, size);
    return result;
}
} // namespace stackchan::peer
