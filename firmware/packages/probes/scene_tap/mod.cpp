#include "stackchan/scene.hpp"

namespace {
using namespace stackchan;
enum Demo : unsigned { wink, clap, idea, guitar, count };
constexpr Text names[]{"1/4  Wink", "2/4  Clap", "3/4  Idea", "4/4  Guitar"};
constexpr unsigned duration[]{1650, 2050, 2950, 2950};
SceneHandle current;
AudioLease sound;
unsigned next{};
bool winkActive{};

Status resetEye(StackchanContext& ctx) {
    if (!winkActive)
        return Status::ok({});
    winkActive = false;
    return ctx.face.setEyeOpen(Eye::left, 1);
}

Status clear(StackchanContext& ctx) {
    auto stopped = current.close();
    auto released = sound.close();
    auto eye = resetEye(ctx);
    auto hidden = ctx.hideBalloon();
    if (stopped.isErr())
        return stopped;
    if (released.isErr())
        return released;
    return eye.isErr() ? eye : hidden;
}

Status describe(SceneDesc& plan, bool light) {
    switch (next) {
    case wink:
        return plan.addExpression(0, Emotion::happy)
            .andThen([&] { return plan.addMarker(650, 1); })
            .andThen([&] { return plan.addEffect(740, "heart"); })
            .andThen([&] { return plan.addMarker(1020, 2); });
    case clap:
        return plan.addExpression(0, Emotion::happy)
            .andThen([&] { return plan.addHand(0, "clap"); })
            .andThen([&] { return plan.addEffect(480, "heart"); })
            .andThen([&] {
                return light ? plan.addLight({0, 1700, 380, SceneLightPattern::blink, 32, .85f, .25f})
                             : Status::ok({});
            });
    case idea:
        return plan.addExpression(0, Emotion::doubtful)
            .andThen([&] { return plan.addProp(0, "read-book"); })
            .andThen([&] { return plan.addHand(1250, "thinking"); })
            .andThen([&] { return plan.addExpression(1450, Emotion::happy); })
            .andThen([&] { return plan.addEffect(1450, "idea"); })
            .andThen([&] { return plan.addSfx(1450, 1); });
    default:
        return plan.addExpression(0, Emotion::happy)
            .andThen([&] { return plan.addProp(0, "play-guitar"); })
            .andThen([&] { return plan.addEffect(700, "surprised"); })
            .andThen([&] {
                return light ? plan.addLight({0, 2650, 1800, SceneLightPattern::rainbow, 0, .85f, .2f})
                             : Status::ok({});
            });
    }
}

Status tap(StackchanContext& ctx) {
    auto cleared = clear(ctx);
    if (cleared.isErr())
        return cleared;
    const auto led = ctx.lighting.led.head.available();
    auto plan =
        SceneDesc::dynamic(SC_RES_HANDS | SC_RES_EXPRESSION | SC_RES_EFFECT | SC_RES_LIGHT | SC_RES_AUDIO,
                           {duration[next], SceneLane::reaction})
            .value();
    auto ready = describe(plan, led.isOk() && led.value());
    if (ready.isErr())
        return ready;
    sc_scene_visual track{4, 0, {}};
    for (auto& key : track.keys)
        key.scale = 1;
    track.keys[1].ms = duration[next] / 3;
    track.keys[1].yaw = next == wink ? -.22f : -.06f;
    track.keys[2].ms = duration[next] * 2 / 3;
    track.keys[2].yaw = -track.keys[1].yaw;
    track.keys[2].scale = 1.04f;
    track.keys[3].ms = duration[next];
    auto playing = Scene::start(plan, track);
    if (playing.isErr())
        return Status::err(playing.error());
    current = playing.value();
    auto label = ctx.showBalloon(names[next]);
    if (label.isErr()) {
        clear(ctx);
        return label;
    }
    next = (next + 1) % count;
    return Status::ok({});
}

Status notify(StackchanContext& ctx, SceneEvent event) {
    if (current.id != event.sceneId)
        return Status::ok({});
    if (event.kind == SceneEventKind::marker) {
        if (event.tag == 1) {
            winkActive = true;
            return ctx.face.setEyeOpen(Eye::left, .08f);
        }
        return resetEye(ctx);
    }
    if (event.kind == SceneEventKind::sfx) {
        auto acquired = ctx.audio.acquire(AudioChannel::sfx);
        if (acquired.isOk()) {
            sound = acquired.value();
            if (sound.playSfx({760, 70}).isErr())
                return sound.close();
        }
        return Status::ok({});
    }
    current = {};
    return clear(ctx);
}

Status enter(StackchanContext& ctx) {
    next = 0;
    return ctx.showBalloon("Tap the face to play");
}
Mod definition() {
    Mod mod{nullptr, enter, tap, clear};
    mod.onSceneEvent = notify;
    return mod;
}
} // namespace
STACKCHAN_MOD(definition())
