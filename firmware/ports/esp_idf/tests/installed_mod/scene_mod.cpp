#include <stackchan/scene.hpp>

using namespace stackchan;
namespace {
SceneHandle current, previous;
AudioLease speech;
uint32_t speechId;
bool second{}, cancelled{}, checkedStale{};

Status start(bool initial) {
    sc_scene_visual keys{2, 1, {}};
    keys.keys[0].scale = 1;
    keys.keys[0].hands[0].y = 200;
    keys.keys[1] = keys.keys[0];
    keys.keys[1].ms = 800;
    keys.keys[1].yaw = .5f;
    keys.keys[1].hands[0].y = 120;
    const auto mask = SC_RES_EXPRESSION | SC_RES_HANDS | (initial ? SC_RES_LIGHT : 0u);
    auto builder = SceneDesc::dynamic(mask, {800u}).value();
    return builder.addExpression(0, initial ? Emotion::happy : Emotion::sad)
        .andThen([&] { return builder.addHand(0, "applause"); })
        .andThen([&] {
            return initial ? builder.addLight({0, 0, 0, SceneLightPattern::solid, 0.f, 1.f, 1.f})
                           : Status::ok({});
        })
        .andThen([&] { return builder.addMarker(0, initial ? 1 : 2); })
        .andThen([&] { return initial ? Status::ok({}) : builder.addMarker(300, 3); })
        .andThen([&] { return Scene::start(builder, keys); })
        .map([](SceneHandle handle) {
            current = handle;
            return Unit{};
        });
}

Status entered(StackchanContext& ctx) {
    second = cancelled = checkedStale = false;
    speechId = 0;
    const sc_cue_plan plan{1000, 1, {{0, 5}}};
    if (scene::play(plan).isErr() || start(false).error() != SC_BUSY)
        return Status::err(SC_IO);
    auto due = scene::poll();
    if (due.isErr() || due.value().count != 1 || due.value().actions[0] != 5 || scene::stop().isErr())
        return Status::err(SC_IO);
    return ctx.lighting.lightOn(16, 0, 0).andThen([&] {
        // An allowed but unused resource is never set by the SDK.
        // Send a malformed packet directly to exercise host validation.
        struct sc_scene_start invalid{};
        invalid.duration_ms = 800u;
        invalid.resource_mask = SC_RES_LIGHT;
        if (stackchan_call(SC_SCENE_START, &invalid, sizeof(invalid)) != SC_INVALID ||
            start(true).error() != SC_BUSY)
            return Status::err(SC_IO);
        return ctx.lighting.lightOff().andThen([&] { return start(true); });
    });
}

Status touched(StackchanContext&) {
    if (!second)
        return Status::err(SC_IO);
    if (!checkedStale) {
        checkedStale = true;
        return previous.close();
    }
    return cancelled ? start(false) : current.close();
}

Status notified(StackchanContext& ctx, SceneEvent event) {
    switch (event.kind) {
    case SceneEventKind::marker:
        if (event.sceneId != current.id)
            return Status::err(SC_IO);
        if (scene::play({1000, 1, {{0, 1}}}).error() != SC_BUSY || scene::stop().isErr() ||
            scene::poll().value().count)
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
        previous = current;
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

Status closing(StackchanContext& ctx) {
    const auto scene = start(false);
    const auto lease = ctx.audio.acquire(AudioChannel::sfx);
    if (scene.error() != SC_BUSY || lease.error() != SC_BUSY ||
        ctx.audio.speaker.runtime.acquire({40, 2048}).error() != SC_BUSY ||
        ctx.conversation.say("さようなら").error() != SC_BUSY)
        return Status::err(SC_IO);
    return Status::ok({});
}

Mod definition() {
    Mod mod{nullptr, entered, touched, closing};
    mod.onSceneEvent = notified;
    mod.onSpeechEnded = speechEnded;
    return mod;
}
} // namespace
STACKCHAN_MOD(definition())
