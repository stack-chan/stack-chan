#pragma once
#include "stackchan/mod.hpp"
#include "stackchan/scene_event.hpp"

namespace stackchan {
// In code that also includes the C engine, qualify these as stackchan::SC_RES_*.
inline constexpr uint32_t SC_RES_NECK = SC_SCENE_WIRE_NECK;
inline constexpr uint32_t SC_RES_EXPRESSION = SC_SCENE_WIRE_EXPRESSION;
inline constexpr uint32_t SC_RES_HANDS = SC_SCENE_WIRE_HANDS;
inline constexpr uint32_t SC_RES_EFFECT = SC_SCENE_WIRE_EFFECT;
inline constexpr uint32_t SC_RES_LIGHT = SC_SCENE_WIRE_LIGHT;
inline constexpr uint32_t SC_RES_AUDIO = SC_SCENE_WIRE_AUDIO;

enum class SceneLane : uint8_t { idle, activity, reaction, exclusive };
enum class ScenePolicy : uint8_t { replace, reject };
enum class SceneAxis : uint8_t { yaw = SC_SCENE_YAW, pitch = SC_SCENE_PITCH, roll = SC_SCENE_ROLL };
enum class SceneTrackMode : uint8_t { absolute, relative };
enum class SceneLightPattern : uint8_t { off, solid, blink, breath, rainbow, fade };
enum class SceneHueMode : uint8_t { shortest, direct };
struct SceneOptions {
    uint32_t durationMs{};
    SceneLane lane = SceneLane::activity;
    ScenePolicy policy = ScenePolicy::replace;
    bool loop{};
};

struct SceneNeckStep {
    SceneAxis axis;
    uint32_t offsetMs, durationMs;
    float value; // Radians.
    SceneTrackMode mode = SceneTrackMode::absolute;
    Curve curve = Curve::linear;
};

struct SceneLightStep {
    uint32_t offsetMs, durationMs, periodMs;
    SceneLightPattern pattern;
    float hueDegrees, saturation, brightness;
    Curve curve = Curve::linear;
    SceneHueMode hueMode = SceneHueMode::shortest;
};

template <uint32_t Mask> class SceneBuilder;

class SceneDesc {
    static constexpr uint32_t resources =
        SC_RES_NECK | SC_RES_EXPRESSION | SC_RES_HANDS | SC_RES_EFFECT | SC_RES_LIGHT | SC_RES_AUDIO;
    template <uint32_t> friend class SceneBuilder;

    sc_scene_start native_{};

    constexpr SceneDesc(uint32_t mask, SceneOptions options) {
        native_.resource_mask = mask;
        native_.duration_ms = options.durationMs;
        native_.lane = uint8_t(options.lane);
        native_.policy = uint8_t(options.policy);
        native_.loop = options.loop;
    }

    friend struct Scene;

    constexpr bool valid() const {
        return !(native_.resource_mask & ~resources) && native_.lane <= uint8_t(SceneLane::exclusive) &&
               native_.policy <= uint8_t(ScenePolicy::reject) && (!native_.loop || native_.duration_ms);
    }
    constexpr bool hasPhysicalCues() const {
        return (!(native_.resource_mask & SC_RES_NECK) || native_.segment_count) &&
               (!(native_.resource_mask & SC_RES_LIGHT) || native_.light_count);
    }
    bool startsWithin(uint32_t offsetMs) const {
        return !native_.duration_ms || offsetMs < native_.duration_ms ||
               (!native_.loop && offsetMs == native_.duration_ms);
    }
    bool has(uint32_t mask) const { return (native_.resource_mask & mask) == mask; }

