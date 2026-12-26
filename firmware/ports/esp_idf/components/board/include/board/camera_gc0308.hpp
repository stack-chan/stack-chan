// SPDX-FileCopyrightText: 2026 Kenta IDA <fuga@fugafuga.org>
// SPDX-License-Identifier: BSL-1.0

#pragma once

#include <cstddef>
#include <cstdint>
#include <tl/expected.hpp>

namespace stackchan::board {
enum class CameraError : uint8_t {
    NotSupported,
    LowMemory,
    DriverInit,
    DriverDeinit,
    NotInitialised,
    CaptureFailed,
    WrongPixelFormat,
    SensorAccess,
};
enum class CameraFrameSize : uint8_t { Qvga, Vga };

// One frame is available at a time. Return it before stopping or restarting the camera.
class CameraFrame {
  public:
    CameraFrame(const CameraFrame&) = delete;
    CameraFrame& operator=(const CameraFrame&) = delete;
    CameraFrame(CameraFrame&& other) noexcept;
    ~CameraFrame();

    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }
    size_t width() const { return width_; }
    size_t height() const { return height_; }

  private:
    friend class CameraGc0308;
    CameraFrame(void* handle, const uint8_t* data, size_t size, size_t width, size_t height)
        : handle_(handle), data_(data), size_(size), width_(width), height_(height) {}
    void* handle_;
    const uint8_t* data_;
    size_t size_, width_, height_;
};

class CameraGc0308 {
  public:
    CameraGc0308() = default;
    CameraGc0308(const CameraGc0308&) = delete;
    CameraGc0308& operator=(const CameraGc0308&) = delete;
    ~CameraGc0308();

    bool initialised() const { return width_ != 0; }
    size_t frame_width() const { return width_; }
    tl::expected<void, CameraError> begin(CameraFrameSize size);
    tl::expected<void, CameraError> end();
    tl::expected<CameraFrame, CameraError> capture();
    tl::expected<void, CameraError> set_colorbar(bool enable);

  private:
    size_t width_{}, height_{};
};
} // namespace stackchan::board
