#pragma once
#include "settings.hpp"
#include "stackchan/balloon.hpp"
#include "stackchan/drawer.hpp"

namespace voice_path {
using namespace stackchan;
template <class Route, Status (*PollClose)() = nullptr> class Controller {
    enum class Phase : uint8_t { idle, network, open, closing };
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
    static Status finish(StackchanContext& ctx, Status result) {
        phase = Phase::idle;
        notify(ctx,
               result.isOk() ? Text("Audio test: closed") : Text("Audio test: closed: remote state unknown"));
        return Status::ok({});
    }
    static Status close(StackchanContext& ctx) {
        if (phase == Phase::idle || phase == Phase::closing)
            return Status::ok({});
        ctx.lifecycle.cancelTimer();
        notify(ctx, "Audio test: closing");
        auto result = phase == Phase::network ? Status::ok({}) : Route::close(ctx);
        if constexpr (PollClose != nullptr) {
            if (result.isErr() && result.error() == SC_BUSY) {
                auto clock = ctx.audio.speaker.runtime.timing();
                if (clock.isErr())
                    return finish(ctx, Status::err(clock.error()));
                // Bound the wait for the worker, independently of the test duration.
                deadline = clock.value().now_us + 10000000ULL;
                phase = Phase::closing;
                return pollLater(ctx);
            }
        }
        return finish(ctx, result);
    }
    static Status pollLater(StackchanContext& ctx) {
        auto scheduled = ctx.lifecycle.schedule(Route::delay());
        if (scheduled.isErr())
            finish(ctx, scheduled);
        return scheduled;
    }
    static Status unload(StackchanContext& ctx) {
        ctx.lifecycle.cancelTimer();
        if (phase == Phase::open)
            Route::close(ctx);
        phase = Phase::idle;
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
        if constexpr (PollClose != nullptr) {
            if (phase == Phase::closing) {
                auto result = PollClose();
                if (result.isErr() && result.error() == SC_BUSY) {
                    auto clock = ctx.audio.speaker.runtime.timing();
                    if (clock.isOk() && clock.value().now_us < deadline)
                        return pollLater(ctx);
                }
                return finish(ctx, result);
            }
        }
        if (phase == Phase::idle)
            return Status::ok({});
        auto time = ctx.audio.speaker.runtime.timing();
        if (time.isErr() || time.value().now_us >= deadline)
            return close(ctx);
        if (phase == Phase::network) {
            auto net = ctx.connectivity.network();
            if (net.isOk() && net.value() == NetworkState::connecting) {
                auto armed = ctx.lifecycle.schedule(30);
                if (armed.isErr())
                    close(ctx);
                return armed;
            }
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
    inline static constexpr Mod definition{nullptr, create, nullptr, unload, action, tick};
};
} // namespace voice_path
