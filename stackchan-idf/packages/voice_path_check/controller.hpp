#pragma once
#include "settings.hpp"
#include "stackchan/balloon.hpp"
#include "stackchan/drawer.hpp"

namespace voice_path {
using namespace stackchan;
template <class Route> class Controller {
    enum class Phase : uint8_t { idle, network, open };
    inline static Phase phase{};
    inline static uint64_t deadline{};
    static void notify(StackchanContext& ctx, Text text) { ctx.ui.showBalloon(text); }

  public:
    static Status create(StackchanContext& ctx) {
        constexpr DrawerButton buttons[]{{1, "voice-path:Start test", "Start test", {}},
                                         {2, "voice-path:Stop test", "Stop test", {}},
                                         {3, "voice-path:Record / Send", "Record / Send", {}}};
        return ctx.ui.setDrawerButtons(buttons);
    }
    static Status close(StackchanContext& ctx) {
        if (phase == Phase::idle)
            return Status::ok({});
        ctx.lifecycle.cancelTimer();
        notify(ctx, "Audio test: closing");
        auto result = phase == Phase::network ? Status::ok({}) : Route::close(ctx);
        phase = Phase::idle;
        notify(ctx,
               result.isOk() ? Text("Audio test: closed") : Text("Audio test: closed: remote state unknown"));
        return Status::ok({});
    }
    static Status action(StackchanContext& ctx, uint16_t id) {
        if (id == 2)
            return close(ctx);
        if (id == 3 && phase == Phase::open) {
            if (Route::record(ctx).isErr()) {
                notify(ctx, "Audio test: error");
                return close(ctx);
            }
        }
        if (id != 1 || phase != Phase::idle)
            return Status::ok({});
        auto time = ctx.audio.speaker.runtime.timing();
        if (time.isErr())
            return ctx.ui.showBalloon("Audio test: start failed: clock unavailable");
        deadline = time.value().now_us + uint64_t(maxMs) * 1000;
        phase = Phase::network;
        notify(ctx, "Audio test: connecting");
        auto armed = ctx.lifecycle.schedule(1);
        if (armed.isErr())
            close(ctx);
        return armed;
    }
    static Status tick(StackchanContext& ctx) {
        if (phase == Phase::idle)
            return Status::ok({});
        auto time = ctx.audio.speaker.runtime.timing();
        if (time.isErr() || time.value().now_us >= deadline)
            return close(ctx);
        if (phase == Phase::network) {
            auto net = ctx.connectivity.network();
            if (net.isOk() && net.value() == NetworkState::connecting)
                return ctx.lifecycle.schedule(30);
            if (net.isErr() || net.value() != NetworkState::connected) {
                notify(ctx, "Audio test: start failed: check configuration/network");
                return close(ctx);
            }
            phase = Phase::open;
            if (Route::open(ctx).isErr()) {
                notify(ctx, "Audio test: start failed: check configuration/network");
                return close(ctx);
            }
        } else if (Route::tick(ctx).isErr()) {
            notify(ctx, "Audio test: error");
            return close(ctx);
        }
        auto armed = ctx.lifecycle.schedule(Route::delay());
        if (armed.isErr())
            close(ctx);
        return armed;
    }
    inline static constexpr Mod definition{nullptr, create, nullptr, close, action, tick};
};
} // namespace voice_path
