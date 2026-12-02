#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "local_peer/ble_record.hpp"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "peer_endpoint.hpp"
#include "stackchan_nus.hpp"
#include <atomic>
#include <mutex>
#include <new>

namespace stackchan::peer {
namespace {
class Nus final : public Endpoint, public ble::Listener {
    struct Outgoing {
        uint8_t bytes[272];
        unsigned len;
    };
    struct Incoming {
        uint32_t epoch;
        BleRecord record;
    };
    RecordDecoder decoder_;
    uint32_t epoch_{};
    Address self_{}, remote_{};
    std::mutex lock_;
    bool keyed_{}, connectedPeer_{}, notify_{}, started_{};
    uint8_t key_[32]{};
    QueueHandle_t incoming_{}, outgoing_{};
    SemaphoreHandle_t done_{};
    std::atomic<bool> running_{};
    bool receive(const uint8_t* data, uint16_t size) override {
        std::lock_guard guard(lock_);
        if (!notify_)
            return true;
        Incoming packet;
        for (size_t i = 0; i < size; ++i) {
            if (decoder_.push(data[i], packet.record)) {
                packet.epoch = epoch_;
                if (!xQueueSend(incoming_, &packet, 0))
                    return false;
            }
        }
        return true;
    }
    void state(bool, bool subscribed, uint32_t epoch) override {
        std::lock_guard guard(lock_);
        epoch_ = epoch;
        notify_ = subscribed;
        connectedPeer_ = false;
        remote_ = {};
        decoder_.reset();
        xQueueReset(outgoing_);
        xQueueReset(incoming_);
        if (notify_)
            enqueue(BleRecord{self_, broadcast, 1, 0, false});
    }
    bool enqueue(const BleRecord& r) {
        Outgoing out;
        out.len = encodeRecord(r, out.bytes);
        return out.len && xQueueSend(outgoing_, &out, 0);
    }
    bool tag(const BleRecord& r, uint8_t (&out)[32]) {
        uint8_t bytes[246];
        std::memcpy(bytes, r.source.data(), 6);
        std::memcpy(bytes + 6, r.destination.data(), 6);
        std::memcpy(bytes + 12, r.payload, r.length);
        const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
        return md && !mbedtls_md_hmac(md, key_, sizeof(key_), bytes, 12 + r.length, out);
    }
    void receive(Incoming& packet) {
        auto& r = packet.record;
        bool secure = false;
        {
            std::lock_guard guard(lock_);
            if (packet.epoch != epoch_ || !notify_ || r.source == self_)
                return;
            if (r.kind == 1) {
                if (!r.authenticated && r.destination == broadcast && !r.length) {
                    remote_ = r.source;
                    connectedPeer_ = true;
                }
                return;
            }
            if (!connectedPeer_ || r.source != remote_ ||
                (r.destination != broadcast && r.destination != self_))
                return;
            if (keyed_ && r.destination != broadcast) {
                uint8_t expected[32], diff = 0;
                if (!r.authenticated || !tag(r, expected))
                    return;
                for (unsigned i = 0; i < 16; ++i)
                    diff |= expected[i] ^ r.tag[i];
                if (diff)
                    return;
                secure = true;
            } else if (r.authenticated)
                return;
        }
        session.receive(r.source, r.payload, r.length, secure, esp_timer_get_time() / 1000);
    }
    void work() {
        Outgoing frame{};
        unsigned pos = 0;
        uint32_t epoch = 0;
        Address previous{};
        while (running_) {
            Incoming packet;
            bool transmit = false, changed = false;
            {
                std::lock_guard guard(lock_);
                if (epoch != epoch_) {
                    pos = frame.len = 0;
                    epoch = epoch_;
                    changed = true;
                }
                if (notify_) {
                    if (pos == frame.len && xQueueReceive(outgoing_, &frame, 0))
                        pos = 0;
                    transmit = pos < frame.len;
                }
            }
            if (changed && previous != Address{}) {
                session.disconnected(previous);
                previous = {};
            }
            if (xQueueReceive(incoming_, &packet, 0)) {
                receive(packet);
                std::lock_guard guard(lock_);
                if (packet.epoch == epoch_ && connectedPeer_)
                    previous = remote_;
            }
            if (transmit) {
                auto n = std::min<unsigned>(20, frame.len - pos);
                if (ble::notifyNus(epoch, frame.bytes + pos, n)) {
                    pos += n;
                    continue;
                }
            }
            vTaskDelay(1);
        }
        xSemaphoreGive(done_);
        vTaskDelete(nullptr);
    }

  public:
    bool add(Address a) override {
        std::lock_guard guard(lock_);
        return a == broadcast || (connectedPeer_ && a == remote_);
    }
    void remove(Address) override {}
    bool send(Address dest, const uint8_t* data, size_t n) override {
        std::lock_guard guard(lock_);
        if (!notify_ || !connectedPeer_)
            return dest == broadcast;
        if (n > 234 || (dest != broadcast && dest != remote_))
            return false;
        BleRecord r{self_, dest, 2, uint8_t(n), keyed_ && dest != broadcast};
        std::memcpy(r.payload, data, n);
        if (r.authenticated) {
            uint8_t digest[32];
            if (!tag(r, digest))
                return false;
            std::memcpy(r.tag, digest, 16);
        }
        return enqueue(r);
    }
    int start(const sc_peer_open& o) override {
        if (!std::memchr(o.key, 0, sizeof(o.key)) || esp_read_mac(self_.data(), ESP_MAC_WIFI_STA) != ESP_OK)
            return SC_PEER_INVALID;
        if ((keyed_ = *o.key)) {
            char buf[96] = "stackchan-local-peer-auth-v1:";
            constexpr size_t prefix = sizeof("stackchan-local-peer-auth-v1:") - 1;
            static_assert(prefix + sizeof(o.key) <= sizeof(buf));
            std::memcpy(buf + prefix, o.key, std::strlen(o.key) + 1);
            int err = mbedtls_sha256(reinterpret_cast<const uint8_t*>(buf), std::strlen(buf), key_, 0);
            explicit_bzero(buf, sizeof(buf));
            if (err)
                return SC_PEER_TRANSPORT;
        }
        incoming_ = xQueueCreate(12, sizeof(Incoming));
        outgoing_ = xQueueCreate(12, sizeof(Outgoing));
        done_ = xSemaphoreCreateBinary();
        if (!incoming_ || !outgoing_ || !done_)
            return SC_PEER_TRANSPORT;
        int code = session.open(o, self_, esp_random());
        if (code)
            return code;
        running_ = true;
        if (xTaskCreate([](void* arg) { static_cast<Nus*>(arg)->work(); }, "peer-nus", 8192, this, 4,
                        nullptr) != pdPASS) {
            running_ = false;
            return SC_PEER_TRANSPORT;
        }
        started_ = ble::openNus(*this);
        return started_ ? 0 : SC_PEER_TRANSPORT;
    }
    ~Nus() override {
        if (running_.exchange(false))
            xSemaphoreTake(done_, portMAX_DELAY);
        if (started_)
            ble::closeNus(*this);
        session.close();
        if (incoming_)
            vQueueDelete(incoming_);
        if (outgoing_)
            vQueueDelete(outgoing_);
        if (done_)
            vSemaphoreDelete(done_);
        explicit_bzero(key_, sizeof(key_));
    }
};
} // namespace
std::unique_ptr<Endpoint> makeBleEndpoint() {
    return std::unique_ptr<Endpoint>(new (std::nothrow) Nus);
}
} // namespace stackchan::peer
