#include "cores3_lcd.hpp"
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_lcd_io_spi.h>
#include <esp_lcd_panel_commands.h>
#include <esp_lcd_panel_interface.h>
#include <esp_lcd_panel_io.h>
#include <esp_log.h>
#include <esp_rom_gpio.h>
#include <lhal/v2/variants/frameworks/espidf/hal/display/esp_lcd_display.hpp>
#include <soc/gpio_sig_map.h>

namespace stackchan::lcd {
namespace {
namespace hal = lhal::v2::variants::frameworks::espidf::display;
hal::EspLcdDisplay display;
esp_lcd_panel_io_handle_t io;
esp_lcd_panel_t panel{};

esp_err_t window(int command, int first, int end) {
    const uint8_t range[] = {uint8_t(first >> 8), uint8_t(first), uint8_t((end - 1) >> 8), uint8_t(end - 1)};
    return esp_lcd_panel_io_tx_param(io, command, range, sizeof(range));
}

// M5Unified has already set up the ILI9342 in landscape RGB565 mode.
esp_err_t drawBitmap(esp_lcd_panel_t*, int x, int y, int endX, int endY, const void* data) {
    ESP_ERROR_CHECK(window(LCD_CMD_CASET, x, endX));
    ESP_ERROR_CHECK(window(LCD_CMD_RASET, y, endY));
    const size_t bytes = (endX - x) * (endY - y) * sizeof(uint16_t);
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_color(io, LCD_CMD_RAMWR, data, bytes));
    // A commandless parameter transaction drains queued DMA before the strip is reused.
    return esp_lcd_panel_io_tx_param(io, -1, nullptr, 0);
}

void swapBytes(expression::Surface band) {
    for (int y = 0; y < band.height; ++y) {
        auto* row = band.pixels + y * band.stride;
        for (int x = 0; x < band.width; ++x)
            row[x] = __builtin_bswap16(row[x]);
    }
}
} // namespace

void begin() {
    // Attach to the board's SPI2 bus. GPIO35 doubles as SD MISO under the same lock.
    esp_lcd_panel_io_spi_config_t config{};
    config.cs_gpio_num = GPIO_NUM_3;
    config.dc_gpio_num = GPIO_NUM_35;
    config.pclk_hz = 40000000;
    config.lcd_cmd_bits = 8;
    config.lcd_param_bits = 8;
    config.trans_queue_depth = 5;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &config, &io));
    esp_rom_gpio_connect_out_signal(GPIO_NUM_35, SIG_GPIO_OUT_IDX, false, false);
    panel.draw_bitmap = drawBitmap;
    const hal::EspLcdDisplayConfig lcd(&panel, 320, 240, lhal_if_v2_pixel_format_rgb565_be());
    ESP_ERROR_CHECK(display.begin(lcd) == LHAL_IF_V2_OK ? ESP_OK : ESP_FAIL);
    ESP_LOGI("lcd", "LovyanHAL v2 ILI9342 RGB565 on SPI2");
}

void write(expression::Surface band) {
    swapBytes(band);
    const lhal_if::v2::ImageConstView image(band.pixels, lhal_if_v2_pixel_format_rgb565_be(), band.width,
                                            band.height, band.stride * sizeof(uint16_t));
    const auto status = display.handle().writeRect(band.originX, band.originY, image);
    swapBytes(band);
    ESP_ERROR_CHECK(status == LHAL_IF_V2_OK ? ESP_OK : ESP_FAIL);
}
} // namespace stackchan::lcd
