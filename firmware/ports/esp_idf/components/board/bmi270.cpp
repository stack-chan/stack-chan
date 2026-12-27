#include "board/board.hpp"
#include "board/i2c.hpp"
#include "devices.hpp"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stackchan::board {
namespace {
constexpr uint8_t bmi270 = 0x69; // 0x68 is the Si12T on this board.

// Bosch BMI270 datasheet, BST-BMI270-DS000, sections 3 and 4.4.
bool loadConfiguration() {
    static constexpr uint8_t image[]{
#include "bmi270_config.inc"
    };
    constexpr size_t chunk = 32;
    static_assert(sizeof(image) == 8192 && sizeof(image) % chunk == 0);
    if (!writeRegister8(bmi270, 0x59, 0))
        return false;
    for (size_t offset = 0; offset < sizeof(image); offset += chunk) {
        // INIT_ADDR stores a word offset split across a low nibble and a high byte.
        const uint8_t address[]{uint8_t((offset >> 1) & 0x0f), uint8_t(offset >> 5)};
        if (!writeRegister(bmi270, 0x5b, address, sizeof(address)) ||
            !writeRegister(bmi270, 0x5e, image + offset, chunk))
            return false;
    }
    if (!writeRegister8(bmi270, 0x59, 1))
        return false;
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
    uint8_t status;
    return readRegister(bmi270, 0x21, &status, 1) && (status & 0x0f) == 1;
}
} // namespace

bool beginBmi270() {
    uint8_t id;
    if (!readRegister(bmi270, 0x00, &id, 1) || id != 0x24 || !writeRegister8(bmi270, 0x7e, 0xb6))
        return false;
    vTaskDelay(pdMS_TO_TICKS(2) + 1); // soft reset
    if (!writeRegister8(bmi270, 0x7c, 0))
        return false;
    vTaskDelay(pdMS_TO_TICKS(1) + 1); // allow at least 450 µs to exit advanced power save
    return loadConfiguration() &&
           writeRegister8(bmi270, 0x40, 0xa8) && // 100 Hz, normal averaging, performance mode
           writeRegister8(bmi270, 0x41, 0x02) && // ±8 g
           writeRegister8(bmi270, 0x7d, 0x04);   // accelerometer only
}

std::optional<Acceleration> Board::acceleration() const {
    uint8_t status, raw[6];
    if (!imu_ || !readRegister(bmi270, 0x03, &status, 1) || !(status & 0x80) ||
        !readRegister(bmi270, 0x0c, raw, sizeof(raw)))
        return {};
    const auto axis = [&](unsigned offset) {
        const auto value = int16_t(raw[offset] | (raw[offset + 1] << 8));
        return value * (9.80665f / 4096);
    };
    return Acceleration{axis(4), axis(0), axis(2)}; // sensor Z, X, Y
}
} // namespace stackchan::board
