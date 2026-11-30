#include "stackchan_beacon.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/beacon_abi.h"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "sdkconfig.h"
#if CONFIG_BT_NIMBLE_ENABLED
#include "../../runtime/beacon_packet.hpp"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "stackchan_ble.hpp"
#include <memory>
#include <mutex>
#include <new>
namespace stackchan::ble {
namespace {
class Advertiser final : public Owner {
    uint8_t addressType_{};
    sc_beacon current_;
    std::mutex lock_;
    static int gap(ble_gap_event*, void*) { return 0; }

  public:
    explicit Advertiser(sc_beacon packet) : current_(packet) {}
    bool configure() override {
        ble_svc_gap_init();
        ble_svc_gatt_init();
        return true;
    }
    bool synced() override {
        std::lock_guard guard(lock_);
        return !ble_hs_id_infer_auto(0, &addressType_) && send(current_);
    }
    bool publish(const sc_beacon& packet) {
        std::lock_guard guard(lock_);
        if (!send(packet))
            return false;
        current_ = packet;
        return true;
    }

  private:
    bool send(const sc_beacon& packet) {
        if (ble_gap_adv_active() && ble_gap_adv_stop())
            return false;
        uint8_t wire[25];
        peer::encodeBeacon(packet, wire);
        ble_hs_adv_fields fields{};
        fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
        fields.mfg_data = wire;
        fields.mfg_data_len = sizeof(wire);
        ble_gap_adv_params params{};
        params.conn_mode = BLE_GAP_CONN_MODE_UND;
        params.disc_mode = BLE_GAP_DISC_MODE_GEN;
        return !ble_gap_adv_set_fields(&fields) &&
               !ble_gap_adv_start(addressType_, nullptr, BLE_HS_FOREVER, &params, gap, this);
    }
};
class Scanner final : public Owner {
    peer::BeaconInbox inbox_;
    std::mutex lock_;
    static int gap(ble_gap_event* event, void* arg) {
        if (event->type != BLE_GAP_EVENT_DISC)
            return 0;
        ble_hs_adv_fields fields{};
        if (ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data))
            return 0;
        auto& scan = *static_cast<Scanner*>(arg);
        std::lock_guard guard(scan.lock_);
        scan.inbox_.offer(fields.mfg_data, fields.mfg_data_len);
        return 0;
    }

  public:
    explicit Scanner(sc_beacon target) : inbox_(target) {}
    bool synced() override {
        uint8_t addr{};
        ble_gap_disc_params params{};
        params.passive = 1;
        params.filter_duplicates = 0;
        return !ble_hs_id_infer_auto(0, &addr) && !ble_gap_disc(addr, BLE_HS_FOREVER, &params, gap, this);
    }
    bool read(sc_beacon& result) {
        std::lock_guard guard(lock_);
        return inbox_.next(result);
    }
};
Advertiser* advertiser{};
Scanner* scanner{};
} // namespace
bool closeBeacon() {
    if (!advertiser && !scanner)
        return reap();
    bool released = true;
    if (advertiser)
        released = stop(*advertiser);
    advertiser = nullptr;
    if (scanner)
        released = stop(*scanner);
    scanner = nullptr;
    return released;
}
int32_t beaconCall(uint32_t op, uint8_t* bytes, uint32_t n) {
    if (op == SC_BEACON_CLOSE) {
        if (n)
            return SC_INVALID;
        return closeBeacon() ? SC_OK : SC_IO;
    }
    if (n != sizeof(sc_beacon))
        return SC_INVALID;
    sc_beacon b;
    std::memcpy(&b, bytes, sizeof(b));
    if (op == SC_BEACON_NEXT) {
        if (!scanner)
            return SC_UNAVAILABLE;
        if (!scanner->read(b))
            return SC_BUSY;
        std::memcpy(bytes, &b, sizeof(b));
        ESP_LOGI("beacon", "received major=%u minor=%u", unsigned(b.major), unsigned(b.minor));
        return SC_OK;
    }
    if (b.reserved)
        return SC_INVALID;
    if (op == SC_BEACON_SCAN) {
        if (scanner || advertiser)
            return SC_BUSY;
        auto next = std::unique_ptr<Scanner>(new (std::nothrow) Scanner(b));
        if (!next)
            return SC_LIMIT;
        auto* candidate = next.get();
        if (!start(std::move(next)))
            return SC_UNAVAILABLE;
        scanner = candidate;
        ESP_LOGI("beacon", "scanning");
        return SC_OK;
    }
    if (op != SC_BEACON_ADVERTISE)
        return SC_INVALID;
    if (scanner)
        return SC_BUSY;
    if (advertiser) {
        if (!advertiser->publish(b))
            return SC_IO;
    } else {
        auto next = std::unique_ptr<Advertiser>(new (std::nothrow) Advertiser(b));
        if (!next)
            return SC_LIMIT;
        auto* candidate = next.get();
        if (!start(std::move(next)))
            return SC_UNAVAILABLE;
        advertiser = candidate;
    }
    ESP_LOGI("beacon", "published major=%u minor=%u", unsigned(b.major), unsigned(b.minor));
    return SC_OK;
}
} // namespace stackchan::ble
#else
namespace stackchan::ble {
int32_t beaconCall(uint32_t op, uint8_t*, uint32_t size) {
    return op == SC_BEACON_CLOSE ? (size ? SC_INVALID : SC_OK) : SC_UNAVAILABLE;
}
bool closeBeacon() {
    return true;
}
} // namespace stackchan::ble
#endif
