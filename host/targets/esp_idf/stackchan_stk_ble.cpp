#include "stackchan_stk_ble.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../../stackchan-idf/sdk/include/stackchan/stk_ble_abi.h"
#include "stackchan_nus.hpp"
#include <cstring>
#include <mutex>
namespace stackchan::ble {
namespace {
class PoseReceiver final : public Listener {
  public:
    std::mutex lock;
    sc_stk_sample latest{};
    bool opened{};
    bool receive(const uint8_t* data, uint16_t size) override {
        std::lock_guard guard(lock);
        if (!latest.connection || size == 0 || size >= sizeof(latest.json) || std::memchr(data, 0, size))
            return false;
        std::memcpy(latest.json, data, size);
        latest.json[size] = 0;
        latest.length = size;
        ++latest.revision;
        return true;
    }
    void state(bool connected, bool, uint32_t epoch) override {
        std::lock_guard guard(lock);
        latest = {};
        latest.connection = connected ? epoch : 0;
    }
} pose;
} // namespace
void closeStk() {
    if (pose.opened)
        closeNus(pose);
    pose.opened = false;
    pose.latest = {};
}
int32_t stkCall(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_STK_BLE_OPEN && !size) {
        if (pose.opened)
            return SC_BUSY;
        pose.opened = openStk(pose);
        return pose.opened ? SC_OK : SC_UNAVAILABLE;
    }
    if (op == SC_STK_BLE_CLOSE && !size) {
        closeStk();
        return SC_OK;
    }
    if (op == SC_STK_BLE_READ && size == sizeof(sc_stk_sample)) {
        if (!pose.opened)
            return SC_UNAVAILABLE;
        std::lock_guard guard(pose.lock);
        std::memcpy(data, &pose.latest, size);
        return SC_OK;
    }
    return SC_INVALID;
}
} // namespace stackchan::ble
