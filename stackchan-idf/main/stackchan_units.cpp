#include "stackchan_units.hpp"
#include "sht3x_protocol.hpp"
#include "../sdk/include/stackchan/mod_abi.h"
#include "stackchan/board_bus.hpp"
#include <M5Unified.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>
#include <mutex>

namespace stackchan::unit {
namespace {
bool enabled;
class GroveBus {
    bool ready_{};
public:
    bool write(uint8_t address,const uint8_t* bytes,size_t length) {
        std::lock_guard lock(board::peripheralBus());
        if(!ready_) ready_=M5.Ex_I2C.isEnabled() && M5.Ex_I2C.begin();
        if(!ready_ || !M5.Ex_I2C.start(address,false,400000)) return false;
        bool sent=M5.Ex_I2C.write(bytes,length);
        return M5.Ex_I2C.stop() && sent;
    }
    bool read(uint8_t address,uint8_t* bytes,size_t length) {
        std::lock_guard lock(board::peripheralBus());
        if(!ready_ || !M5.Ex_I2C.start(address,true,400000)) return false;
        bool received=M5.Ex_I2C.read(bytes,length,true);
        return M5.Ex_I2C.stop() && received;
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
