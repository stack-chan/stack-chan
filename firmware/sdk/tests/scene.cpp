#include "stackchan/scene.hpp"
#include <cassert>
#include <cstring>

using namespace stackchan;

template <class T>
concept TimelineAccepts = requires(TimelineHandle timeline, T curve) { timeline.to(0, 1, curve); };
static_assert(TimelineAccepts<TimelineCurve>);
static_assert(!TimelineAccepts<Curve>);

template <class Builder>
concept HasLight = requires(Builder b, SceneLightStep step) { b.addLight(step); };
template <class Builder>
concept HasNeck = requires(Builder b, SceneNeckStep step) { b.addNeck(step); };
template <class Builder>
concept HasSfx = requires(Builder b) { b.addSfx(0, 0); };
static_assert(HasNeck<SceneBuilder<SC_RES_NECK>>);
static_assert(!HasLight<SceneBuilder<SC_RES_NECK>>);
static_assert(!HasNeck<SceneBuilder<SC_RES_LIGHT>>);
static_assert(HasLight<SceneBuilder<SC_RES_LIGHT | SC_RES_AUDIO>>);
static_assert(HasSfx<SceneBuilder<SC_RES_LIGHT | SC_RES_AUDIO>>);
static_assert(!HasSfx<SceneBuilder<SC_RES_LIGHT>>);

uint32_t calls;
uint16_t timelineCurve;
bool failClose = true;

extern "C" int32_t stackchan_call(uint32_t op, void* bytes, uint32_t size) {
    assert(op == SC_TIMELINE_PLAY);
    assert(size == offsetof(sc_timeline_plan, steps) + sizeof(sc_timeline_step));
    auto& plan = *static_cast<const sc_timeline_plan*>(bytes);
    assert(plan.handle == 77 && plan.count == 1);
    timelineCurve = plan.steps[0].curve;
    ++calls;
    return SC_OK;
}

Status release(uint32_t id) {
    assert(id == 42);
    return failClose ? Status::err(SC_BUSY) : Status::ok({});
}

