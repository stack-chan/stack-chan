#include "stackchan_rfid.hpp"
#include "../../../stackchan-idf/sdk/include/stackchan/mod_abi.h"
#include "../../drivers/rfid/st25r3916.hpp"
#include "../../drivers/rfid/type2.hpp"
#include "stackchan/board_bus.hpp"
#include "stackchan_units.hpp"
#include <M5Unified.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>
namespace stackchan::rfid {
namespace {
class InternalBus final : public RadioBus {
  public:
    bool write(uint8_t prefix, const uint8_t* bytes, size_t size) override {
        std::lock_guard lock(board::peripheralBus());
        if (!M5.In_I2C.start(0x50, false, 400000))
            return false;
        bool sent = M5.In_I2C.write(prefix) && (!size || M5.In_I2C.write(bytes, size));
        return M5.In_I2C.stop() && sent;
    }
    bool read(uint8_t prefix, uint8_t* bytes, size_t size) override {
        std::lock_guard lock(board::peripheralBus());
        return M5.In_I2C.readRegister(0x50, prefix, bytes, size, 400000);
    }
    void delay(unsigned ms) override { vTaskDelay(std::max<TickType_t>(1, pdMS_TO_TICKS(ms))); }
    int64_t now() override { return esp_timer_get_time() / 1000; }
} bus;
ST25R3916 chip(bus);
bool opened;
unsigned samples;
} // namespace
void close() {
    if (opened && chip.close()) {
        opened = false;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        ESP_LOGI("rfid", "stopped samples=%u", samples);
#endif
    }
}
int32_t operation(uint32_t op, uint8_t* data, uint32_t size) {
    if (op == SC_RFID_CLOSE) {
        if (size)
            return SC_INVALID;
        close();
        return opened ? SC_IO : SC_OK;
    }
    if (op == SC_RFID_AVAILABLE) {
        if (size != sizeof(uint32_t))
            return SC_INVALID;
        uint32_t present = unit::coreS3Base();
        std::memcpy(data, &present, sizeof(present));
        return SC_OK;
    }
    if (!unit::coreS3Base())
        return SC_UNAVAILABLE;
    if (op == SC_RFID_OPEN) {
        if (size)
            return SC_INVALID;
        if (opened)
            return SC_BUSY;
        opened = chip.open();
        samples = 0;
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        ESP_LOGI("rfid", "reader ready=%d", int(opened));
#endif
        return opened ? SC_OK : SC_UNAVAILABLE;
    }
    if (!opened)
        return SC_UNAVAILABLE;
    if (op == SC_RFID_CARD) {
        sc_rfid_card card{};
        if (size != sizeof(card))
            return SC_INVALID;
        if (!chip.activate(card))
            return SC_IO;
        ++samples;
        if (card.length)
            chip.halt();
        std::memcpy(data, &card, sizeof(card));
        return SC_OK;
    }
    sc_rfid_card expected{};
    if (op == SC_RFID_READ_NDEF ? size != sizeof(sc_rfid_ndef)
                                : op != SC_RFID_WRITE_TEST_URI || size != sizeof(expected))
        return SC_INVALID;
    std::memcpy(&expected, data, sizeof(expected));
    if (expected.sak || !expected.length || expected.length > sizeof(expected.uid))
        return SC_INVALID;
    sc_rfid_card actual{};
    if (!chip.activate(actual))
        return SC_IO;
    if (!actual.length)
        return SC_UNAVAILABLE;
    bool matched = same(expected, actual);
    bool ok = false;
    if (matched && op == SC_RFID_WRITE_TEST_URI)
        ok = writeTestUri(chip);
    if (matched && op == SC_RFID_READ_NDEF) {
        sc_rfid_ndef result{actual, SC_NDEF_EMPTY, 0, {}};
        ok = readNdef(chip, result);
        if (ok)
            std::memcpy(data, &result, sizeof(result));
    }
    chip.halt();
    return !matched ? SC_UNAVAILABLE : ok ? SC_OK : SC_IO;
}
} // namespace stackchan::rfid