    Status cue(uint32_t mask, SceneEventKind kind, uint32_t offsetMs, int32_t tag, Text key = {}) {
        if (!has(mask) || !startsWithin(offsetMs) || key.size >= SC_SCENE_ASSET_KEY ||
            (key.size && !key.data) ||
            (!key.size && (kind == SceneEventKind::hand || kind == SceneEventKind::prop ||
                           kind == SceneEventKind::effect)))
            return Status::err(SC_INVALID);
        for (uint32_t i = 0; i < key.size; ++i)
            if (!key.data[i])
                return Status::err(SC_INVALID);
        if (native_.event_count == SC_SCENE_WIRE_MARKERS)
            return Status::err(SC_LIMIT);
        auto& event = native_.events[native_.event_count++];
        event.offset_ms = offsetMs;
        event.kind = uint16_t(kind);
        event.tag = tag;
        detail::copy(event.key, key.data, key.size);
        return Status::ok({});
    }

  public:
    constexpr SceneDesc() = default;

    static constexpr Result<SceneDesc> dynamic(uint32_t mask, SceneOptions options = {}) {
        SceneDesc desc(mask, options);
        if (!desc.valid())
            return Result<SceneDesc>::err(SC_INVALID);
        return Result<SceneDesc>::ok(desc);
    }
    constexpr const sc_scene_start& native() const { return native_; }

