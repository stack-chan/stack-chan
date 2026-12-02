#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;
constexpr uint16_t app = 1, width = 200, height = 120, block = 48;
constexpr Camera::Options captureSize{160, 120, SC_RGB565_LE};

Status setup(StackchanContext &ctx) {
    return ctx.ui.miniApps.registerApp({app, "camera-preview", "カメラプレビュー", 1, 0});
}

Status draw(StackchanContext &ctx, const Camera::Frame &frame) {
    if (frame.info.options.width != captureSize.width || frame.info.options.height != captureSize.height ||
        frame.info.options.format != SC_RGB565_LE || frame.info.length != 160 * 120 * 2)
        return Status::err(SC_IO);
    MiniAppCanvas<15> canvas{};
    canvas.clear(app, 0);
    Camera::Frame::Chunk<2> sample{};
    constexpr int left = 60, top = 60 - 44;
    for (int y = 0; y < height; y += block) {
        const int h = y + block <= height ? block : height - y;
        const int srcY = ((2 * y + h) * captureSize.height) / (2 * height);
        for (int x = 0; x < width; x += block) {
            const int w = x + block <= width ? block : width - x;
            const int srcX = ((2 * x + w) * captureSize.width) / (2 * width);
            auto bytes = frame.read((srcY * captureSize.width + srcX) * 2, sample);
            if (bytes.isErr() || bytes.value().size != 2)
                return Status::err(SC_IO);
            const uint16_t color = sample.bytes[0] | (uint16_t(sample.bytes[1]) << 8);
            auto rectangle = canvas.rect(left + x, top + y, w, h, color);
            if (rectangle.isErr())
                return rectangle;
        }
    }
    return ctx.ui.miniApps.present(canvas);
}

Status create(StackchanContext &ctx, uint16_t) {
#if STACKCHAN_PREVIEW_COLORBAR
    auto diagnostic = detail::write(SC_CAMERA_TEST_PATTERN, 1u);
    if (diagnostic.isErr())
        return ctx.ui.miniApps.setView({app, "Sensor colorbar unavailable", {}});
#endif
    auto captured = ctx.camera.capture(captureSize);
    Status shown = Status::err(captured.error());
    if (captured.isOk()) {
        auto frame = captured.value();
        shown = draw(ctx, frame);
        auto released = frame.close();
        if (shown.isOk())
            shown = released;
    }
    auto stopped = ctx.camera.stop();
    if (shown.isErr() || stopped.isErr())
        return ctx.ui.miniApps.setView({app, "カメラを利用できません", {}});
    return ctx.ui.miniApps.scheduleFrame(app, 5000);
}
Status close(StackchanContext &ctx, uint16_t) { return ctx.ui.miniApps.close(); }
constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, nullptr, nullptr, close};
} // namespace
STACKCHAN_MOD(mod)
