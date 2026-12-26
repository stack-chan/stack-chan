// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#include "board/camera_gc0308.hpp"

#include <sdkconfig.h>
#include <utility>

#if CONFIG_STACKCHAN_CAMERA_ENABLED
#include "board/i2c.hpp"
#include <esp_camera.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#if !CONFIG_SCCB_HARDWARE_I2C_DRIVER_NEW
#error "CoreS3 camera requires the new SCCB I2C driver to share the board controller"
#endif
#endif

namespace stackchan::board {
CameraFrame::CameraFrame(CameraFrame&& other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)), data_(other.data_), size_(other.size_),
      width_(other.width_), height_(other.height_) {
}

CameraFrame::~CameraFrame() {
#if CONFIG_STACKCHAN_CAMERA_ENABLED
    if (handle_)
        esp_camera_fb_return(static_cast<camera_fb_t*>(handle_));
#endif
}

CameraGc0308::~CameraGc0308() {
    (void)end();
}

#if CONFIG_STACKCHAN_CAMERA_ENABLED
tl::expected<void, CameraError> CameraGc0308::begin(CameraFrameSize size) {
    if (initialised())
        return {};
    // The DMA descriptors and bounce buffer require a contiguous internal RAM allocation.
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < 6 * 1024)
        return tl::unexpected{CameraError::LowMemory};
    const auto port = internalI2cPort();
    if (port < 0)
        return tl::unexpected{CameraError::DriverInit};

    camera_config_t config{};
    config.pin_pwdn = -1;
    config.pin_reset = -1;
    config.pin_xclk = -1; // on-board oscillator
    // esp32-camera uses SCCB_Use_Port when SDA is -1. It will remove only its own
    // device handles at shutdown, leaving the CoreS3 I2C controller running.
    config.pin_sccb_sda = -1;
    config.pin_sccb_scl = -1;
    config.sccb_i2c_port = port;
    config.pin_d7 = CONFIG_STACKCHAN_CAMERA_PIN_D7;
    config.pin_d6 = CONFIG_STACKCHAN_CAMERA_PIN_D6;
    config.pin_d5 = CONFIG_STACKCHAN_CAMERA_PIN_D5;
    config.pin_d4 = CONFIG_STACKCHAN_CAMERA_PIN_D4;
    config.pin_d3 = CONFIG_STACKCHAN_CAMERA_PIN_D3;
    config.pin_d2 = CONFIG_STACKCHAN_CAMERA_PIN_D2;
    config.pin_d1 = CONFIG_STACKCHAN_CAMERA_PIN_D1;
    config.pin_d0 = CONFIG_STACKCHAN_CAMERA_PIN_D0;
    config.pin_vsync = CONFIG_STACKCHAN_CAMERA_PIN_VSYNC;
    config.pin_href = CONFIG_STACKCHAN_CAMERA_PIN_HREF;
    config.pin_pclk = CONFIG_STACKCHAN_CAMERA_PIN_PCLK;
    config.xclk_freq_hz = 20'000'000;
    config.ledc_timer = LEDC_TIMER_0;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.pixel_format = PIXFORMAT_RGB565;
    config.frame_size = size == CameraFrameSize::Vga ? FRAMESIZE_VGA : FRAMESIZE_QVGA;
    config.fb_count = 1;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_LATEST;

    const auto error = esp_camera_init(&config);
    if (error != ESP_OK) {
        ESP_LOGE("camera", "esp_camera_init failed (%d)", int(error));
        return tl::unexpected{CameraError::DriverInit};
    }
    // esp32-camera 2.2.0 does not check the frame task's stack allocation.
    if (!xTaskGetHandle("cam_task")) {
        (void)esp_camera_deinit();
        return tl::unexpected{CameraError::DriverInit};
    }
    width_ = size == CameraFrameSize::Vga ? 640 : 320;
    height_ = size == CameraFrameSize::Vga ? 480 : 240;
    return {};
}

tl::expected<void, CameraError> CameraGc0308::end() {
    if (initialised()) {
        width_ = height_ = 0;
        if (esp_camera_deinit() != ESP_OK)
            return tl::unexpected{CameraError::DriverDeinit};
    }
    return {};
}

tl::expected<CameraFrame, CameraError> CameraGc0308::capture() {
    if (!initialised())
        return tl::unexpected{CameraError::NotInitialised};
    auto* frame = esp_camera_fb_get();
    if (!frame)
        return tl::unexpected{CameraError::CaptureFailed};
    if (frame->format != PIXFORMAT_RGB565 || frame->width != width_ || frame->height != height_) {
        esp_camera_fb_return(frame);
        return tl::unexpected{CameraError::WrongPixelFormat};
    }
    return CameraFrame(frame, frame->buf, frame->len, frame->width, frame->height);
}

tl::expected<void, CameraError> CameraGc0308::set_colorbar(bool enable) {
    if (!initialised())
        return tl::unexpected{CameraError::NotInitialised};
    auto* sensor = esp_camera_sensor_get();
    if (!sensor || !sensor->set_colorbar || sensor->set_colorbar(sensor, enable ? 1 : 0) != 0)
        return tl::unexpected{CameraError::SensorAccess};
    return {};
}
#else
tl::expected<void, CameraError> CameraGc0308::begin(CameraFrameSize) {
    return tl::unexpected{CameraError::NotSupported};
}
tl::expected<void, CameraError> CameraGc0308::end() {
    return {};
}
tl::expected<CameraFrame, CameraError> CameraGc0308::capture() {
    return tl::unexpected{CameraError::NotSupported};
}
tl::expected<void, CameraError> CameraGc0308::set_colorbar(bool) {
    return tl::unexpected{CameraError::NotSupported};
}
#endif
} // namespace stackchan::board
