#include "stackchan/mod.hpp"

// The Scene engine and the SDK have separate LED enums with some identical names.
namespace scene_core {
#include "../../../core/scene/scene.h"
}

namespace {
using namespace stackchan;
using namespace scene_core;
enum Track : uint8_t { gaze, leftLid };
enum Cue : uint8_t { emotion = 1, effect, hands, prop };
enum Effect : uint8_t { heart, idea, surprise };
enum Hand : uint8_t { noHands, clap, thinking };
enum Prop : uint8_t { noProp, book, guitar };
constexpr Text kEffects[]{"heart", "idea", "surprised"};
constexpr Text kHands[]{"", "clap", "thinking"};
constexpr Text kProps[]{"", "read-book", "play-guitar"};
constexpr Text kNames[]{"1/4  Wink", "2/4  Clap", "3/4  Idea", "4/4  Guitar"};
constexpr auto step(Track track, uint32_t offset, uint32_t duration, float value,
                    sc_curve curve = SC_CURVE_COSINE_IN_OUT) {
    return sc_track_segment{track, offset, duration, SC_TRACK_POS_ABS, uint8_t(curve), value};
}
constexpr auto mood(uint32_t at, Emotion value) {
    return sc_scene_event{at, emotion, static_cast<int32_t>(value)};
}
constexpr sc_scene_desc kScenes[]{
    {1,
     SC_RES_EXPRESSION | SC_RES_EFFECT,
     1650,
     SC_LANE_REACTION,
     SC_POLICY_REPLACE,
     0,
     6,
     2,
     0,
     {step(gaze, 0, 550, -0.8f), step(gaze, 550, 550, 0.8f), step(gaze, 1100, 350, 0),
      step(leftLid, 0, 30, 1, SC_CURVE_STEP), step(leftLid, 650, 90, 0.08f), step(leftLid, 930, 140, 1)},
     {mood(0, Emotion::happy), {740, effect, heart}},
     {}},
    {1,
     SC_RES_EXPRESSION | SC_RES_HANDS | SC_RES_EFFECT | SC_RES_LIGHT,
     2050,
     SC_LANE_REACTION,
     SC_POLICY_REPLACE,
     0,
     0,
     3,
     1,
     {},
     {mood(0, Emotion::happy), {0, hands, clap}, {480, effect, heart}},
     {{0, 1700, 380, scene_core::SC_LIGHT_BLINK, SC_CURVE_STEP, SC_HUE_SHORTEST, 32, .85f, .25f}}},
    {1,
     SC_RES_EXPRESSION | SC_RES_HANDS | SC_RES_EFFECT,
     2950,
     SC_LANE_REACTION,
     SC_POLICY_REPLACE,
     0,
     0,
     6,
     0,
     {},
     {mood(0, Emotion::doubtful),
      {0, hands, thinking},
      {0, prop, book},
      {1250, prop, noProp},
      mood(1450, Emotion::happy),
      {1450, effect, idea}},
     {}},
    {1,
     SC_RES_EXPRESSION | SC_RES_HANDS | SC_RES_EFFECT | SC_RES_LIGHT,
     2950,
     SC_LANE_REACTION,
     SC_POLICY_REPLACE,
     0,
     0,
     3,
     1,
     {},
     {mood(0, Emotion::happy), {0, prop, guitar}, {700, effect, surprise}},
     {{0, 2650, 1800, scene_core::SC_LIGHT_RAINBOW, SC_CURVE_LINEAR, SC_HUE_SHORTEST, 0, .85f, .20f}}},
};
constexpr unsigned kCount = sizeof(kScenes) / sizeof(*kScenes);
static_assert(kCount == sizeof(kNames) / sizeof(*kNames));
sc_scene_engine engine{};
uint32_t scene{};
uint32_t resources{};
int64_t lastTime{};
unsigned next{};
bool ledAvailable{};
bool lightOn{};
bool balloon{};
int64_t lastLightAt{};
uint32_t lastRgb{};

void record(Status& status, Status action) {
    if (status.isOk() && action.isErr())
        status = action;
}

Status clear(StackchanContext& ctx) {
    Status status = ctx.lifecycle.cancelTimer();
    if (scene)
        sc_scene_cancel(&engine, scene);
    scene = 0;
    if (resources & SC_RES_EXPRESSION) {
        record(status, ctx.face.setEmotion(Emotion::neutral));
        record(status, ctx.face.setGaze(Eye::left, 0, 0));
        record(status, ctx.face.setGaze(Eye::right, 0, 0));
        record(status, ctx.face.setEyeOpen(Eye::left, 1));
    }
    if (resources & SC_RES_HANDS) {
        record(status, ctx.ui.setHandAnimation(""));
        record(status, ctx.ui.playHandProp(""));
    }
    if (resources & SC_RES_EFFECT)
        record(status, ctx.ui.removeEffect());
    if (lightOn) {
        const auto off = ctx.lighting.led.head.off();
        record(status, off);
        if (off.isOk())
            lightOn = false;
    }
    if (balloon) {
        const auto hidden = ctx.hideBalloon();
        record(status, hidden);
        if (hidden.isOk())
            balloon = false;
    }
    resources = 0;
    return status;
}

Status render(StackchanContext& ctx, int64_t now) {
    sc_scene_step_out out{};
    sc_scene_step(&engine, now, &out);
    if (!out.active_resources)
        return clear(ctx);

    Status status = Status::ok({});
    for (unsigned i = 0; i < out.event_count; ++i) {
        const auto& event = out.events[i];
        switch (event.kind) {
        case emotion:
            record(status, ctx.face.setEmotion(static_cast<Emotion>(event.payload)));
            break;
        case effect:
            record(status, ctx.ui.addEffect(kEffects[event.payload]));
            break;
        case hands:
            record(status, ctx.ui.setHandAnimation(kHands[event.payload]));
            break;
        case prop:
            record(status, ctx.ui.playHandProp(kProps[event.payload]));
            break;
        }
    }
    if (out.samples[gaze].active) {
        const float x = out.samples[gaze].value;
        record(status, ctx.face.setGaze(Eye::left, x, 0));
        record(status, ctx.face.setGaze(Eye::right, x, 0));
    }
    if (out.samples[leftLid].active)
        record(status, ctx.face.setEyeOpen(Eye::left, out.samples[leftLid].value));

    if (ledAvailable && (resources & SC_RES_LIGHT)) {
        const auto& light = out.light;
        const uint32_t rgb = (uint32_t(light.r) << 16) | (uint32_t(light.g) << 8) | light.b;
        if (light.active && rgb) {
            if (!lightOn || rgb != lastRgb || now - lastLightAt >= 150) {
                // Use a finite lease as a fallback if the MOD stops ticking.
                lightOn = true;
                record(status, ctx.lighting.led.head.on(light.r, light.g, light.b, 250));
                lastRgb = rgb;
                lastLightAt = now;
            }
        } else if (lightOn) {
            const auto off = ctx.lighting.led.head.off();
            record(status, off);
            if (off.isOk())
                lightOn = false;
        }
    }
    if (status.isOk()) {
        uint32_t delay = (out.samples[gaze].active || out.samples[leftLid].active) ? 33 : 100;
        if (ledAvailable && out.light.active)
            delay = 75;
        if (out.next_delay_ms > 0 && uint32_t(out.next_delay_ms) < delay)
            delay = uint32_t(out.next_delay_ms);
        status = ctx.lifecycle.schedule(delay);
    }
    if (status.isErr())
        clear(ctx);
    return status;
}

Status start(StackchanContext& ctx) {
    sc_scene_init(&engine);
    next = 0;
    const auto available = ctx.lighting.led.head.available();
    ledAvailable = available.isOk() && available.value();
    const auto status = ctx.showBalloon("Tap the face to play");
    balloon = status.isOk();
    return status;
}

Status tap(StackchanContext& ctx) {
    const auto cleared = clear(ctx);
    if (cleared.isErr())
        return cleared;
    const auto time = ctx.lifecycle.epochMilliseconds();
    if (time.isErr())
        return Status::err(time.error());
    lastTime = int64_t(time.value());
    sc_scene_reset(&engine);
    const auto& desc = kScenes[next];
    scene = sc_scene_start(&engine, &desc, lastTime);
    if (!scene)
        return Status::err(SC_INVALID);
    resources = desc.resource_mask;
    const auto label = ctx.showBalloon(kNames[next]);
    if (label.isErr()) {
        clear(ctx);
        return label;
    }
    balloon = true;
    const auto result = render(ctx, lastTime);
    if (result.isOk())
        next = (next + 1) % kCount;
    return result;
}

Status timer(StackchanContext& ctx) {
    if (!scene)
        return Status::ok({});
    const auto time = ctx.lifecycle.epochMilliseconds();
    if (time.isErr()) {
        clear(ctx);
        return Status::err(time.error());
    }
    const auto now = int64_t(time.value());
    // The SDK clock is wall time; don't stall in a scene across a backwards correction.
    if (now < lastTime)
        return clear(ctx);
    lastTime = now;
    return render(ctx, now);
}

constexpr Mod mod{nullptr, start, tap, clear, nullptr, timer};
} // namespace
STACKCHAN_MOD(mod)
