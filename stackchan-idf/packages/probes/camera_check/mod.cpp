#include "stackchan/mod.hpp"

namespace {
using namespace stackchan;

constexpr uint16_t app = 1;
constexpr unsigned probes = 16;
Camera::Frame::Chunk<352> row;
Camera::Frame::Chunk<7> overlap;
unsigned stage;

Status setup(StackchanContext& ctx) {
    return ctx.ui.miniApps.registerApp({app, "camera-check", "Camera check", 1, 0});
}

bool checkRgb(Camera& camera, bool bigEndian) {
    Camera::Options options{176, 144, bigEndian ? SC_RGB565_BE : SC_RGB565_LE};
    auto captured = camera.capture(options);
    if (captured.isErr()) return false;
    auto frame = captured.value();
    uint16_t colors[probes]{};
    bool ok = frame.info.options.width == 176 && frame.info.options.height == 144 &&
              frame.info.options.format == options.format && frame.info.length == 176 * 144 * 2 &&
              camera.capture(options).error() == SC_BUSY;
    auto result = frame.read(72 * 352, row);
    if (result.isErr() || result.value().size != 352) ok = false;
    unsigned distinct = 0;
    for (unsigned i = 0; i < probes; ++i) {
        const unsigned offset = 2 * (176 * (2 * i + 1) / (2 * probes));
        const uint16_t pixel = uint16_t(row.bytes[offset + !bigEndian] << 8) | row.bytes[offset + bigEndian];
        bool fresh = true;
        for (unsigned j = 0; j < i; ++j) if (colors[j] == pixel) fresh = false;
        distinct += fresh;
        colors[i] = pixel;
    }
    if (frame.read(72 * 352 + 3, overlap).isErr()) return false;
    for (unsigned i = 0; i < sizeof(overlap.bytes); ++i)
        if (row.bytes[i + 3] != overlap.bytes[i]) ok = false;
    auto stale = frame;
    return frame.close().isOk() && frame.close().isOk() && stale.read(0, row).error() == SC_INVALID &&
           ok && distinct >= 4;
}

bool checkJpeg(Camera& camera) {
    auto captured = camera.capture({176, 144, SC_CAMERA_JPEG});
    if (captured.isErr()) return false;
    auto frame = captured.value();
    Camera::Frame::Chunk<2> marker{};
    const bool ok = frame.info.length >= 4 && frame.read(0, marker).isOk() &&
                    marker.bytes[0] == 0xff && marker.bytes[1] == 0xd8 &&
                    frame.read(frame.info.length - 2, marker).isOk() &&
                    marker.bytes[0] == 0xff && marker.bytes[1] == 0xd9;
    return frame.close().isOk() && ok;
}

Status create(StackchanContext& ctx, uint16_t) {
    stage = 0;
    return ctx.ui.miniApps.scheduleFrame(app, 50);
}

Status dispose(StackchanContext& ctx, uint16_t) { return ctx.camera.stop(); }

Status next(StackchanContext& ctx, uint16_t) {
    bool ok = false;
    switch (stage) {
    case 0:
        ok = ctx.camera.available().value() && detail::write(SC_CAMERA_TEST_PATTERN, 1u).isOk() &&
             ctx.camera.start().isOk() && ctx.camera.start().isOk() && checkRgb(ctx.camera, false);
        break;
    case 1: ok = checkRgb(ctx.camera, true); break;
    case 2: ok = checkJpeg(ctx.camera); break;
    case 3:
        ok = ctx.camera.stop().isOk() && ctx.camera.stop().isOk() &&
             detail::write(SC_CAMERA_TEST_PATTERN, 1u).isOk() && checkRgb(ctx.camera, false) &&
             ctx.camera.close().isOk();
        break;
    }
    if (!ok) {
        ctx.camera.stop();
        MiniAppView view{app, "Camera check failed at 0", {}};
        view.text[23] = char('0' + stage);
        return ctx.ui.miniApps.setView(view);
    }
    if (++stage == 4)
        return ctx.ui.miniApps.setView({app, "RGB565 LE+BE JPEG release reopen OK", {}});
    return ctx.ui.miniApps.scheduleFrame(app, 50);
}

constexpr Mod mod{nullptr, setup, nullptr, nullptr, nullptr, nullptr, create, dispose, nullptr, next};
}
STACKCHAN_MOD(mod)
