#include "stackchan_ble.hpp"
#include "sdkconfig.h"
#if CONFIG_BT_NIMBLE_ENABLED
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include <atomic>
namespace stackchan::ble {
namespace {
class NimblePort {
    StaticSemaphore_t readyStorage_{}, finishedStorage_{};
    SemaphoreHandle_t ready_{}, finished_{};
    std::atomic<Owner*> owner_{};
    std::atomic<bool> synced_{};
    static NimblePort* active_;
    static void sync() {
        auto& self = *active_;
        self.synced_ = self.owner_.load()->synced();
        xSemaphoreGive(self.ready_);
    }
    static void run(void* arg) {
        auto& self = *static_cast<NimblePort*>(arg);
        nimble_port_run();
        xSemaphoreGive(self.finished_);
        vTaskDelete(nullptr);
    }

  public:
    bool init(Owner& owner) {
        if (nimble_port_init() != ESP_OK)
            return false;
        ready_ = xSemaphoreCreateBinaryStatic(&readyStorage_);
        finished_ = xSemaphoreCreateBinaryStatic(&finishedStorage_);
        owner_ = &owner;
        active_ = this;
        synced_ = false;
        ble_hs_cfg.sync_cb = sync;
        return true;
    }
    bool launch() {
        return xTaskCreatePinnedToCore(run, "nimble_host", CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE, this,
                                       configMAX_PRIORITIES - 4, nullptr,
                                       CONFIG_BT_NIMBLE_PINNED_TO_CORE) == pdPASS;
    }
    bool ready() { return xSemaphoreTake(ready_, pdMS_TO_TICKS(5000)) && synced_; }
    bool requestStop() { return nimble_port_stop() == 0; }
    bool join() { return xSemaphoreTake(finished_, pdMS_TO_TICKS(5000)); }
    bool deinit() {
        if (nimble_port_deinit() != ESP_OK)
            return false;
        owner_ = nullptr;
        active_ = nullptr;
        vSemaphoreDelete(ready_);
        vSemaphoreDelete(finished_);
        return true;
    }
};
NimblePort* NimblePort::active_;
NimblePort port;
Lifecycle runtime(port);
} // namespace
bool start(std::unique_ptr<Owner> owner) {
    return runtime.start(std::move(owner));
}
bool stop(Owner& owner) {
    return runtime.stop(owner);
}
bool reap() {
    return runtime.reap();
}
} // namespace stackchan::ble
#else
namespace stackchan::ble {
bool start(std::unique_ptr<Owner>) {
    return false;
}
bool stop(Owner&) {
    return false;
}
bool reap() {
    return true;
}
} // namespace stackchan::ble
#endif
