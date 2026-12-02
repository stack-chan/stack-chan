#include "stackchan_nus.hpp"
#include "sdkconfig.h"
#if CONFIG_BT_NIMBLE_ENABLED
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "stackchan_ble.hpp"
#include <atomic>
#include <cstring>
#include <mutex>
#include <new>
namespace stackchan::ble {
namespace {
const ble_uuid128_t nus = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                           0xb5, 0x01, 0x00, 0x40, 0x6e);
const ble_uuid128_t rxId = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                            0xb5, 0x02, 0x00, 0x40, 0x6e);
const ble_uuid128_t txId = BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3, 0xa3,
                                            0xb5, 0x03, 0x00, 0x40, 0x6e);

const ble_uuid128_t stkService = BLE_UUID128_INIT(0xec, 0x43, 0xcc, 0xdd, 0x66, 0x6f, 0x56, 0x98, 0xe3, 0x4f,
                                                  0x09, 0xbb, 0x2b, 0x93, 0x0f, 0x45);
const ble_uuid128_t stkWrite = BLE_UUID128_INIT(0x57, 0x5c, 0x58, 0x27, 0xdb, 0x42, 0x17, 0xaa, 0xd9, 0x45,
                                                0xaa, 0x26, 0x92, 0xc1, 0xab, 0xa2);
