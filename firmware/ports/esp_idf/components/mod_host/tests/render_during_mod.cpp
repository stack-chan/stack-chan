#include "stackchan/context.hpp"
#include <cassert>
#include <chrono>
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
    std::thread worker([&] {
        f.scene.setHandAnimation("clap");
        f.waiting.set_value();
        f.reply.get_future().get();
        f.scene.addEffect("heart");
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
    f.scene.removeEffect();
    assert(f.scene.snapshot().effect.key().empty());
    f.scene.reset();
    assert(f.scene.snapshot().hand.key().empty());
}
