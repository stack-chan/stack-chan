#include <stackchan/scene.hpp>

using namespace stackchan;
namespace {
SceneHandle current;
AudioLease speech;
uint32_t speechId;
bool second{}, cancelled{};

Status start(bool initial) {
    SceneBuilder<SC_RES_EXPRESSION | SC_RES_HANDS> builder({initial ? 800u : 800u});
    return builder.addExpression(0, initial ? Emotion::happy : Emotion::sad)
        .andThen([&] { return builder.addHand(0, "applause"); })
        .andThen([&] { return builder.addMarker(0, initial ? 1 : 2); })
        .andThen([&] { return initial ? Status::ok({}) : builder.addMarker(300, 3); })
        .andThen([&] { return builder.build(); })
        .andThen([](const SceneDesc& desc) { return Scene::start(desc); })
        .map([](SceneHandle handle) {
            current = handle;
            return Unit{};
        });
}

Status entered(StackchanContext&) {
    second = cancelled = false;
    speechId = 0;
    return start(true);
}

Status touched(StackchanContext&) {
    if (!second)
        return Status::err(SC_IO);
    return cancelled ? start(false) : current.close();
}

Status notified(StackchanContext& ctx, SceneEvent event) {
    switch (event.kind) {
    case SceneEventKind::marker:
        if (event.sceneId != current.id)
            return Status::err(SC_IO);
        if (event.tag != 1)
            return ctx.ui.showBalloon(event.tag == 2 ? Text{"next"} : Text{"stale"});
        return ctx.audio.acquire(AudioChannel::speech).andThen([&](AudioLease lease) {
            speech = lease;
            return speech.startSay("こんにちは").andThen([&](uint32_t id) {
                speechId = id;
                return ctx.ui.showBalloon("marker");
            });
        });
    case SceneEventKind::completed:
        if (event.sceneId != current.id || second)
            return Status::err(SC_IO);
        second = true;
        return start(false);
    case SceneEventKind::cancelled:
        cancelled = true;
        return ctx.ui.showBalloon("cancelled");
    default:
        return Status::err(SC_IO);
    }
}

Status speechEnded(StackchanContext& ctx, SpeechEnded event) {
    if (event.id != speechId || event.reason != SpeechEndReason::completed)
        return Status::err(SC_IO);
    return speech.close().andThen([&] { return ctx.ui.showBalloon("speech ended"); });
}

Mod definition() {
    Mod mod{nullptr, entered, touched, nullptr};
    mod.onSceneEvent = notified;
    mod.onSpeechEnded = speechEnded;
    return mod;
}
} // namespace
STACKCHAN_MOD(definition())