int main() {
    SceneBuilder<SC_RES_NECK | SC_RES_LIGHT | SC_RES_EXPRESSION | SC_RES_HANDS | SC_RES_EFFECT | SC_RES_AUDIO>
        builder({250, SceneLane::reaction, ScenePolicy::reject});
    assert(builder.build().value().native().resource_mask == 0);
    assert(builder.addNeck({SceneAxis::yaw, 0, 200, 0.25f, SceneTrackMode::absolute, Curve::native}).isOk());
    assert(builder.addLight({50, 180, 80, SceneLightPattern::blink, 40, 0.9f, 0.5f}).isOk());
    assert(builder.addHand(20, "open").isOk());
    char asset[] = "star";
    assert(builder.addEffect(30, asset).isOk());
    asset[0] = 'x';
    assert(builder.addExpression(40, Emotion::happy).isOk());
    assert(builder.addProp(55, "book").isOk());
    assert(builder.addSfx(100, -7).isOk());
    assert(builder.addMarker(250, -200).isOk());
    assert(builder.addMarker(251, 200).error() == SC_INVALID);
    auto authored = builder.build().value();
    const auto& plan = authored.native();
    assert(plan.id == 0 && plan.duration_ms == 250 && plan.lane == uint8_t(SceneLane::reaction));
    assert(plan.segment_count == 1 && plan.segments[0].track == SC_SCENE_YAW &&
           plan.segments[0].value == 0.25f && plan.segments[0].curve == uint8_t(Curve::native));
    assert(plan.light_count == 1 && plan.lights[0].period_ms == 80 && plan.lights[0].val == 0.5f);
    assert(plan.event_count == 6);
    assert(plan.events[0].kind == SC_SCENE_HAND && std::strcmp(plan.events[0].key, "open") == 0);
    assert(plan.events[1].kind == SC_SCENE_EFFECT && std::strcmp(plan.events[1].key, "star") == 0);
    assert(plan.events[2].kind == SC_SCENE_EXPRESSION && plan.events[2].tag == int32_t(Emotion::happy));
    assert(plan.events[3].kind == SC_SCENE_PROP && std::strcmp(plan.events[3].key, "book") == 0);
    assert(plan.events[4].kind == SC_SCENE_SFX && plan.events[4].tag == -7);
    assert(plan.events[5].kind == SC_SCENE_MARKER && plan.events[5].tag == -200);

    assert(SceneDesc::dynamic(0x80000000u).error() == SC_INVALID);
    assert(SceneDesc::dynamic(0, {0, SceneLane::activity, ScenePolicy::replace, true}).error() == SC_INVALID);
    auto dynamic = SceneDesc::dynamic(SC_RES_HANDS).value();
    assert(dynamic.addNeck({SceneAxis::roll, 0, 10, 0}).error() == SC_INVALID);
    assert(dynamic.addHand(0, {"bad\0key", 7}).error() == SC_INVALID);
    assert(dynamic.addHand(0, {nullptr, 1}).error() == SC_INVALID);
    assert(dynamic.addHand(0, "1234567890123456789012345678901234567890").error() == SC_INVALID);
    for (unsigned i = 0; i < SC_SCENE_WIRE_MARKERS; ++i)
        assert(dynamic.addHand(i, "open").isOk());
    assert(dynamic.addHand(10, "open").error() == SC_LIMIT);
    assert(dynamic.native().event_count == SC_SCENE_WIRE_MARKERS);

    assert(dynamic.addHand(0, "").error() == SC_INVALID);
    auto names = SceneDesc::dynamic(SC_RES_HANDS | SC_RES_EFFECT).value();
    assert(names.addProp(0, "").error() == SC_INVALID);
    assert(names.addEffect(0, "").error() == SC_INVALID);

    SceneBuilder<SC_RES_NECK | SC_RES_LIGHT> ordered({500});
    assert(ordered.addNeck({SceneAxis::yaw, 50, 50, .2f}).isOk());
    assert(ordered.addNeck({SceneAxis::pitch, 0, 100, .2f}).isOk());
    assert(ordered.addNeck({SceneAxis::yaw, 0, 40, .1f}).error() == SC_INVALID);
    assert(ordered.addNeck({SceneAxis::yaw, 90, 20, .1f}).error() == SC_INVALID);
    assert(ordered.addNeck({SceneAxis::yaw, 100, 0, .1f}).isOk());
    assert(ordered.addNeck({SceneAxis::yaw, 100, 10, .2f}).error() == SC_INVALID);
    assert(ordered.addNeck({SceneAxis::yaw, 101, 10, .2f}).isOk());
    assert(ordered.addLight({100, 0, 0, SceneLightPattern::solid, 30, .3f, .4f}).isOk());
    assert(ordered.addLight({99, 0, 0, SceneLightPattern::solid, 30, .3f, .4f}).error() == SC_INVALID);
    assert(ordered.addLight({100, 0, 0, SceneLightPattern::solid, 30, .3f, .4f}).isOk());
    SceneBuilder<SC_RES_NECK | SC_RES_LIGHT> unusedLight({500});
    assert(unusedLight.addNeck({SceneAxis::pitch, 0, 100, .2f}).isOk());
    assert(unusedLight.build().value().native().resource_mask == SC_RES_NECK);

    auto orderedPlan = ordered.build().value();
    assert(orderedPlan.native().segment_count == 4 && orderedPlan.native().light_count == 2);

    SceneHandle handle{42, release};
    assert(handle.close().error() == SC_BUSY && handle.id == 42);
    failClose = false;
    assert(handle.close().isOk() && handle.id == 0);
    assert(handle.close().isOk());

    static_assert(TimelineStep{}.curve == TimelineCurve::linear);
    TimelineHandle timeline{77};
    const TimelineStep defaultCurve{.lane = 0, .offsetMs = 0, .durationMs = 100, .target = 42};
    assert(timeline.play(&defaultCurve, 1).isOk() && timelineCurve == SC_TIMELINE_LINEAR);
    assert(timeline.to(42, 100, TimelineCurve::linear).isOk() && timelineCurve == SC_TIMELINE_LINEAR);
    assert(timeline.to(42, 100, TimelineCurve::quadEaseOut).isOk() && timelineCurve == SC_TIMELINE_QUAD_OUT);
    assert(timeline.to(42, 100, static_cast<TimelineCurve>(2)).error() == SC_INVALID && calls == 3);
}