struct Profile {
    const char* name;
    const ble_uuid128_t& service;
    const ble_uuid128_t& rx;
    bool notify;
};
constexpr Profile uartProfile{"STK", nus, rxId, true}, poseProfile{"stk", stkService, stkWrite, false};
std::mutex listenerLock, handleLock;
Listener* activeListener{};
uint32_t epochCounter{};
class Nus final : public Owner {
  public:
    explicit Nus(const Profile& service) : profile(service) {}
    const Profile& profile;
    ble_gatt_chr_def chars_[3]{};
    ble_gatt_svc_def services_[2]{};
    uint8_t addrType_{};
    uint16_t txHandle_{}, connection{BLE_HS_CONN_HANDLE_NONE};
    bool subscribed{};
    uint32_t generation{};
    std::mutex lock;
    std::atomic<bool> open{};
    static int access(uint16_t conn, uint16_t, ble_gatt_access_ctxt* context, void* arg) {
        auto& self = *static_cast<Nus*>(arg);
        if (context->op == BLE_GATT_ACCESS_OP_READ_CHR)
            return 0;
        if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR ||
            ble_uuid_cmp(context->chr->uuid, &self.profile.rx.u))
            return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
        {
            std::lock_guard guard(self.lock);
            if (!self.open || conn != self.connection)
                return BLE_ATT_ERR_UNLIKELY;
        }
        uint8_t data[BLE_ATT_ATTR_MAX_LEN];
        uint16_t len{};
        if (ble_hs_mbuf_to_flat(context->om, data, sizeof(data), &len))
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        std::lock_guard guard(listenerLock);
        bool accepted = self.open && activeListener && activeListener->receive(data, len);
        explicit_bzero(data, len);
        return accepted ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    static int gap(ble_gap_event* ev, void* arg) {
        auto& n = *static_cast<Nus*>(arg);
        if (!n.open)
            return 0;
        if (ev->type == BLE_GAP_EVENT_CONNECT && ev->connect.status) {
            n.advertise();
            return 0;
        }
        if (ev->type == BLE_GAP_EVENT_CONNECT || ev->type == BLE_GAP_EVENT_DISCONNECT ||
            (ev->type == BLE_GAP_EVENT_SUBSCRIBE && ev->subscribe.attr_handle == n.txHandle_)) {
            bool subscribed = false;
            bool connected = false;
            uint32_t epoch;
            {
                std::lock_guard guard(n.lock);
                if (ev->type == BLE_GAP_EVENT_CONNECT)
                    n.connection = ev->connect.conn_handle;
                else if (ev->type == BLE_GAP_EVENT_DISCONNECT)
                    n.connection = BLE_HS_CONN_HANDLE_NONE;
                connected = n.connection != BLE_HS_CONN_HANDLE_NONE;
                subscribed = connected && ev->type == BLE_GAP_EVENT_SUBSCRIBE && ev->subscribe.cur_notify;
                n.subscribed = subscribed;
                epoch = n.generation = ++epochCounter;
            }
            {
                std::lock_guard guard(listenerLock);
                if (n.open && activeListener)
                    activeListener->state(connected, subscribed, epoch);
            }
            if (!connected && n.open)
                n.advertise();
        }
        return 0;
    }
    bool advertise() {
        ble_hs_adv_fields fields{};
        fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
        fields.name = reinterpret_cast<const uint8_t*>(profile.name);
        fields.name_len = std::strlen(profile.name);
        fields.name_is_complete = 1;
        fields.uuids128 = &profile.service;
        fields.num_uuids128 = 1;
        fields.uuids128_is_complete = 1;
        ble_gap_adv_params params{};
        params.conn_mode = BLE_GAP_CONN_MODE_UND;
        params.disc_mode = BLE_GAP_DISC_MODE_GEN;
        return !ble_gap_adv_set_fields(&fields) &&
               !ble_gap_adv_start(addrType_, nullptr, BLE_HS_FOREVER, &params, gap, this);
    }
    bool configure() override {
        ble_svc_gap_init();
        ble_svc_gatt_init();
        chars_[0].uuid = &profile.rx.u;
        chars_[0].access_cb = access;
        chars_[0].arg = this;
        chars_[0].flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP;
        chars_[1].uuid = profile.notify ? &txId.u : nullptr;
        chars_[1].access_cb = access;
        chars_[1].arg = this;
        chars_[1].flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ;
        chars_[1].val_handle = &txHandle_;
        services_[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
        services_[0].uuid = &profile.service.u;
        services_[0].characteristics = chars_;
        return !ble_svc_gap_device_name_set(profile.name) && !ble_gatts_count_cfg(services_) &&
               !ble_gatts_add_svcs(services_);
    }
    bool synced() override { return !ble_hs_id_infer_auto(0, &addrType_) && advertise(); }
};
Nus* server{};
} // namespace
static bool openProfile(Listener& listener, const Profile& profile) {
    if (!reap())
        return false;
    auto next = std::unique_ptr<Nus>(new (std::nothrow) Nus(profile));
    if (!next)
        return false;
    {
        std::lock_guard guard(listenerLock);
        if (activeListener)
            return false;
        activeListener = &listener;
    }
    auto* candidate = next.get();
    candidate->open = true;
    if (!start(std::move(next))) {
        std::lock_guard guard(listenerLock);
        activeListener = nullptr;
        return false;
    }
    std::lock_guard guard(handleLock);
    server = candidate;
    return true;
}
bool openNus(Listener& listener) {
    return openProfile(listener, uartProfile);
}
bool openStk(Listener& listener) {
    return openProfile(listener, poseProfile);
}
void closeNus(Listener& listener) {
    {
        std::lock_guard guard(listenerLock);
        if (activeListener != &listener)
            return;
        activeListener = nullptr;
    }
    Nus* previous;
    {
        std::lock_guard guard(handleLock);
        previous = server;
        server = nullptr;
    }
    if (previous) {
        previous->open = false;
        stop(*previous);
    }
}
bool notifyNus(uint32_t epoch, const uint8_t* data, uint16_t len, bool requireAuthenticated) {
    std::lock_guard handle(handleLock);
    if (!server)
        return false;
    std::lock_guard guard(server->lock);
    if (!server->open || !server->subscribed || epoch != server->generation ||
        len > ble_att_mtu(server->connection) - 3)
        return false;
    if (requireAuthenticated) {
        ble_gap_conn_desc desc{};
        if (ble_gap_conn_find(server->connection, &desc) || !desc.sec_state.encrypted || !desc.sec_state.authenticated)
            return false;
    }
    auto* packet = ble_hs_mbuf_from_flat(data, len);
    return packet && !ble_gatts_notify_custom(server->connection, server->txHandle_, packet);
}
} // namespace stackchan::ble
#else
namespace stackchan::ble {
bool openNus(Listener&) {
    return false;
}
bool openStk(Listener&) {
    return false;
}
void closeNus(Listener&) {
}
bool notifyNus(uint32_t, const uint8_t*, uint16_t, bool) {
    return false;
}
} // namespace stackchan::ble
#endif
