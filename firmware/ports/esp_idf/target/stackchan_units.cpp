#include "stackchan_units.hpp"
#include "sht3x_protocol.hpp"
#include "stackchan/board_bus.hpp"
#include "stackchan/mod_abi.h"
#include <board/i2c.hpp>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mutex>

namespace stackchan::unit {
namespace {
bool enabled;
class GroveBus {
  public:
    bool write(uint8_t address, const uint8_t* bytes, size_t length) {
        std::lock_guard lock(board::i2cBus());
        return board::groveWrite(address, bytes, length);
    }
    bool read(uint8_t address, uint8_t* bytes, size_t length) {
        std::lock_guard lock(board::i2cBus());
        return board::groveRead(address, bytes, length);
    }
} grove;
}
bool coreS3Base() {
    return enabled;
}
void configure(bool coreS3Base) {enabled=coreS3Base;}
int32_t sampleTemperature(void* data,uint32_t size) {
    if(size!=sizeof(sc_sht3x_sample)) return SC_INVALID;
    if(!enabled) return SC_UNAVAILABLE;
    sc_sht3x_sample result{};
    if(!sampleSht(grove,[](unsigned ms){vTaskDelay(pdMS_TO_TICKS(ms)+1);},result)) return SC_UNAVAILABLE;
    std::memcpy(data,&result,sizeof(result));return SC_OK;
}
}
