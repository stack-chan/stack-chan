#include "stackchan/context.hpp"
#include "stackchan/mod_host.hpp"
#include <cassert>
#include <future>
#include <thread>

using namespace stackchan;

struct Fixture {
    ExpressionState scene;
    std::promise<void> waiting;
    std::promise<void> reply;
};

int main() {
    Fixture f;
    ModHost<Fixture> host(f);
    std::thread worker([&] {
        auto started = host.launch({nullptr, [](Fixture& ctx, ModScope& scope) {
            ctx.scene.setHandAnimation("clap");
            ctx.waiting.set_value();
            ctx.reply.get_future().get();
            ctx.scene.addEffect("heart");
            scope.own([&ctx]{ ctx.scene.removeEffect(); });
            return ModResult::ok({});
        }});
        assert(started.isOk());
    });
    f.waiting.get_future().get();
    auto waiting = f.scene.snapshot();
    assert(waiting.hand.key() == "clap" && waiting.effect.key().empty());
    FrameTiming timing;
    assert(!f.scene.endFrameWindow(timing));
    f.scene.framePresented();
    f.scene.beginFrameWindow();
    f.scene.framePresented();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    f.scene.framePresented();
    assert(f.scene.endFrameWindow(timing));
    assert(timing.frames == 2 && timing.firstUs < timing.lastUs && timing.lastUs <= timing.elapsedUs);
    assert(timing.maxGapUs == timing.lastUs - timing.firstUs);
    f.scene.beginFrameWindow();
    f.scene.framePresented();
    assert(f.scene.endFrameWindow(timing));
    assert(timing.frames == 1 && timing.firstUs == timing.lastUs && timing.maxGapUs == 0);
    assert(!f.scene.endFrameWindow(timing));
    f.reply.set_value();
    worker.join();
    assert(f.scene.snapshot().effect.key() == "heart");
    assert(waiting.effect.key().empty());
    host.close();
    assert(f.scene.snapshot().effect.key().empty());
}
