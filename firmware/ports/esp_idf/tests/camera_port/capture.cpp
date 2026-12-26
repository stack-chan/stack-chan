#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"
#include "img_converters.h"
#include "stackchan_camera.hpp"
#include <board/i2c.hpp>
#include <stackchan/board_bus.hpp>

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>
#include <thread>

namespace {
std::deque<std::array<uint8_t, 2>> pending;
std::array<uint8_t, 640 * 480 * 2> pixels;
camera_fb_t fb{};
int port = 1;
bool running{}, bufferHeld{}, colorbar{};
bool failInit{}, missingTask{}, noSensor{}, lowMemory{}, wrongFormat{}, failJpeg{};
} // namespace

int stackchan::board::internalI2cPort() {
    return port;
}
size_t heap_caps_get_largest_free_block(unsigned) {
    return lowMemory ? 512 : 65536;
}
void* xTaskGetHandle(const char* name) {
    return running && !missingTask && !std::strcmp(name, "cam_task") ? &fb : nullptr;
}
int esp_camera_init(const camera_config_t* config) {
    assert(!running && !bufferHeld);
    assert(config->pin_sccb_sda == -1 && config->sccb_i2c_port == port && port >= 0);
    assert(config->fb_count == 1 && config->pixel_format == PIXFORMAT_RGB565);
    if (failInit)
        return -1;
    running = true;
    fb.width = config->frame_size == FRAMESIZE_QVGA ? 320 : 640;
    fb.height = config->frame_size == FRAMESIZE_QVGA ? 240 : 480;
    fb.len = fb.width * fb.height * 2;
    fb.buf = pixels.data();
    return ESP_OK;
}
int esp_camera_deinit() {
    assert(running && !bufferHeld);
    running = false;
    return ESP_OK;
}
sensor_t* esp_camera_sensor_get() {
    assert(running);
    static sensor_t sensor{[](sensor_t*, int enable) {
        colorbar = enable;
        return 0;
    }};
    return noSensor ? nullptr : &sensor;
}
camera_fb_t* esp_camera_fb_get() {
    assert(running && !bufferHeld);
    std::thread poller([] {
        std::unique_lock bus(stackchan::board::i2cBus(), std::try_to_lock);
        assert(bus.owns_lock());
    });
    poller.join();
    if (pending.empty())
        return nullptr;
    const auto color = pending.front();
    pending.pop_front();
    fb.format = wrongFormat ? PIXFORMAT_GRAYSCALE : PIXFORMAT_RGB565;
    for (size_t i = 0; i < fb.len; i += 2) {
        pixels[i] = color[0];
        pixels[i + 1] = color[1];
    }
    bufferHeld = true;
    return &fb;
}
void esp_camera_fb_return(camera_fb_t* frame) {
    assert(bufferHeld && frame == &fb);
    bufferHeld = false;
}
bool fmt2jpg_cb(uint8_t* data, size_t size, uint16_t width, uint16_t height, pixformat_t format, uint8_t,
                size_t (*append)(void*, size_t, const void*, size_t), void* context) {
    assert(bufferHeld && format == PIXFORMAT_RGB565 && size == size_t(width) * height * 2);
    assert(width == 160 && height == 120 && data[0] == 0xa1 && data[1] == 0xb2);
    const uint8_t bytes[]{0xff, 0xd8, 0xff, 0xd9};
    return append(context, 0, bytes, 2) == 2 && !failJpeg && append(context, 2, bytes + 2, 2) == 2;
}

int main() {
    auto& camera = stackchan::camera::device(true);
    constexpr sc_camera_options options{160, 120, SC_RGB565_LE};
    sc_camera_frame frame{options, 0, 0};

    lowMemory = true;
    assert(camera.start(options) == SC_LIMIT && !running);
    lowMemory = false;
    port = -1;
    assert(camera.start(options) == SC_IO && !running);
    port = 1;
    failInit = true;
    assert(camera.start(options) == SC_IO && !running);
    failInit = false;
    missingTask = true;
    assert(camera.start(options) == SC_IO && !running);
    missingTask = false;

    pending = {{0x13, 0x57}};
    assert(camera.capture(frame) == SC_OK);
    assert(bufferHeld && frame.token && frame.length == 160 * 120 * 2);
    sc_camera_frame busy{options, 0, 0};
    assert(camera.capture(busy) == SC_BUSY);
    assert(camera.start({640, 480, SC_RGB565_BE}) == SC_BUSY);
    std::array<uint8_t, 2> sample{};
    sc_camera_read read{frame.token, 1200, 2};
    assert(camera.read(read, sample.data()) == SC_OK && read.length == sample.size());
    assert((sample == std::array<uint8_t, 2>{0x57, 0x13}));
    assert(camera.release(frame.token) == SC_OK && !bufferHeld);
    assert(camera.read(read, sample.data()) == SC_INVALID);

    pending = {{0x10, 0x11}, {0x20, 0x22}, {0x30, 0x33}};
    assert(camera.capture(frame) == SC_OK);
    read.token = frame.token;
    assert(camera.read(read, sample.data()) == SC_OK);
    assert((sample == std::array<uint8_t, 2>{0x33, 0x30}));
    assert(camera.stop() == SC_OK && !running && !bufferHeld);

    port = 0;
    frame = {options, 0, 0};
    assert(camera.capture(frame) == SC_IO && !frame.token && !bufferHeld);
    assert(camera.stop() == SC_OK && !running);
    wrongFormat = true;
    pending = {{0x42, 0x21}};
    assert(camera.capture(frame) == SC_IO && !bufferHeld);
    wrongFormat = false;
    frame = {{640, 480, SC_RGB565_BE}, 0, 0};
    pending = {{0x42, 0x21}};
    assert(camera.capture(frame) == SC_OK && bufferHeld && fb.width == 640);
    assert(camera.stop() == SC_OK && !running && !bufferHeld);

    assert(camera.testPattern(true) == SC_OK);
    noSensor = true;
    assert(camera.start(options) == SC_IO && !running);
    noSensor = false;
    frame = {options, 0, 0};
    pending = {{0x10, 0x11}, {0x20, 0x22}, {0x40, 0x44}};
    assert(camera.capture(frame) == SC_OK && colorbar);
    read.token = frame.token;
    assert(camera.read(read, sample.data()) == SC_OK);
    assert((sample == std::array<uint8_t, 2>{0x44, 0x40}));
    assert(camera.stop() == SC_OK && !colorbar && !running && !bufferHeld);

    frame = {{160, 120, SC_CAMERA_JPEG}, 0, 0};
    failJpeg = true;
    pending = {{0xa1, 0xb2}};
    assert(camera.capture(frame) == SC_IO && !bufferHeld);
    failJpeg = false;
    pending = {{0x10, 0x11}, {0x20, 0x22}, {0xa1, 0xb2}};
    assert(camera.capture(frame) == SC_OK && !bufferHeld && frame.length == 4);
    read = {frame.token, 1, 2};
    assert(camera.read(read, sample.data()) == SC_OK);
    assert((sample == std::array<uint8_t, 2>{0xd8, 0xff}));
    assert(camera.stop() == SC_OK && !running);

    std::puts("PASS borrowed SCCB bus, startup failures, RGB565 ownership, restart, colorbar and JPEG");
}
