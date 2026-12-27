#include "cores3_lcd.hpp"
#include "stackchan/board_bus.hpp"
#include <board/cores3.hpp>
#include <cstdlib>
#include <esp_log.h>
#include <lhal/v2/hal/display/strip_session.hpp>

namespace stackchan::lcd {
namespace {
using namespace lhal::v2::display;

StripSession& session() {
    static StripSession strips{board::display(), StripSessionConfig{10, 3}};
    return strips;
}

void check(lhal_if_v2_status_t status) {
    if (status != LHAL_IF_V2_OK) {
        ESP_LOGE("lcd", "LovyanHAL transfer failed (%d)", int(status));
        std::abort();
    }
}
} // namespace

void begin() {
    auto& strips = session();
    check(strips.lastError());
    ESP_LOGI("lcd", "LovyanHAL CoreS3 RGB565 %s",
             strips.mode() == StripSession::Mode::SpiPipeline ? "SPI pipeline" : "writeRect");
}

Frame::Frame() : bus_(board::spiBus(), std::defer_lock) {
}

Frame::~Frame() {
    finish();
}

void Frame::write(expression::Surface band) {
    if (!bus_.owns_lock())
        bus_.lock();
    auto& strips = session();
    check(strips.beginFrame(
        {uint16_t(band.originX), uint16_t(band.originY), uint16_t(band.width), uint16_t(band.height)}));
    while (auto strip = strips.borrow()) {
        auto* dst = static_cast<uint16_t*>(strip.data());
        for (int row = 0; row < strip.height(); ++row) {
            const auto* src = band.pixels + (strip.y() - band.originY + row) * band.stride;
            for (int x = 0; x < band.width; ++x)
                *dst++ = __builtin_bswap16(src[x]);
        }
        check(strip.commit());
    }
    check(strips.endFrame());
}

void Frame::finish() {
    if (!bus_.owns_lock())
        return;
    check(session().finish());
    bus_.unlock();
}
} // namespace stackchan::lcd