    Status addMarker(uint32_t offsetMs, int32_t tag) { return cue(0, SceneEventKind::marker, offsetMs, tag); }
    Status addNeck(SceneNeckStep step) {
        if (!has(SC_RES_NECK) || !startsWithin(step.offsetMs) || uint16_t(step.axis) > SC_SCENE_ROLL ||
            uint8_t(step.mode) > uint8_t(SceneTrackMode::relative) ||
            uint16_t(step.curve) > uint16_t(Curve::native) || !__builtin_isfinite(step.value))
            return Status::err(SC_INVALID);
        if (native_.segment_count == SC_SCENE_WIRE_SEGMENTS)
            return Status::err(SC_LIMIT);
        for (unsigned i = native_.segment_count; i != 0; --i) {
            const auto& prev = native_.segments[i - 1];
            if (prev.track != uint16_t(step.axis))
                continue;
            const auto end = uint64_t(prev.offset_ms) + prev.duration_ms;
            if (step.offsetMs < end || (!prev.duration_ms && step.offsetMs == end))
                return Status::err(SC_INVALID);
            break;
        }
        native_.segments[native_.segment_count++] = {step.offsetMs,      step.durationMs,
                                                     step.value,         uint16_t(step.axis),
                                                     uint8_t(step.mode), uint8_t(step.curve)};
        return Status::ok({});
    }
    Status addExpression(uint32_t offsetMs, Emotion emotion) {
        if (uint32_t(emotion) > uint32_t(Emotion::hot))
            return Status::err(SC_INVALID);
        return cue(SC_RES_EXPRESSION, SceneEventKind::expression, offsetMs, int32_t(emotion));
    }
    Status addHand(uint32_t offsetMs, Text key) {
        return cue(SC_RES_HANDS, SceneEventKind::hand, offsetMs, 0, key);
    }
    Status addProp(uint32_t offsetMs, Text key) {
        return cue(SC_RES_HANDS, SceneEventKind::prop, offsetMs, 0, key);
    }
    Status addEffect(uint32_t offsetMs, Text key) {
        return cue(SC_RES_EFFECT, SceneEventKind::effect, offsetMs, 0, key);
    }
    Status addSfx(uint32_t offsetMs, int32_t tag) {
        return cue(SC_RES_AUDIO, SceneEventKind::sfx, offsetMs, tag);
    }
    Status addLight(SceneLightStep step) {
        if (!has(SC_RES_LIGHT) || !startsWithin(step.offsetMs) || !__builtin_isfinite(step.hueDegrees) ||
            !(step.saturation >= 0 && step.saturation <= 1) ||
            !(step.brightness >= 0 && step.brightness <= 1) ||
            uint8_t(step.pattern) > uint8_t(SceneLightPattern::fade) ||
            uint16_t(step.curve) > uint16_t(Curve::native) ||
            uint8_t(step.hueMode) > uint8_t(SceneHueMode::direct))
            return Status::err(SC_INVALID);
        if (native_.light_count && step.offsetMs < native_.lights[native_.light_count - 1].offset_ms)
            return Status::err(SC_INVALID);
        if (native_.light_count == SC_SCENE_WIRE_LIGHTS)
            return Status::err(SC_LIMIT);
        if (step.pattern >= SceneLightPattern::blink && step.pattern <= SceneLightPattern::rainbow &&
            !step.periodMs)
            return Status::err(SC_INVALID);
        native_.lights[native_.light_count++] = {step.offsetMs,         step.durationMs,
                                                 step.periodMs,         step.hueDegrees,
                                                 step.saturation,       step.brightness,
                                                 uint8_t(step.pattern), uint8_t(step.curve),
                                                 uint8_t(step.hueMode), 0};
        return Status::ok({});
    }
};

template <uint32_t Mask> class SceneBuilder {
    static_assert(!(Mask & ~SceneDesc::resources));
    SceneDesc desc_;

  public:
    constexpr explicit SceneBuilder(SceneOptions options = {}) : desc_(Mask, options) {}
    constexpr Result<SceneDesc> build() const {
        if (!desc_.valid() || !desc_.hasPhysicalCues())
            return Result<SceneDesc>::err(SC_INVALID);
        return Result<SceneDesc>::ok(desc_);
    }

    Status addMarker(uint32_t offsetMs, int32_t tag) { return desc_.addMarker(offsetMs, tag); }
    Status addNeck(SceneNeckStep step)
        requires((Mask & SC_RES_NECK) != 0)
    {
        return desc_.addNeck(step);
    }
    Status addExpression(uint32_t offsetMs, Emotion emotion)
        requires((Mask & SC_RES_EXPRESSION) != 0)
    {
        return desc_.addExpression(offsetMs, emotion);
    }
    Status addHand(uint32_t offsetMs, Text key)
        requires((Mask & SC_RES_HANDS) != 0)
    {
        return desc_.addHand(offsetMs, key);
    }
    Status addProp(uint32_t offsetMs, Text key)
        requires((Mask & SC_RES_HANDS) != 0)
    {
        return desc_.addProp(offsetMs, key);
    }
    Status addEffect(uint32_t offsetMs, Text key)
        requires((Mask & SC_RES_EFFECT) != 0)
    {
        return desc_.addEffect(offsetMs, key);
    }
    Status addLight(SceneLightStep step)
        requires((Mask & SC_RES_LIGHT) != 0)
    {
        return desc_.addLight(step);
    }
    Status addSfx(uint32_t offsetMs, int32_t tag)
        requires((Mask & SC_RES_AUDIO) != 0)
    {
        return desc_.addSfx(offsetMs, tag);
    }
};

class SceneHandle {
    Status (*close_)(uint32_t){};

  public:
    uint32_t id{};
    constexpr SceneHandle() = default;
    constexpr SceneHandle(uint32_t sceneId, Status (*release)(uint32_t)) : close_(release), id(sceneId) {}
    Status close() {
        if (!id)
            return Status::ok({});
        if (!close_)
            return Status::err(SC_UNAVAILABLE);
        auto result = close_(id);
        if (result.isOk())
            id = 0;
        return result;
    }
};
struct Scene {
    static Result<SceneHandle> start(const SceneDesc& desc) {
        if (!desc.hasPhysicalCues())
            return Result<SceneHandle>::err(SC_INVALID);
        auto packet = desc.native();
        return detail::call(SC_SCENE_START, &packet, sizeof(packet)).andThen([&] {
            if (!packet.id)
                return Result<SceneHandle>::err(SC_IO);
            return Result<SceneHandle>::ok(
                SceneHandle{packet.id, [](uint32_t id) { return detail::write(SC_SCENE_CLOSE, id); }});
        });
    }
};
} // namespace stackchan
