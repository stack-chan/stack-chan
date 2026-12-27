#include <LovyanHAL.hpp>
#include <board/cores3.hpp>
#include <board/i2c.hpp>
#include <driver/i2c_master.h>
#include <esp_log.h>
#include <lhal/v2/boards/m5stack/esp32s3/cores3.hpp>

namespace stackchan::board {
namespace {
namespace hal = lhal::v2;
namespace i2c = hal::i2c;
i2c::NativeMasterBus controller{nullptr};
i2c::BusHandle internal;
hal::boards::m5stack::CoreS3 core;

bool beginInternalBus() {
    if (internal)
        return true;
    i2c_master_bus_config_t config{};
    config.i2c_port = I2C_NUM_0;
    config.sda_io_num = GPIO_NUM_12;
    config.scl_io_num = GPIO_NUM_11;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;
    if (i2c_new_master_bus(&config, &controller.value) != ESP_OK)
        return false;

    // SCCB keeps a device attached while the camera runs. The HAL must not delete this bus on NACK.
    auto bus = hal::DefaultHal.I2C.acquire(i2c::BusConfig{}.setPinSda(12).setPinScl(11),
                                           hal::native::borrowed(controller));
    if (!bus.has_value()) {
        i2c_del_master_bus(controller.value);
        controller.value = nullptr;
        return false;
    }
    internal = *bus;
    return true;
}

bool prepareSd(hal::spi::BusHandle bus) {
    auto lcd = hal::DefaultHal.Gpio.tryGetPin(3);
    auto sd = hal::DefaultHal.Gpio.tryGetPin(4);
    if (!lcd.has_value() || !sd.has_value() || !lcd->setMode(hal::types::gpio_mode_t::Output).has_value() ||
        !sd->setMode(hal::types::gpio_mode_t::Output).has_value())
        return false;
    lcd->write(true);
    sd->write(true);

    // Enter SPI mode before the display starts driving the card's MISO pin as D/C.
    constexpr uint8_t clocks[] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    constexpr uint8_t cmd0[] = {0x40, 0, 0, 0, 0, 0x95};
    hal::spi::MasterAccessor spi{bus, hal::spi::MasterAccessConfig{}.setFreq(400'000)};
    if (!spi.beginAccess().has_value())
        return false;
    auto send = [&spi](const uint8_t* data, size_t size) {
        auto sent = spi.write(data, size);
        return sent.has_value() && *sent == size;
    };
    bool ok = spi.getBus().backendKind() == hal::types::BackendKind::Hardware &&
              spi.getBus().controllerId() == 0 && send(clocks, sizeof(clocks));
    if (ok) {
        sd->write(false);
        ok = send(cmd0, sizeof(cmd0)) && send(clocks, sizeof(clocks));
        sd->write(true);
        ok = send(clocks, 1) && ok;
    }
    return spi.endAccess().has_value() && ok;
}

i2c::BusHandle grove() {
    // Only M5Base may use this port. Takao uses the same pins for its UART.
    static i2c::BusHandle bus;
    if (!bus) {
        auto result = hal::DefaultHal.I2C.acquire(i2c::BusConfig{}.setPinSda(2).setPinScl(1));
        if (result.has_value())
            bus = *result;
    }
    return bus;
}

i2c::MasterAccessor device(i2c::BusHandle bus, uint8_t address, uint32_t hz) {
    return {bus, i2c::MasterAccessConfig{}.setAddress(address).setFreq(hz)};
}
} // namespace

bool beginCoreS3() {
    if (!hal::DefaultHal.begin().has_value() || !beginInternalBus()) {
        ESP_LOGE("board", "CoreS3 I2C initialization failed");
        return false;
    }
    if (!core.begin(hal::DefaultHal, internal, prepareSd) ||
        core.panelState() != hal::boards::SlotState::Ready) {
        ESP_LOGE("board", "CoreS3 initialization failed: %s", core.lastError());
        return false;
    }
    if (!core.touchCount())
        ESP_LOGW("board", "Touch unavailable: %s", core.lastError());

    return true;
}

lhal_if::v2::DisplayHandle display() {
    return core.display(0);
}

void readTouch(TouchFrame& frame) {
    lhal_if_v2_touch_point_t points[2]{};
    lhal_if_v2_touch_frame_t sample{};
    auto touch = core.touchForDisplay(0);
    if (!touch.valid() || touch.read(points, 2, sample) != LHAL_IF_V2_OK)
        return;
    frame = {};
    for (unsigned i = 0; i < sample.count; ++i) {
        if (lhal_if::v2::isTouchContact(points[i]))
            frame.points[frame.count++] = {points[i].x, points[i].y};
    }
}

int internalI2cPort() {
    return internal ? I2C_NUM_0 : -1;
}

bool readRegister(uint8_t address, uint8_t reg, uint8_t* data, size_t length, uint32_t hz) {
    auto result = device(internal, address, hz).readRegister(reg, data, length);
    return result.has_value() && *result == length;
}

bool writeRegister(uint8_t address, uint8_t reg, const uint8_t* data, size_t length, uint32_t hz) {
    auto target = device(internal, address, hz);
    if (!length) {
        auto result = target.write(&reg, 1);
        return result.has_value() && *result == 1;
    }
    auto result = target.writeRegister(reg, data, length);
    return result.has_value() && *result == length;
}

bool writeRegister8(uint8_t address, uint8_t reg, uint8_t value, uint32_t hz) {
    return writeRegister(address, reg, &value, 1, hz);
}

bool groveRead(uint8_t address, uint8_t* data, size_t length) {
    auto result = device(grove(), address, 400000).read(data, length);
    return result.has_value() && *result == length;
}

bool groveWrite(uint8_t address, const uint8_t* data, size_t length) {
    auto result = device(grove(), address, 400000).write(data, length);
    return result.has_value() && *result == length;
}
} // namespace stackchan::board
