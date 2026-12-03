#include "M5Unified.h"
#include "stackchan_camera.hpp"
#include <board/camera_gc0308.hpp>

#include <array>
#include <cassert>
#include <cstdio>
#include <deque>

namespace {
std::deque<std::array<std::uint8_t, 2>> pending;
std::array<std::uint8_t, 640 * 480 * 2> pixels;
bool bufferHeld = false;
bool busReady = true;
bool colorbar = false;
} // namespace

bool m5::I2c::begin() {
    busReady = true;
    return true;
}

namespace stackchan::board {

CameraFrame::CameraFrame(CameraFrame&& other) noexcept
    : fb_handle_{other.fb_handle_}, data_{other.data_}, size_{other.size_}, width_{other.width_},
      height_{other.height_} {
    other.fb_handle_ = nullptr;
}

CameraFrame::~CameraFrame() {
    if (fb_handle_) {
        assert(bufferHeld);
        bufferHeld = false;
    }
}

CameraGc0308::~CameraGc0308() {
    assert(!initialised_);
}

tl::expected<void, CameraError> CameraGc0308::begin(CameraPixelFormat format, CameraFrameSize size) {
    assert(!initialised_ && busReady);
    assert(format == CameraPixelFormat::Rgb565);
    busReady = false;
    initialised_ = true;
    expected_w_ = size == CameraFrameSize::Qvga ? 320 : 640;
    expected_h_ = size == CameraFrameSize::Qvga ? 240 : 480;
    return {};
}

tl::expected<void, CameraError> CameraGc0308::end() {
    assert(!bufferHeld);
    initialised_ = false;
    return {};
}

tl::expected<CameraFrame, CameraError> CameraGc0308::capture() {
    assert(initialised_ && !bufferHeld);
    if (pending.empty())
        return tl::unexpected{CameraError::CaptureFailed};

    const auto color = pending.front();
    pending.pop_front();
    CameraFrame frame;
    frame.fb_handle_ = pixels.data();
    frame.data_ = pixels.data();
    frame.width_ = expected_w_;
    frame.height_ = expected_h_;
    frame.size_ = expected_w_ * expected_h_ * 2;
    for (std::size_t i = 0; i < frame.size_; i += 2) {
        pixels[i] = color[0];
        pixels[i + 1] = color[1];
    }
    bufferHeld = true;
    return frame;
}

tl::expected<void, CameraError> CameraGc0308::set_colorbar(bool enabled) {
    assert(initialised_);
    colorbar = enabled;
    return {};
}

} // namespace stackchan::board

int main() {
    auto& camera = stackchan::camera::device(true);
    constexpr sc_camera_options options{160, 120, SC_RGB565_LE};
    sc_camera_frame frame{options, 0, 0};

    pending = {{0x13, 0x57}};
    const auto captured = camera.capture(frame);
    if (captured != SC_OK) {
        std::fprintf(stderr, "First frame: one complete sensor frame available, capture returned %d\n",
                     int(captured));
        camera.stop();
        return 1;
    }
    assert(bufferHeld && frame.token && frame.length == 160 * 120 * 2);
    sc_camera_frame busy{options, 0, 0};
    assert(camera.capture(busy) == SC_BUSY);
    std::array<std::uint8_t, 2> sample{};
    sc_camera_read read{frame.token, 1200, 2};
    assert(camera.read(read, sample.data()) == SC_OK && read.length == sample.size());
    assert((sample == std::array<std::uint8_t, 2>{0x57, 0x13}));
    assert(camera.release(frame.token) == SC_OK && !bufferHeld);
    assert(camera.read(read, sample.data()) == SC_INVALID);

    pending = {{0x10, 0x11}, {0x20, 0x22}, {0x30, 0x33}};
    assert(camera.capture(frame) == SC_OK);
    read.token = frame.token;
    assert(camera.read(read, sample.data()) == SC_OK);
    assert((sample == std::array<std::uint8_t, 2>{0x33, 0x30}));
    assert(camera.stop() == SC_OK && busReady && !bufferHeld);

    frame = {options, 0, 0};
    assert(camera.capture(frame) == SC_IO && !frame.token && !bufferHeld);
    assert(camera.stop() == SC_OK && busReady);
    pending = {{0x42, 0x21}};
    assert(camera.capture(frame) == SC_OK && bufferHeld);
    assert(camera.stop() == SC_OK && busReady && !bufferHeld);

    assert(camera.testPattern(true) == SC_OK);
    pending = {{0x10, 0x11}, {0x20, 0x22}, {0x40, 0x44}};
    assert(camera.capture(frame) == SC_OK && colorbar);
    read.token = frame.token;
    assert(camera.read(read, sample.data()) == SC_OK);
    assert((sample == std::array<std::uint8_t, 2>{0x44, 0x40}));
    assert(camera.stop() == SC_OK && !colorbar && busReady && !bufferHeld);

    std::puts("PASS camera capture: first frame, RGB565 LE, ownership, active stream, reopen and colorbar");
}
