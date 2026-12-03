#include "../../../runtime/stackchan_camera.hpp"
#include "camera_pixels.hpp"
#include "stackchan/board_bus.hpp"
#include <M5Unified.h>
#include <board/camera_gc0308.hpp>
#include <esp_heap_caps.h>
#include <esp_log.h>
#if CONFIG_STACKCHAN_CAMERA_ENABLED
#include <img_converters.h>
#endif
#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>

namespace stackchan::camera {
using namespace board;
namespace {
constexpr char logTag[] = "camera-port";

sc_status mapError(CameraError e) {
    switch(e) {
        case CameraError::LowMemory: return SC_LIMIT;
        case CameraError::NotSupported: return SC_UNAVAILABLE;
        case CameraError::BadArgument: return SC_INVALID;
        default: return SC_IO;
    }
}
using Buffer = std::unique_ptr<uint8_t, decltype(&heap_caps_free)>;
struct Jpeg {
    Buffer data{nullptr, heap_caps_free};
    size_t length{}, capacity{};
    bool failed{};
    static size_t append(void* opaque, size_t index, const void* data, size_t n) {
        auto& jpeg = *static_cast<Jpeg*>(opaque);
        if (!n || jpeg.failed) return 0;
        if (index != jpeg.length || index > 1024 * 1024 || n > 1024 * 1024 - index) {
            jpeg.failed = true;
            return 0;
        }
        if (index + n > jpeg.capacity) {
            const size_t next = std::max(index + n, std::max(size_t(4096), jpeg.capacity * 2));
            auto* bigger = static_cast<uint8_t*>(heap_caps_realloc(jpeg.data.get(), next, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!bigger) { jpeg.failed = true; return 0; }
            jpeg.data.release();
            jpeg.data.reset(bigger);
            jpeg.capacity = next;
        }
        std::memcpy(jpeg.data.get()+index,data,n);
        jpeg.length += n;
        return n;
    }
};
class Device final : public Port {
    bool present_, pattern_{};
    CameraGc0308 sensor_;
    std::optional<CameraFrame> frame_;
    Jpeg jpeg_;
    sc_camera_options requested_{};
    uint32_t sequence_{}, token_{}, length_{};
    bool busNeedsRestore_{};

    sc_status restoreBus() {
        if (busNeedsRestore_ && !m5::In_I2C.begin()) {
            ESP_LOGW(logTag, "%s", "failed to restore internal I2C");
            return SC_IO;
        }
        busNeedsRestore_ = false;
        return SC_OK;
    }
    sc_status endSensor() {
        auto ended = sensor_.end();
        auto restored = restoreBus();
        return ended ? restored : mapError(ended.error());
    }

    void dropFrame() {
        frame_.reset();
        jpeg_ = {};
        token_ = length_ = 0;
    }
    void copyRgb(uint8_t* dst, size_t off, size_t length, bool little) const {
        auto& f = *frame_;
        camera::copyRgb(f.data(), f.width(), f.height(), requested_.width, requested_.height,
                        little, off, dst, length);
    }
    sc_status encodeJpeg() {
#if CONFIG_STACKCHAN_CAMERA_ENABLED
        auto& f = *frame_;
        const size_t size = size_t(requested_.width)*requested_.height*2;
        Buffer scaled{nullptr,heap_caps_free};
        const uint8_t* input = f.data();
        if (f.width() != requested_.width || f.height() != requested_.height) {
            scaled.reset(static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)));
            if (!scaled) return SC_LIMIT;
            copyRgb(scaled.get(),0,size,false);
            input = scaled.get();
        }
        if (!fmt2jpg_cb(const_cast<uint8_t*>(input),size,requested_.width,requested_.height,
                        PIXFORMAT_RGB565,80,Jpeg::append,&jpeg_) || jpeg_.failed || !jpeg_.length)
            return jpeg_.failed ? SC_LIMIT : SC_IO;
        length_ = jpeg_.length;
        frame_.reset();
        return SC_OK;
#else
        return SC_UNAVAILABLE;
#endif
    }

    sc_status startLocked(sc_camera_options options, bool& openedNow) {
        if (!available())
            return SC_UNAVAILABLE;
        if (!options.width)
            options.width = 176;
        if (!options.height)
            options.height = 144;
        if (options.width > 640 || options.height > 480 || options.format > SC_CAMERA_JPEG)
            return SC_INVALID;
        if (token_ && (options.width != requested_.width || options.height != requested_.height ||
                       options.format != requested_.format))
            return SC_BUSY;
        const bool large = options.width > 320 || options.height > 240;
        if (sensor_.initialised() && sensor_.frame_width() == (large ? 640u : 320u)) {
            requested_ = options;
            return SC_OK;
        }
        if (token_)
            return SC_BUSY;
        if (auto ended = endSensor(); ended != SC_OK)
            return ended;
        busNeedsRestore_ = true;
        auto opened =
            sensor_.begin(CameraPixelFormat::Rgb565, large ? CameraFrameSize::Vga : CameraFrameSize::Qvga);
        if (!opened) {
            ESP_LOGW(logTag, "start failed: sensor error=%d", int(opened.error()));
            auto restored = restoreBus();
            return restored == SC_OK ? mapError(opened.error()) : restored;
        }
        if (pattern_) {
            auto enabled = sensor_.set_colorbar(true);
            if (!enabled) {
                auto ended = endSensor();
                return ended == SC_OK ? mapError(enabled.error()) : ended;
            }
        }
        requested_ = options;
        openedNow = true;
        return SC_OK;
    }

  public:
    explicit Device(bool present) : present_(present) {}
    bool available() const override {
#if CONFIG_STACKCHAN_CAMERA_ENABLED
        return present_;
#else
        return false;
#endif
    }
    sc_status start(sc_camera_options options) override {
        std::lock_guard lock(boardBus());
        bool openedNow = false;
        return startLocked(options, openedNow);
    }
    sc_status capture(sc_camera_frame& result) override {
        if (token_)
            return SC_BUSY;
        {
            std::lock_guard lock(boardBus());
            bool openedNow = false;
            const auto opened = startLocked(result.options, openedNow);
            if (opened != SC_OK)
                return opened;

            // 色バーを設定した直後や既存セッションでは、変更前のフレームがキューに残りうる
            const int reads = openedNow && !pattern_ ? 1 : 3;
            for (int i = 0; i < reads; ++i) {
                auto f = sensor_.capture();
                if (!f) {
                    ESP_LOGW(logTag, "capture failed: read=%d/%d sensor error=%d", i + 1, reads,
                             int(f.error()));
                    return mapError(f.error());
                }
                if (i == reads - 1) {
                    if (!f->data() || f->size() < f->width() * f->height() * 2) {
                        ESP_LOGW(logTag, "invalid RGB565 frame: %ux%u bytes=%u", unsigned(f->width()),
                                 unsigned(f->height()), unsigned(f->size()));
                        return SC_IO;
                    }
                    frame_.emplace(std::move(*f));
                }
            }
        }
        length_ = uint32_t(requested_.width)*requested_.height*2;
        if (requested_.format == SC_CAMERA_JPEG) {
            const auto encoded = encodeJpeg();
            if (encoded != SC_OK) {dropFrame(); return encoded;}
        }
        if (!++sequence_) ++sequence_;
        token_ = sequence_;
        result = {requested_,token_,length_};
        return SC_OK;
    }
    sc_status read(sc_camera_read& r, uint8_t* dst) const override {
        if (!token_ || r.token != token_ || r.offset > length_) return SC_INVALID;
        r.length = std::min(r.length,length_-r.offset);
        if (r.length) {
            if (requested_.format == SC_CAMERA_JPEG) std::memcpy(dst,jpeg_.data.get()+r.offset,r.length);
            else copyRgb(dst,r.offset,r.length,requested_.format==SC_RGB565_LE);
        }
        return SC_OK;
    }
    sc_status release(uint32_t token) override {
        if (!token_ || token_ != token) return SC_INVALID;
        dropFrame();
        return SC_OK;
    }
    sc_status stop() override {
        dropFrame();
        std::lock_guard lock(boardBus());
        sc_status status = SC_OK;
        if (pattern_ && sensor_.initialised()) {
            auto cleared = sensor_.set_colorbar(false);
            if (!cleared) status = mapError(cleared.error());
        }
        auto ended = endSensor();
        pattern_ = false;
        return ended == SC_OK ? status : ended;
    }
    sc_status testPattern(bool enabled) override {
#if CONFIG_STACKCHAN_TEST_TOUCH_CONSOLE
        std::lock_guard lock(boardBus());
        if (sensor_.initialised()) {
            auto r = sensor_.set_colorbar(enabled);
            if (!r) return mapError(r.error());
        }
        pattern_ = enabled;
        return SC_OK;
#else
        return SC_UNAVAILABLE;
#endif
    }
};
}
std::mutex& boardBus() { return board::peripheralBus(); }
Port& device(bool present) { static Device device(present); return device; }
}
